#!/usr/bin/env python3
"""Reproducible series A/B/C/D and theoretical checks V; stdlib only."""
import argparse
import concurrent.futures as cf
import csv
import itertools
import json
import math
import pathlib
import statistics
import subprocess
import time

ROOT = pathlib.Path(__file__).resolve().parents[1]
ALGORITHMS = ['wrr', 'lor', 'p2c', 'ch', 'bounded']
CONTROLS = ['none', 'admission', 'loss', 'rate']
SCENARIOS = {
    'stable_low': dict(arrival_rate=600),
    'stable_high': dict(arrival_rate=1000),
    'overload': dict(arrival_rate=1400),
    'hang': dict(arrival_rate=1000, failure='hang'),
    'crash': dict(arrival_rate=1000, failure='crash'),
    'spike': dict(arrival_rate=600, spike_rate=1600),
    'slow': dict(arrival_rate=1000, failure='slow', slow_factor=.25),
    'heterogeneous': dict(arrival_rate=1000, rates='150,250,350,450', weights='3,5,7,9'),
    'hot': dict(arrival_rate=1000, hot_fraction=.1, hot_share=.8),
    'false_probe': dict(arrival_rate=600, probe_loss=.03, probe_slow_probability=.05, probe_slow_ms=1500),
    'mixed': dict(arrival_rate=1400, unsupported_every=2),
    'hang_hot': dict(arrival_rate=1000, failure='hang', hot_fraction=.1, hot_share=.8),
    'slow_heterogeneous': dict(arrival_rate=1000, failure='slow', rates='150,250,350,450', weights='3,5,7,9', slow_factor=.25),
}

def jobs_for(series, cases, seeds, profile):
    for i, (name, settings) in enumerate(cases):
        for seed in seeds:
            cfg = dict(scenario=name, algorithm='wrr', control='none', seed=seed,
                       duration=300, warmup=30, change_start=100, change_end=200,
                       watchdog_s=10, retries=0, timeline='true' if seed==seeds[0] else 'false')
            if profile=='quick':
                cfg.update(duration=60, warmup=5, change_start=15, change_end=45)
            cfg.update(SCENARIOS.get(name, {})); cfg.update(settings)
            yield dict(series=series, case=f'{series}{i+1:03d}', seed=seed, settings=cfg)

def run_job(exe, out, job):
    run_dir = out/'runs'/job['case']/str(job['seed'])
    run_dir.mkdir(parents=True, exist_ok=True)
    cmd = [str(exe), '--out', str(run_dir)]
    for key, value in job['settings'].items(): cmd += ['--set', f'{key}={value}']
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(f"{job['case']} seed {job['seed']}: {result.stderr}")
    with (run_dir/'summary.csv').open(newline='', encoding='utf-8') as f:
        row=next(csv.DictReader(f))
    row.update(series=job['series'], case=job['case'], run_dir=run_dir.relative_to(out).as_posix())
    return row

def run_series(exe,out,jobs,workers):
    start=time.monotonic(); jobs=list(jobs)
    with cf.ThreadPoolExecutor(max_workers=workers) as executor:
        rows=list(executor.map(lambda job:run_job(exe,out,job),jobs))
    print(f"{jobs[0]['series']}: {len(rows)} runs, {time.monotonic()-start:.1f} s wall",flush=True)
    return rows

def mean_p99(rows):
    # Undefined percentile if a run has no successful replies. Such a run is
    # penalized by the primary success metric; the tie breaker cannot reward it.
    values=[float(r['p99_ms']) for r in rows]
    return statistics.mean(values) if all(math.isfinite(v) for v in values) else float('inf')

