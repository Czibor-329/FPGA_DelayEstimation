"""Summarize one instrumented U10M run from closed evidence and its small log.

No estimator/scorer execution or request, expected, output, asset or binary
payload reads. Sample extrapolations and clock sensitivities are diagnostic.
"""
import argparse
import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess

ROOT=Path(__file__).resolve().parents[1]
QUERY=('read_parse','normalize','derive','correction_addresses','prefetch','fused_evaluate_and_tail','endpoint','write_copy_format')
V=('v_decode','v_propagate','v_select','v_store')
H=('h_decode','h_propagate','h_select','h_store')
RESIZE=('v_resize_zero_fill','h_resize_zero_fill')

def need(ok,msg):
    if not ok:raise ValueError(msg)

def local(value):
    text=str(value).replace('\\','/')
    for prefix in ('/mnt/d/project/RD_EDA_minimal/','D:/project/RD_EDA_minimal/'):
        if text.startswith(prefix):text=text[len(prefix):]
    p=(ROOT/text).resolve();need(p.is_relative_to(ROOT),'Path outside minimal workspace');return p

def same(a,b):return (a['bytes'],a['sha256'])==(b['bytes'],b['sha256'])

def sig(p):
    s=p.stat();return (s.st_size,s.st_mtime_ns,s.st_ctime_ns)

class Evidence:
    def __init__(self):self.cache={}
    def raw(self,path):
        p=local(path)
        if p not in self.cache:
            before=sig(p);need(before[0]<=8*1024*1024,'Unexpectedly large metadata/source input')
            data=p.read_bytes();need(sig(p)==before,'Evidence changed during read')
            self.cache[p]=(data,dict(path=p.relative_to(ROOT).as_posix(),bytes=len(data),sha256=hashlib.sha256(data).hexdigest()),before)
        return self.cache[p][0]
    def doc(self,path):return json.loads(self.raw(path))
    def info(self,path):self.raw(path);return self.cache[local(path)][1]
    def close(self):
        for p,(raw,info,before) in self.cache.items():
            need(sig(p)==before and hashlib.sha256(p.read_bytes()).hexdigest()==info['sha256'],'Evidence changed before closure')

