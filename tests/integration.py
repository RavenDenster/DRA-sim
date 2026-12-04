"""Deterministic integration checks, standard library only."""
import csv
import pathlib
import subprocess
import sys
import tempfile

EXE = pathlib.Path(sys.argv[1]).resolve()

def check(b, message):
    if not b:
        raise AssertionError(message)

def run(root, name, **kwargs):
    options = dict(duration=12, warmup=0, arrival_rate=60, rates='30,30,30,30',
                   change_start=3, change_end=9, watchdog_s=2, watchdog_timeout_s=.5,
                   network_ms=0, timeline='true', seed=11, invariant_checks='true',
                   pinned_fraction=0, unsafe_fraction=0, immovable_fraction=0,
                   session_slots=100, session_lifetime_s=2)
    options.update(kwargs)
    out = root / name
    cmd = [str(EXE), '--out', str(out)]
    for key, value in options.items():
        cmd += ['--set', f'{key}={value}']
    subprocess.run(cmd, check=True, capture_output=True, text=True)
    with (out / 'summary.csv').open() as f:
        row = next(csv.DictReader(f))
    result = {k: (float(v) if k not in ('scenario','algorithm','control','scope','failure','trace_hash') else v) for k,v in row.items()}
    check(result['total'] == sum(result[k] for k in ('success','rejected','errors','timeouts')), 'Outcomes partition arrivals')
    check(result['retries'] <= result['total'], 'Retry bound')
    check(result['session_violations'] == 0, 'Binding invariant')
    return result

def main():
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        a = run(root, 'a', algorithm='wrr')
        b = run(root, 'b', algorithm='wrr')
        check((root/'a'/'summary.csv').read_bytes() == (root/'b'/'summary.csv').read_bytes(), 'Reproducibility')
        for alg in ('lor','p2c','ch','bounded'):
            r=run(root, alg, algorithm=alg)
            check(r['trace_hash']==a['trace_hash'], 'Common trace')
        crash=run(root,'crash',failure='crash',retries=1)
        check(crash['detected']==1 and crash['mean_detection_ms']==0,'Crash detection')
        hang=run(root,'hang',failure='hang',retries=1)
        check(hang['detected']==1 and 0<hang['mean_detection_ms']<=2500,'Watchdog delay')
        pinned=run(root,'pinned',failure='hang',retries=1,pinned_fraction=1)
        check(pinned['retries']==0,'Pinned requests never retried elsewhere')
        unsafe=run(root,'unsafe',failure='hang',retries=1,unsafe_fraction=1)
        check(unsafe['retries']==0,'Unsafe requests never retried')
        immovable=run(root,'immovable',failure='hang',retries=1,immovable_fraction=1)
        check(immovable['retries']==0 and immovable['session_reassignments']==0,'Non-migratable sessions never moved')
        invalid=run(root,'invalid',invalid_fraction=1)
        check(invalid['errors']==invalid['total'] and invalid['attempts']==0,'Invalid routes')
        late=run(root,'late',rates='2',arrival_rate=30,deadline_ms=20,service='constant')
        check(late['late_requests']>0 and late['timeouts']>0,'Late responses')
        for control in ('admission','loss','rate'):
            r=run(root,control,control=control,arrival_rate=250,local_limit=5,pool_limit=20,report_threshold=2,rate_limit=20,report_interval_ms=50,loss_fraction=.7)
            check(r['rejected']>0,'Overload rejection: '+control)
            if control!='admission':check(r['reports']>0,'Reports: '+control)
        busy=run(root,'busy',rates='2,2,2,2',arrival_rate=100,server_queue_limit=1,retries=1,request_trace='true')
        check(busy['busy_responses']>0 and busy['rejected']>0 and busy['retries']>0,'Busy replies and safe fallback')
        with (root/'busy'/'requests.csv').open() as f:
            audit=list(csv.DictReader(f))
        check(all(int(r['attempts'])<=2 for r in audit),'Request audit attempt limit')
        check(all(r['outcome']!='open' for r in audit),'Request audit final outcomes')
        realm=run(root,'realm',control='rate',scope='realm',arrival_rate=250,report_threshold=2,rate_limit=20)
        check(realm['reports']>0 and realm['rejected']>0,'Realm-scope rate limit')
        mixed=run(root,'mixed',control='rate',scope='realm',unsupported_every=2,arrival_rate=250,local_limit=3,pool_limit=12)
        check(mixed['reports']==0 and mixed['rejected']>0,'Mixed realm falls back to local limits')
        false=run(root,'false',probe_loss=1)
        check(false['false_exclusions']==4 and false['failures']==0,'False exclusions')
        slow=run(root,'slow',failure='slow')
        check(slow['failures']==0 and slow['false_exclusions']==0,'Slow is not a disconnect')
        multi=run(root,'multi',pools=2,invalid_fraction=.1,pinned_fraction=.5,failure='crash',retries=1)
        check(multi['routing_errors']>0,'Multiple pools / explicit route errors')
        bad=subprocess.run([str(EXE),'--set','retries=5'],capture_output=True)
        check(bad.returncode!=0,'Invalid configuration rejected')
        # No-deadline isolated M/M/1, exact constant service, zero arrivals.
        zero=run(root,'zero',arrival_rate=0,rates='30',sessions='false',deadline_ms=0)
        check(zero['total']==0,'Zero arrivals')
    print('Integration checks passed')
if __name__=='__main__': main()