def rank(rows,key):
    groups={}
    for row in rows:
        groups.setdefault(row[key],[]).append(row)
    return sorted(groups,key=lambda k:(-statistics.mean(float(r['success_pct']) for r in groups[k]),
                    mean_p99(groups[k]), k))

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--exe',type=pathlib.Path,required=True)
    ap.add_argument('--out',type=pathlib.Path,default=ROOT/'results'/'experiments')
    ap.add_argument('--profile',choices=['quick','full'],default='full')
    ap.add_argument('--workers',type=int,default=2)
    args=ap.parse_args(); exe=args.exe.resolve(); out=args.out.resolve(); out.mkdir(parents=True,exist_ok=True)
    if not exe.is_file() or args.workers<1: ap.error('Invalid exe/workers')
    seeds=list(range(1,11)) if args.profile=='full' else [1,2]
    all_jobs=[]; rows=[]
    def execute(series,cases,seedset=seeds):
        jobs=list(jobs_for(series,cases,seedset,args.profile)); all_jobs.extend(jobs)
        result=run_series(exe,out,jobs,args.workers); rows.extend(result); return result
    a=execute('A',[(s,dict(algorithm=alg)) for alg,s in itertools.product(ALGORITHMS,
          ['stable_low','stable_high','overload','hang','spike','slow','heterogeneous','hot'])])
    a_order=rank(a,'algorithm'); best=a_order[0]
    b=execute('B',[(s,dict(algorithm=best,watchdog_s=wd,retries=ret)) for wd,ret,s in
          itertools.product([6,10,30],[0,1],['hang','crash'])])
    b_cases={}
    for r in b: b_cases.setdefault((int(float(r['watchdog_s'])),int(r['retries_enabled'])),[]).append(r)
    wd,ret=min(b_cases,key=lambda k:(-statistics.mean(float(r['success_pct']) for r in b_cases[k]),
               mean_p99(b_cases[k]),k))
    cc=execute('C',[(s,dict(algorithm=best,watchdog_s=wd,retries=ret,control=control)) for control,s in
           itertools.product(CONTROLS,['overload','hang','spike'])])
    c_order=rank(cc,'control'); chosen_control=c_order[0]
    execute('B2',[('false_probe',dict(algorithm=best,watchdog_s=w,watchdog_timeout_s=t)) for w,t in
                 itertools.product([6,10,30],[.5,2])])
    execute('C2',[(s,dict(algorithm=best,watchdog_s=wd,retries=ret,control=ct,scope=scope))
                 for s,ct,scope in itertools.product(['mixed','overload'],['loss','rate'],['host','realm'])])
    variants=[dict(algorithm='wrr',control='none',watchdog_s=30,retries=0),
              dict(algorithm=best,control=chosen_control,watchdog_s=wd,retries=ret),
              dict(algorithm=a_order[1],control=chosen_control,watchdog_s=wd,retries=ret)]
    validation_seeds=list(range(101,111)) if args.profile=='full' else [101,102]
    execute('D',[(s,v) for v,s in itertools.product(variants,['hang_hot','slow_heterogeneous','mixed','spike'])],validation_seeds)
    # Exploratory interaction study: do not reselect the validation variants on it.
    # Check whether bounded retries help below total post-failure capacity and
    # whether attempt timing matters under the selected overload controller.
    execute('E',[(s,dict(algorithm=best,control=chosen_control,watchdog_s=wd,
                        arrival_rate=load,retries=retry,attempt_ms=at))
                 for s,load,(retry,at) in itertools.product(['hang','crash'],[600,1000],[(0,400),(1,200),(1,400),(1,700)])])
    # Optional server-side capacity / explicit busy replies (3004 abstraction).
    execute('E2',[('overload',dict(algorithm=best,server_queue_limit=100,retries=r)) for r in [0,1]])
    val=[]
    for rate in [150,240,270,297]:
        duration=1800 if rate==297 else 600
        if args.profile=='quick': duration=120 if rate==297 else 60
        val.append(('mm1',dict(rates='300',arrival_rate=rate,duration=duration,warmup=duration*.1,
                              sessions='false',pinned_fraction=0,deadline_ms=0,network_ms=0,timeline='false')))
    execute('V',val)
    hashes={}
    for r in rows:
        key=(r['scenario'],r['seed'],r['arrival_rate'],r['duration_s'])
        if key in hashes and hashes[key]!=r['trace_hash']:
            raise RuntimeError(f'Trace mismatch: {key}')
        hashes[key]=r['trace_hash']
    with (out/'summary_all.csv').open('w',newline='',encoding='utf-8') as f:
        w=csv.DictWriter(f,fieldnames=list(rows[0]));w.writeheader();w.writerows(rows)
    selection=dict(profile=args.profile,algorithm_ranking=a_order,watchdog_s=wd,retries=ret,
                   control_ranking=c_order,variants=variants,training_seeds=seeds,validation_seeds=validation_seeds,
                   runs=len(rows),selection_rule='Equal-weight mean success_pct; lower mean p99_ms as tie breaker; deterministic final ordering')
    (out/'selection.json').write_text(json.dumps(selection,indent=2),encoding='utf-8')
    (out/'manifest.json').write_text(json.dumps(all_jobs,indent=2),encoding='utf-8')
    print(f'Completed {len(rows)} runs; all paired traces matched.',flush=True)
if __name__=='__main__':main()