def stage_estimate(row,clock):
    for key in ('calls','units','sampled_calls','sampled_units','sampled_cpu_ns','sampled_nested_io_cpu_ns'):
        need(type(row[key]) is int and row[key]>=0,'Invalid stage counter')
    need(row['sampled_calls']<=row['calls'] and row['sampled_units']<=row['units'] and
         row['sampled_nested_io_cpu_ns']<=row['sampled_cpu_ns'],'Inconsistent stage counters')
    if not row['sampled_units']:
        return dict(**row,unit_sample_fraction=0,extrapolation_available=False)
    scale=row['units']/row['sampled_units']
    gross=row['sampled_cpu_ns'];nonio=gross-row['sampled_nested_io_cpu_ns'];calls=row['sampled_calls']
    adjusted=lambda cost: max(0,nonio-calls*cost)*scale/1e9
    return dict(**row,unit_sample_fraction=row['sampled_units']/row['units'],
        call_sample_fraction=row['sampled_calls']/row['calls'],extrapolation_available=True,unit_expansion_factor=scale,
        estimated_gross_cpu_s=gross*scale/1e9,
        estimated_nested_io_cpu_s=row['sampled_nested_io_cpu_ns']*scale/1e9,
        estimated_non_io_cpu_s=nonio*scale/1e9,
        empty_clock_interval_sensitivity=dict(assumed_empty_intervals_per_sampled_mark=1,
            observed_min_ns=clock[0],observed_median_ns=clock[1],observed_max_ns=clock[2],
            low_non_io_cpu_s=adjusted(clock[2]),median_non_io_cpu_s=adjusted(clock[1]),high_non_io_cpu_s=adjusted(clock[0]),
            interpretation='One assumed empty clock interval per sampled mark; illustrative sensitivity only, not correction truth, confidence interval or bound on bookkeeping/cache perturbation.'))

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--summary',default='build/eval/w-stage-profile-U10M-v1/summary.json')
    ap.add_argument('--input-manifest',default='build/experiments/stage-profile-input-U10M-v1/manifest.json')
    ap.add_argument('--build-manifest',default='build/pgo/w-stage-profile-01/manifest.json')
    ap.add_argument('--source-commit',required=True)
    ap.add_argument('--out-dir',default='build/experiments/stage-profile-summary-U10M-v1')
    a=ap.parse_args();out=local(a.out_dir);need(not out.exists() and out.is_relative_to(ROOT/'build'),'Fresh build output directory required')
    ev=Evidence();tool=ev.info(__file__)
    summary=ev.doc(a.summary);prep=ev.doc(a.input_manifest);build=ev.doc(a.build_manifest)
    need(summary['status']=='passed_local_checks' and len(summary['runs'])==len(summary['inputs'])==1,'Need one closed successful run')
    need(summary['artifacts_unchanged'] and summary['inputs_and_goldens_unchanged'],'Final identity closure missing')
    run=summary['runs'][0];need(run['returncode']==0 and run['failure'] is None and run['repeat']==1,'Failed/repeated diagnostic run')
    need(prep['status']=='passed' and prep['rows']==run['score']['rows']==summary['input_rows_per_repeat']==10000000,'Wrong diagnostic dataset')
    need(same(run['input'],prep['request']) and same(run['input']['golden'],prep['golden']) and
         same(run['output_identity'],prep['expected']),'Diagnostic request/gold/output differs from registered frozen W prefix')
    need(run['score']['all_query_fields_match'] and run['scoring']['returncode']==0 and run['scoring']['executed'],'Strict query/score failed')
    need(run['peak_rss_bytes']<=2000000000 and run['sampled_max_threads']==1,'Diagnostic resource gate failed')
    need(build['status']=='complete' and build['pgo'] is True and build['binary_sha256']==summary['binary']['sha256'] and
         build['binary_bytes']==summary['binary']['bytes'] and '-DRING_STAGE_PROFILE' in build['use_command'],'PGO/instrumentation identity mismatch')
    need(build['asset_sha256']=={k:v['sha256'] for k,v in summary['assets']['files'].items()},'PGO/evaluation assets differ')
    commit=subprocess.check_output(['git','rev-parse','--verify',a.source_commit+'^{commit}'],cwd=ROOT,text=True).strip()
    source_checks=[]
    for name,wanted in build['dependencies'].items():
        need(name.startswith('src/') and '..' not in Path(name).parts,'Unsafe source dependency')
        data=subprocess.check_output(['git','show',commit+':'+name],cwd=ROOT)
        actual=hashlib.sha256(data).hexdigest();need(actual==wanted,'Compiled dependency differs from commit: '+name)
        source_checks.append(dict(path=name,sha256=actual,exact=True))
    builder=subprocess.check_output(['git','show',commit+':tools/build_pgo.py'],cwd=ROOT)
    need(hashlib.sha256(builder).hexdigest()==build['tool_sha256'],'Build tool differs from commit')
    log=ev.raw(run['log']).decode('utf-8');lines=[line for line in log.splitlines() if line.startswith('RING_STAGE_PROFILE ')]
    need(len(lines)==1,'Need exactly one complete stage profile record')
    profile=json.loads(lines[0].split(' ',1)[1]);need(profile['schema']==1,'Unknown profile schema')
    stages=profile['stages'];need(set(stages)==set(QUERY+V+H+RESIZE),'Unexpected stage set')
    clock=tuple(profile['clock_pair_'+k+'_ns'] for k in ('min','median','max'))
    need(0<=clock[0]<=clock[1]<=clock[2],'Invalid empty clock calibration')
    for names in (QUERY,V,H):
        counters=[tuple(stages[k][f] for f in ('calls','units','sampled_calls','sampled_units')) for k in names]
        need(len(set(counters))==1,'Stage boundaries/counters disagree within family')
    need(stages[QUERY[0]]['units']==10000000 and profile['query_sample_hash_mask']==31 and profile['startup_tile_sample_hash_mask']==63,'Wrong sample/row contract')
    need(profile['read_io']['bytes']==prep['request']['bytes'] and profile['write_io']['bytes']==prep['expected']['bytes'],'Full CSV IO byte totals differ')
    derived={name:stage_estimate(row,clock) for name,row in stages.items()}
    io={name:dict(**profile[name],cpu_s=profile[name]['cpu_ns']/1e9,
        clock_interval_sensitivity_s=[max(0,profile[name]['cpu_ns']-profile[name]['calls']*clock[2])/1e9,
                                      max(0,profile[name]['cpu_ns']-profile[name]['calls']*clock[0])/1e9]) for name in ('read_io','write_io')}
    full_io=io['read_io']['cpu_s']+io['write_io']['cpu_s']
    def budget(names,resize=None):
        selected=list(names)+([resize] if resize else [])
        return dict(estimated_gross_cpu_s=math.fsum(derived[n]['estimated_gross_cpu_s'] for n in selected),
            estimated_non_io_cpu_s=math.fsum(derived[n]['estimated_non_io_cpu_s'] for n in selected),
            clock_sensitivity_non_io_cpu_s=[math.fsum(derived[n]['empty_clock_interval_sensitivity'][k] for n in selected)
                                           for k in ('low_non_io_cpu_s','high_non_io_cpu_s')])
    qb=budget(QUERY);qb['measured_full_CSV_io_cpu_s']=full_io
    qb['estimated_non_io_plus_measured_full_io_cpu_s']=qb['estimated_non_io_cpu_s']+full_io
    qb['clock_sensitivity_non_io_plus_measured_io_cpu_s']=[x+full_io for x in qb['clock_sensitivity_non_io_cpu_s']]
    qb['measured_internal_query_cpu_s']=run['estimator_fields']['query_cpu_s']
    memory={}
    for name in ('memory_after_init','memory_after_query'):
        m=profile[name]
        memory[name]=dict(**m,anon_huge_fraction_of_anonymous=(m['anon_huge_kb']/m['anonymous_kb'] if m['readable'] and m['anonymous_kb'] else None),
                         anon_huge_fraction_of_RSS=(m['anon_huge_kb']/m['rss_kb'] if m['readable'] and m['rss_kb'] else None))
    ev.close()
    result=dict(schema='stage-profile-summary-v1',status='passed_diagnostic_evidence_checks',created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
        scope='One instrumented U10M diagnostic. No candidate ranking, platform timing extrapolation, statistical confidence or official performance acceptance.',
        rows=10000000,executions=1,expected_output_verified=True,output_identity=run['output_identity'],
        run=dict(cpu_s=run['cpu_s'],user_s=run['user_s'],system_s=run['system_s'],wall_s=run['wall_s'],
                 peak_rss_bytes=run['peak_rss_bytes'],sampled_max_threads=run['sampled_max_threads'],command=run['command']),
        internal_times=run['estimator_fields'],profile=profile,stages=derived,CSV_IO=io,query_budget=qb,
        startup_V_budget=budget(V,'v_resize_zero_fill'),startup_H_budget=budget(H,'h_resize_zero_fill'),memory=memory,
        source_build=dict(source_commit=commit,dependencies=source_checks,build_manifest=ev.info(a.build_manifest),binary=summary['binary'],compiler=build['compiler'],
                          profiles=build['profiles'],profiles_rehashed=False,profile_hashes_inherited_from_build=True),
        evidence=dict(summary=ev.info(a.summary),input_manifest=ev.info(a.input_manifest),log=ev.info(run['log']),tool=tool),
        notes=['Sample estimates use actual total/sample units, not nominal32x/64x. Deterministic hash sampling is not a random-trial confidence interval.',
               'Sampled stage CPU already includes sampled_nested_io_cpu_ns. Never add full IO to gross stage sums; replace the sampled IO component with measured full IO only as a diagnostic reconciliation.',
               'Full IO records cover CSV fread/fwrite CPU only, including final EOF read and output flush outside sampled stage boundaries. They exclude asset-loading IO and storage wait/physical-device bytes.',
               'Empty clock-pair min/median/max provide a one-interval-per-mark sensitivity model only. Bookkeeping, counter writes, nested IO clock calls, cache perturbation and sampling variation remain unbounded by it.',
               'Memory after_init is captured after model construction, before query batch/CSV buffer allocation. After_query is a snapshot, not the peak; peakRSS comes from evaluator wait4/proc.',
               'THP fractions are AnonHugePages/Anonymous and AnonHugePages/Rss from smaps_rollup; enabled/defrag strings are observed settings only. No system configuration was changed.',
               'The instrumented binary is not the released W binary. Complete output SHA equals the registered frozen-W10M prefix; no W formal benchmark was repeated.',
               'No large payload was rehashed by this summary tool. Existing strict evaluator output hash and build identities are inherited from closed records.'],
        platform_time_score=None,platform_composite_score=None)
    out.mkdir(parents=True)
    (out/'summary.json').write_text(json.dumps(result,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    text=['# U10M stage diagnostic','',f"One instrumented run; output SHA matches frozen W. CPU {run['cpu_s']:.6f}s; RSS {run['peak_rss_bytes']:,}B; threads {run['sampled_max_threads']}.",'',
          f"Measured CSV IO CPU: read {io['read_io']['cpu_s']:.6f}s, write {io['write_io']['cpu_s']:.6f}s. These CPU costs are not storage wall times.",'',
          '| Stage | Sample units / total | Gross estimated CPU s | Non-IO estimate s | Empty-clock sensitivity s |',
          '| --- | ---: | ---: | ---: | --- |']
    for name,row in derived.items():
        x=row['empty_clock_interval_sensitivity']
        text.append(f"| {name} | {row['sampled_units']:,} / {row['units']:,} | {row['estimated_gross_cpu_s']:.6f} | {row['estimated_non_io_cpu_s']:.6f} | {x['low_non_io_cpu_s']:.6f}–{x['high_non_io_cpu_s']:.6f} |")
    text += ['',f"Query non-IO estimate plus measured IO: {qb['estimated_non_io_plus_measured_full_io_cpu_s']:.6f}s, versus measured internal query {qb['measured_internal_query_cpu_s']:.6f}s. The mismatch is retained; estimates are not forced to sum to total.",'']
    for name,m in memory.items():
        if m['readable']:text.append(f"{name}: THP/anonymous {100*m['anon_huge_fraction_of_anonymous']:.3f}%, THP/RSS {100*m['anon_huge_fraction_of_RSS']:.3f}%.")
    text += ['']+['- '+note for note in result['notes']]+['','Platform time/composite scores: unverified.']
    (out/'README.md').write_text('\n'.join(text)+'\n',encoding='utf-8')
    print(json.dumps(dict(status=result['status'],output=str(out/'summary.json'),full_csv_io_cpu_s=full_io,query_budget=qb)))

if __name__=='__main__':main()
