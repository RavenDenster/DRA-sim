#!/usr/bin/env python3
"""Summarize measured simulator runs, paired confidence intervals and PNG/SVG plots."""
import argparse
import json
from pathlib import Path
import numpy as np
import pandas as pd
from scipy.stats import t
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

METRICS = ['success_pct','rejected_pct','error_pct','timeout_pct','goodput','mean_ms','p95_ms','p99_ms','mean_detection_ms','false_exclusions','retries_per_request','session_reassignments','session_violations','peak_queue','mean_queue','mean_system','mean_utilization','late_requests','failed_sends','undetected','busy_responses','duplicate_responses']
ALGS = ['wrr','lor','p2c','ch','bounded']
CONTROLS = ['none','admission','loss','rate']
SC_LABELS = {'stable_low':'600', 'stable_high':'1000', 'overload':'1400', 'hang':'Зависание','crash':'Разрыв', 'spike':'Всплеск','slow':'Замедление','heterogeneous':'Разнородные','hot':'Активные сессии','hang_hot':'Зависание + сессии','slow_heterogeneous':'Разнородные + замедление','mixed':'Смешанный DOIC','false_probe':'Ошибки проверок'}

def ci(values):
    a=np.asarray(values,dtype=float); a=a[np.isfinite(a)]
    if not len(a):return (np.nan,np.nan,np.nan,0)
    mean=float(a.mean()); sd=float(a.std(ddof=1)) if len(a)>1 else np.nan
    half=float(t.ppf(.975,len(a)-1)*sd/np.sqrt(len(a))) if len(a)>1 else np.nan
    return mean,sd,half,len(a)

def save(fig, path):
    fig.tight_layout(); fig.savefig(path.with_suffix('.png'),dpi=180,bbox_inches='tight'); fig.savefig(path.with_suffix('.svg'),bbox_inches='tight');plt.close(fig)

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--input',type=Path,required=True,help='directory from run_experiments.py');p.add_argument('--out',type=Path,required=True);args=p.parse_args()
    root=args.input; out=args.out;out.mkdir(parents=True,exist_ok=True);plots=out/'plots';plots.mkdir(exist_ok=True)
    df=pd.read_csv(root/'summary_all.csv',dtype={'trace_hash':str}); selection=json.loads((root/'selection.json').read_text())
    if not (df.total==df.success+df.rejected+df.errors+df.timeouts).all():raise ValueError('Outcome invariant violated')
    if (df.session_violations!=0).any():raise ValueError('Session violation')
    keys=['series','case','scenario','algorithm','control','watchdog_s','watchdog_timeout_s','retries_enabled','attempt_ms','scope','unsupported_every','server_queue_limit','arrival_rate']
    rows=[]
    for key,g in df.groupby(keys,sort=False):
        for metric in METRICS:
            avg,sd,half,n=ci(g[metric]);rows.append(dict(zip(keys,key),metric=metric,mean=avg,std=sd,ci95_half=half,n=n))
    agg=pd.DataFrame(rows);agg.to_csv(out/'aggregate_long.csv',index=False)
    # Differences are paired by seed, and never pooled across scenarios.
    pairs=[]
    for series,field,base in [('A','algorithm','wrr'),('C','control','none')]:
        for scenario,g in df[df.series==series].groupby('scenario'):
            baseline=g[g[field]==base].set_index('seed');
            for name,h in g.groupby(field):
                if name==base:continue
                h=h.set_index('seed'); common=baseline.index.intersection(h.index)
                if not (baseline.loc[common,'trace_hash']==h.loc[common,'trace_hash']).all():raise ValueError('Paired input mismatch')
                for metric in ['success_pct','timeout_pct','p99_ms','goodput']:
                    avg,sd,half,n=ci(h.loc[common,metric]-baseline.loc[common,metric]);pairs.append(dict(series=series,scenario=scenario,baseline=base,variant=name,metric=metric,mean_difference=avg,ci95_half=half,n=n))
    pd.DataFrame(pairs).to_csv(out/'paired_differences.csv',index=False)
    # A: success by scenario, separate panels via separate files for readability.
    a=df[df.series=='A']; scenarios=list(dict.fromkeys(a.scenario)); x=np.arange(len(scenarios)); w=.15
    fig,ax=plt.subplots(figsize=(12,5))
    for i,alg in enumerate(ALGS):
        v=[ci(a[(a.algorithm==alg)&(a.scenario==s)].success_pct) for s in scenarios]
        ax.bar(x+(i-2)*w,[z[0] for z in v],w,yerr=[z[2] for z in v],capsize=2,label=alg.upper())
    ax.set_xticks(x,[SC_LABELS.get(s,s) for s in scenarios],rotation=20,ha='right');ax.set_ylabel('Своевременные успешные ответы, %');ax.set_ylim(0,105);ax.legend(ncol=5);ax.grid(axis='y',alpha=.25);save(fig,plots/'01_success_algorithms')
    fig,ax=plt.subplots(figsize=(8,5))
    for alg in ALGS:
        v=[ci(a[(a.algorithm==alg)&(a.scenario==s)].p99_ms) for s in ['stable_low','stable_high','overload']]
        ax.errorbar([600,1000,1400],[z[0] for z in v],yerr=[z[2] for z in v],marker='o',capsize=3,label=alg.upper())
    ax.set_xlabel('Интенсивность поступления, запросов/с');ax.set_ylabel('p99 успешных ответов, мс');ax.set_title('Пропуски: нет успешных ответов, p99 не определён',fontsize=10);ax.legend();ax.grid(alpha=.25);save(fig,plots/'02_p99_by_rate')
    b=df[(df.series=='B')&(df.scenario=='hang')];fig,ax=plt.subplots(figsize=(8,5))
    for retry in [0,1]:
        v=[ci(b[(b.watchdog_s==wd)&(b.retries_enabled==retry)].mean_detection_ms/1000) for wd in [6,10,30]]
        ax.errorbar([6,10,30],[z[0] for z in v],yerr=[z[2] for z in v],marker='o',capsize=3,label=f'Доп. попыток: {retry}')
    ax.set_xlabel('Интервал проверок, с');ax.set_ylabel('Время обнаружения, с');ax.legend();ax.grid(alpha=.25);save(fig,plots/'03_detection')
    fig,ax=plt.subplots(figsize=(8,5));wd=selection['watchdog_s'];bb=b[b.watchdog_s==wd];w=.35;labels=['success_pct','rejected_pct','error_pct','timeout_pct'];xx=np.arange(4)
    for i,rr in enumerate([0,1]):
        vals=[ci(bb[bb.retries_enabled==rr][m]) for m in labels];ax.bar(xx+(i-.5)*w,[z[0] for z in vals],w,yerr=[z[2] for z in vals],capsize=3,label=f'Доп. попыток: {rr}')
    ax.set_xticks(xx,['Успех','Отклонение','Ошибка','Нет ответа']);ax.set_ylabel('Доля исходных запросов, %');ax.legend();ax.grid(axis='y',alpha=.25);save(fig,plots/'04_retries_outcomes')
    c=df[df.series=='C'];fig,ax=plt.subplots(figsize=(9,5));ss=['overload','hang','spike'];x=np.arange(3);w=.2
    for i,control in enumerate(CONTROLS):
        v=[ci(c[(c.control==control)&(c.scenario==s)].goodput) for s in ss];ax.bar(x+(i-1.5)*w,[z[0] for z in v],w,yerr=[z[2] for z in v],capsize=2,label=control)
    ax.set_xticks(x,[SC_LABELS[s] for s in ss]);ax.set_ylabel('Полезная пропускная способность, запросов/с');ax.legend();ax.grid(axis='y',alpha=.25);save(fig,plots/'05_goodput_controls')
    fig,ax=plt.subplots(figsize=(10,5))
    for control in CONTROLS:
        r=c[(c.scenario=='spike')&(c.control==control)].iloc[0];file=root/r.run_dir/'timeline.csv'
        if file.exists():
            g=pd.read_csv(file).groupby('time_s',as_index=False).first();ax.plot(g.time_s,g.success/g.interval_s,label=control,alpha=.9)
    ax.set_xlabel('Виртуальное время, с');ax.set_ylabel('Своевременные ответы за интервал, запросов/с');ax.legend();ax.grid(alpha=.25);save(fig,plots/'06_spike_goodput_timeline')
    fig,ax=plt.subplots(figsize=(10,5))
    for control in CONTROLS:
        r=c[(c.scenario=='spike')&(c.control==control)].iloc[0];file=root/r.run_dir/'timeline.csv'
        if file.exists():
            g=pd.read_csv(file).groupby('time_s',as_index=False).queue.sum();ax.plot(g.time_s,g.queue,label=control)
    ax.set_xlabel('Виртуальное время, с');ax.set_ylabel('Суммарная физическая очередь, запросов');ax.legend();ax.grid(alpha=.25);save(fig,plots/'07_spike_queues')
    d=df[df.series=='D'];ds=list(dict.fromkeys(d.scenario));fig,ax=plt.subplots(figsize=(11,5));x=np.arange(len(ds));w=.24
    for i,var in enumerate(selection['variants']):
        g=d[(d.algorithm==var['algorithm'])&(d.control==var['control'])&(d.watchdog_s==var['watchdog_s'])&(d.retries_enabled==var['retries'])]
        # Distinguish variants even if identical: case number is ordered by variant.
        cases=[f'D{j+1:03d}' for j in range(i*len(ds),(i+1)*len(ds))];g=g[g.case.isin(cases)]
        v=[ci(g[g.scenario==s].success_pct) for s in ds];ax.bar(x+(i-1)*w,[z[0] for z in v],w,yerr=[z[2] for z in v],capsize=3,label=f"{i+1}: {var['algorithm']}/{var['control']}, {var['watchdog_s']} с, r={var['retries']}")
    ax.set_xticks(x,[SC_LABELS[s] for s in ds],rotation=12,ha='right');ax.set_ylabel('Своевременные успешные ответы, %');ax.legend(fontsize=8);ax.grid(axis='y',alpha=.25);save(fig,plots/'08_heldout_validation')
    v=df[df.series=='V'];theory=[]
    for rate,g in v.groupby('arrival_rate'):
        expected=1000/(300-rate);avg,sd,half,n=ci(g.mean_ms);lhat=(g.total/(g.duration_s-g.warmup_s))*g.mean_ms/1000;rel=(g.mean_system-lhat).abs()/g.mean_system
        theory.append(dict(rate=rate,rho=rate/300,theory_ms=expected,observed_mean_ms=avg,ci95_half_ms=half,n=n,relative_error_pct=100*(avg-expected)/expected,mean_little_relative_error_pct=100*rel.mean()))
    theory=pd.DataFrame(theory);theory.to_csv(out/'mm1_validation.csv',index=False)
    fig,ax=plt.subplots(figsize=(8,5));ax.plot(theory.rho,theory.theory_ms,'o-',label='Теория');ax.errorbar(theory.rho,theory.observed_mean_ms,yerr=theory.ci95_half_ms,fmt='s',capsize=4,label='Симуляция');ax.set_yscale('log');ax.set_xlabel('Загрузка ρ');ax.set_ylabel('Среднее время в системе, мс');ax.legend();ax.grid(alpha=.25);save(fig,plots/'09_mm1_validation')
    f=df[df.series=='B2'];fig,ax=plt.subplots(figsize=(8,5))
    for case,g in f.groupby('case'):
        r=g.iloc[0];cfg={line.split('=',1)[0]:line.split('=',1)[1] for line in (root/r.run_dir/'effective.cfg').read_text().splitlines() if '=' in line};label=f"{r.watchdog_s:g} с / {float(cfg['watchdog_timeout_s']):g} с";m,sd,half,n=ci(g.false_exclusions);ax.bar(label,m,yerr=half,capsize=3)
    ax.set_ylabel('Ложные исключения за прогон');ax.set_xlabel('Интервал / ожидание ответа');ax.grid(axis='y',alpha=.25);save(fig,plots/'10_false_exclusions')
    # Per-server utilization (time integral, not received/rate approximation).
    for alg in ['wrr','lor','ch']:
        r=a[(a.scenario=='heterogeneous')&(a.algorithm==alg)].iloc[0]
        file=root/r.run_dir/'timeline.csv'
        if file.exists():
            fig,ax=plt.subplots(figsize=(10,5)); g=pd.read_csv(file)
            for server,h in g.groupby('server_id'):
                ax.plot(h.time_s,h.utilization.rolling(5,min_periods=1).mean()*100,label=f'Сервер {server}')
            ax.set_xlabel('Виртуальное время, с');ax.set_ylabel('Доля занятого времени, % (среднее за 5 отсчётов)');ax.set_title(f'Разнородные серверы, {alg.upper()}, seed={r.seed}');ax.legend();ax.grid(alpha=.25);save(fig,plots/f'11_utilization_{alg}')
    fig,ax=plt.subplots(figsize=(8,5)); hot=a[a.scenario=='hang']; vals=[ci(hot[hot.algorithm==alg].session_reassignments) for alg in ALGS]
    ax.bar([x.upper() for x in ALGS],[z[0] for z in vals],yerr=[z[2] for z in vals],capsize=3);ax.set_ylabel('Разрешённые переназначения сессий');ax.set_title('Зависание сервера');ax.grid(axis='y',alpha=.25);save(fig,plots/'12_session_reassignments')
    c2=df[df.series=='C2'];fig,ax=plt.subplots(figsize=(10,5));x=np.arange(4);w=.35;keys2=[('loss','host'),('loss','realm'),('rate','host'),('rate','realm')]
    for i,scenario in enumerate(['overload','mixed']):
        vv=[ci(c2[(c2.scenario==scenario)&(c2.control==ct)&(c2.scope==sc)].success_pct) for ct,sc in keys2]
        ax.bar(x+(i-.5)*w,[z[0] for z in vv],w,yerr=[z[2] for z in vv],capsize=3,label='Все поддерживают' if scenario=='overload' else 'Каждый второй без DOIC')
    ax.set_xticks(x,[f'{a}/{b}' for a,b in keys2]);ax.set_ylabel('Своевременные успешные ответы, %');ax.legend();ax.grid(axis='y',alpha=.25);save(fig,plots/'13_doic_scope')
    e=df[df.series=='E']; keys_e=[(0,400),(1,200),(1,400),(1,700)];fig,ax=plt.subplots(figsize=(11,5));x=np.arange(4);w=.19
    for i,(scenario,rate) in enumerate([(s,r) for s in ['hang','crash'] for r in [600,1000]]):
        vv=[ci(e[(e.scenario==scenario)&(e.arrival_rate==rate)&(e.retries_enabled==rr)&(e.attempt_ms==at)].success_pct) for rr,at in keys_e]
        ax.bar(x+(i-1.5)*w,[z[0] for z in vv],w,yerr=[z[2] for z in vv],capsize=2,label=f'{SC_LABELS[scenario]}, {rate} запр./с')
    ax.set_xticks(x,['Без повторов','Повтор через 200 мс','Повтор через 400 мс','Повтор через 700 мс']);ax.set_ylabel('Своевременные успешные ответы, %');ax.legend(ncol=2,fontsize=9);ax.grid(axis='y',alpha=.25);save(fig,plots/'14_retry_sensitivity')
    e2=df[df.series=='E2'];fig,ax=plt.subplots(figsize=(8,5));x=np.arange(4);w=.35
    for i,retry in enumerate([0,1]):
        vv=[ci(e2[e2.retries_enabled==retry][m]) for m in ['success_pct','rejected_pct','error_pct','timeout_pct']];ax.bar(x+(i-.5)*w,[z[0] for z in vv],w,yerr=[z[2] for z in vv],capsize=3,label=f'Доп. попыток: {retry}')
    ax.set_xticks(x,['Успех','Отклонение','Ошибка','Нет ответа']);ax.set_ylabel('Доля исходных запросов, %');ax.set_title('Физический предел сервера: 100 запросов');ax.legend();ax.grid(axis='y',alpha=.25);save(fig,plots/'15_busy_responses')
    # Explicit outcomes, no invented results.
    report=['# Результаты контрольной серии', '', f"Профиль: `{selection['profile']}`. Выполнено прогонов: {len(df)}. Результаты относятся только к математической модели.", '', '## Предварительный выбор (A–C)', '', 'Порядок алгоритмов: '+', '.join(selection['algorithm_ranking'])+'.', f"Интервал проверок: {selection['watchdog_s']} с; дополнительная попытка: {selection['retries']}.", 'Порядок режимов перегрузки: '+', '.join(selection['control_ranking'])+'.', '', '## Проверка M/M/1', '', '| λ, запр./с | Теория, мс | Модель, мс | 95% ДИ (полуширина), мс | Ошибка, % | Закон Литтла: средн. откл., % |','|---:|---:|---:|---:|---:|---:|']
    for _,r in theory.iterrows():report.append(f"| {r.rate:g} | {r.theory_ms:.3f} | {r.observed_mean_ms:.3f} | {r.ci95_half_ms:.3f} | {r.relative_error_pct:+.2f} | {r.mean_little_relative_error_pct:.2f} |")
    report+=['','## Средняя доля успеха на отдельных сценариях A, %','','| Сценарий | WRR | LOR | P2C | CH | Bounded |','|---|---:|---:|---:|---:|---:|']
    for s in scenarios:report.append('| '+s+' | '+' | '.join(f"{a[(a.scenario==s)&(a.algorithm==alg)].success_pct.mean():.3f}" for alg in ALGS)+' |')
    report+=['','## Комплексная проверка D (другие seed)','']+[f"{i+1}. {v['algorithm']}/{v['control']}, интервал {v['watchdog_s']} с, повторов {v['retries']}." for i,v in enumerate(selection['variants'])]+['','| Сценарий | Базовая | Вариант 2 | Вариант 3 |','|---|---:|---:|---:|']
    for j,s in enumerate(ds):report.append('| '+s+' | '+' | '.join(f"{d[d.case==f'D{i*len(ds)+j+1:03d}'].success_pct.mean():.3f}" for i in range(3))+' |')
    report+=['','Интерпретировать вместе с p99, ошибками, отклонениями и повторными попытками; см. `aggregate_long.csv` и `paired_differences.csv`. Доверительные интервалы относятся к среднему метрик отдельных независимых прогонов. Это не эксперимент с реальными freeDiameter, PAiCore DRA или другими продуктами.']
    (out/'RESULTS.md').write_text('\n'.join(report)+'\n',encoding='utf-8');print(f'Analyzed {len(df)} runs; charts saved to {plots}')
if __name__=='__main__':main()
