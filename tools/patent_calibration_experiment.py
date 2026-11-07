"""One frozen three-arm calibration experiment; never edits the shipping model.

Run in WSL: python3 tools/patent_calibration_experiment.py prepare|fit|build|validate|bench|report
All mutable files live in build/experiments/patent-calibration-v1.
"""
import argparse, csv, hashlib, json, os, re, subprocess, sys, time, zipfile
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT/'build/experiments/patent-calibration-v1'
JOINT = ROOT/'build/experiments/lut-U50M-l120-joint-v1/manifest.json'
NATIVE = ROOT/'build/eval/l120-fit-winner-native-development-v2/manifest.json'
PACKAGE = ROOT/'dist/candidates/ring-l120-fit-winner-20261104.zip'
ASSETS = ROOT/'build/release-smoke/l120-fit-winner/bin/assets'
NAMES = ['uniform01-1m','coordinate-balanced1m','mechanism-balanced1m']
ARMS = ['baseline','displacement','terrain']
DIM = 239*1099
MINIMUM = 128
MIN_PAIRS = 4

def sha(p):
    with Path(p).open('rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()
def read(p): return json.loads(Path(p).read_text())
def save(p,x):
    with Path(p).open('x') as f: json.dump(x,f,indent=2,ensure_ascii=False); f.write('\n')
def ident(p): return dict(path=str(p),bytes=Path(p).stat().st_size,sha256=sha(p))
def verify(d):
    p=Path(d['path']); assert p.stat().st_size==d['bytes'] and sha(p)==d['sha256'],p
    return p
def split(pair):
    h=pair.astype(np.uint64)^np.uint64(0x202611050001)
    h=(h^(h>>30))*np.uint64(0xbf58476d1ce4e5b9)
    h=(h^(h>>27))*np.uint64(0x94d049bb133111eb)
    return (h^(h>>31))%10<7
def metric(y,p,b):
    a=np.abs(p.astype(np.int64)-y); old=np.abs(b.astype(np.int64)-y)
    losses=np.where(y>0,np.tanh(4*a/np.maximum(y,1)),p!=0)
    oldloss=np.where(y>0,np.tanh(4*old/np.maximum(y,1)),b!=0)
    return dict(rows=len(y),accuracy=float(100*(1-losses.mean())),
        delta=float(100*(oldloss-losses).mean()),mae=float(a.mean()),
        improved=int((a<old).sum()),harmed=int((a>old).sum()),
        exact_harmed=int(((b==y)&(p!=y)).sum()),new_over=int(((b<=y)&(p>y)).sum()),
        changed=int((p!=b).sum()),exact=int((p==y).sum()))

def prepare():
    OUT.mkdir(exist_ok=False)
    expected='539bef44635a246870a2f2abf0594d5f7ea30b4dfa4575203ae7427a8da71eb1'
    pkg=ident(PACKAGE); assert pkg['sha256']==expected
    archive=ROOT/'build/release-provenance/l120-fit-winner/manifest-matched-source.zip'
    frozen=read(ROOT/'build/pgo/l120-fit-winner-01/manifest.json')
    with zipfile.ZipFile(archive) as z:
        for name in z.namelist():
            dest=(OUT/'source'/name).resolve()
            assert dest.is_relative_to((OUT/'source').resolve())
        z.extractall(OUT/'source')
    for name,h in frozen['dependencies'].items():
        p=OUT/'source'/name
        assert p.is_file() and sha(p)==h,(name,'snapshot differs from W')
    protocol=dict(created=time.strftime('%Y-%m-%dT%H:%M:%SZ',time.gmtime()),
        protected_package=pkg,source_archive=ident(archive),joint_manifest=ident(JOINT),
        native_manifest=ident(NATIVE),source_dependencies=frozen['dependencies'],
        arms={'baseline':'W (L120 + fixed U50M FIT + frozen winners)',
          'displacement':'mean(gold/W) per RAW directed dx,dy; round half up W*k',
          'terrain':'same ratio mean per raw dx,dy + 8 terrain bits; fallback displacement coefficient'},
        terrain_bits=['source valid mask !=65535','target valid mask !=65535',
          'source max reduced fee >0','target max reduced fee >0',
          'source changed mask !=0','target changed mask !=0',
          'normalized actual dx differs from projected dx','normalized geo exceeds net endpoint gap difference'],
        data=NAMES,fit_weight='one equal weight per row; three 1M sets pooled',
        split='raw directed coordinate pair; SplitMix64(seed 0x202611050001); hash%10<7 TRAIN; all ports remain together across datasets',
        min_train_rows=MINIMUM,min_distinct_train_pairs=MIN_PAIRS,
        sparse_fallback='displacement -> k=1; terrain -> displacement; no holdout-based per-key selection',
        gate='normalized valid && !zero && W>0; preserve other rows',
        precision='IEEE float64 coefficients; floor(W*k+0.5); no ratio clipping or shrinkage',
        tuning='one fit only; no parameter/key search or post-holdout refit',
        evaluation='per dataset TRAIN/HOLDOUT/all; family62 is overlapping diagnostic only; U02 full10M new-calibration check',
        timing='one full two-column U02 10M run per arm, same compiler/PGO policy/CPU; full CSV output; query and process CPU; local not platform',
        exposure='W was fitted on U01..05 and earlier U/C/M data were exposed; calibration holdout is not an independent final blind test',
        code=ident(Path(__file__)))
    save(OUT/'protocol.json',protocol)
    print('prepared',OUT,flush=True)

def load_dataset(name,d):
    from diagnose_accuracy import load_matrix
    gp=verify(d['golden']); bp=verify(d['expected']); dp=verify(d['diagnostics'])
    native=read(NATIVE)['datasets'][name]
    assert d['expected']['sha256']==native['output_sha256'] and native['all_bytes_equal_expected']
    x=load_matrix(dp); n=len(x)
    y=np.empty(n,np.int32); b=y.copy(); coords=np.empty((n,4),np.int16)
    req=OUT/(name+'.request.csv')
    with gp.open() as gf,bp.open() as bf,req.open('x',newline='') as rf:
        gr=csv.reader(gf); br=csv.reader(bf); wr=csv.writer(rf,lineterminator='\n')
        assert next(gr)==next(br)==['From','To','delay']; wr.writerow(['From','To'])
        for i,(g,p) in enumerate(zip(gr,br,strict=True)):
            assert g[:2]==p[:2]
            s=g[0].split('/')[0].split('_'); t=g[1].split('/')[0].split('_')
            coords[i]=int(s[1]),int(s[2]),int(t[1]),int(t[2]); y[i]=int(g[2]); b[i]=int(p[2]); wr.writerow(g[:2])
        assert i+1==n
    c=coords.astype(np.int64); pair=(c[:,1]*120+c[:,0])*66000+c[:,3]*120+c[:,2]
    key=(c[:,2]-c[:,0]+119)*1099+c[:,3]-c[:,1]+549
    assert ((key>=0)&(key<DIM)).all()
    terrain=np.zeros(n,np.int64)
    flags=[x[:,49]!=65535,x[:,50]!=65535,x[:,53]>0,x[:,54]>0,
           x[:,51]!=0,x[:,52]!=0,x[:,21]!=0,x[:,20]!=0]
    for bit,f in enumerate(flags): terrain|=f.astype(np.int64)<<bit
    active=(x[:,67]!=0)&(x[:,68]==0)&(b>0)
    result=dict(y=y,b=b,pair=pair,key=key,terrain=terrain,active=active,train=split(pair))
    np.savez(OUT/(name+'.npz'),**result)
    print('loaded',name,n,flush=True)
    return result

def fit_group(key,y,b,pair,mask):
    k=key[mask]; u,inv,count=np.unique(k,return_inverse=True,return_counts=True)
    ratios=y[mask].astype(np.float64)/b[mask]
    means=np.bincount(inv,weights=ratios)/count
    kp=np.empty(len(k),dtype=[('k','<i8'),('p','<i8')]); kp['k']=k;kp['p']=pair[mask]
    uniq=np.unique(kp); pairs=np.bincount(np.searchsorted(u,uniq['k']),minlength=len(u))
    supported=(count>=MINIMUM)&(pairs>=MIN_PAIRS)
    assert np.isfinite(means).all() and (means>=0).all()
    return dict(key=u[supported],value=means[supported],count=count[supported],pairs=pairs[supported],
                observed_keys=len(u),supported_keys=int(supported.sum()))

def lookup(k,table,default):
    pos=np.searchsorted(table['key'],k); hit=pos<len(table['key'])
    if len(table['key']): hit&=table['key'][np.minimum(pos,len(table['key'])-1)]==k
    else: hit[:]=False
    value=np.full(len(k),default,dtype=np.float64) if np.isscalar(default) else default.copy()
    value[hit]=table['value'][pos[hit]]
    return value,hit

def predict(d,base,terr):
    k,h=lookup(d['key'],base,1.0); kt,ht=lookup(d['key']*256+d['terrain'],terr,k)
    out={}
    for arm,coef in [('baseline',np.ones(len(k))),('displacement',k),('terrain',kt)]:
        p=d['b'].copy(); raw=np.floor(p[d['active']]*coef[d['active']]+0.5)
        assert ((raw>=0)&(raw<2**31)).all(); p[d['active']]=raw.astype(np.int32); out[arm]=p
    return out,h,ht

def emit_hash(name,t):
    cap=1
    while cap<2*len(t['key']): cap*=2
    keys=np.full(cap,0xffffffff,dtype=np.uint32); vals=np.ones(cap,np.float64)
    for k,v in zip(t['key'],t['value']):
        i=(int(k)*2654435761)&(cap-1)
        while keys[i]!=0xffffffff:i=(i+1)&(cap-1)
        keys[i]=k;vals[i]=v
    lines=[f'inline constexpr uint32_t {name}_mask={cap-1};',
        f'inline constexpr uint32_t {name}_keys[]={{'+','.join(str(int(k))+'u' for k in keys)+'};',
        f'inline constexpr double {name}_values[]={{'+','.join(float(v).hex() for v in vals)+'};',
        f'inline double {name}_get(uint32_t k,double fallback) {{ uint32_t i=k*2654435761u&{name}_mask; while({name}_keys[i]!=0xffffffffu) {{ if({name}_keys[i]==k)return {name}_values[i]; i=(i+1)&{name}_mask; }} return fallback; }}']
    return '\n'.join(lines),cap*12

def fit():
    protocol=read(OUT/'protocol.json'); assert sha(PACKAGE)==protocol['protected_package']['sha256']
    datasets=read(JOINT)['datasets']; data={name:load_dataset(name,datasets[name]) for name in NAMES}
    allx={k:np.concatenate([data[n][k] for n in NAMES]) for k in next(iter(data.values()))}
    mask=allx['active']&allx['train']
    base=fit_group(allx['key'],allx['y'],allx['b'],allx['pair'],mask)
    terr=fit_group(allx['key']*256+allx['terrain'],allx['y'],allx['b'],allx['pair'],mask)
    tables={}
    for name,t in [('base',base),('terrain',terr)]:
        np.savez(OUT/(name+'.table.npz'),**t)
        text,size=emit_hash(name,t); (OUT/(name+'.table.hpp')).write_text(text+'\n')
        tables[name]=dict(observed_keys=t['observed_keys'],supported_keys=t['supported_keys'],
                         bytes=size,min_ratio=float(t['value'].min()),max_ratio=float(t['value'].max()))
    results={}
    for name,d in data.items():
        pred,h,ht=predict(d,base,terr); np.savez(OUT/(name+'.predictions.npz'),**pred)
        result={}
        for splitname,mask in [('all',np.ones(len(h),bool)),('train',d['train']),('holdout',~d['train'])]:
            result[splitname]={arm:metric(d['y'][mask],p[mask],d['b'][mask]) for arm,p in pred.items()}
            result[splitname]['coverage']=dict(displacement=int((h&mask&d['active']).sum()),terrain=int((ht&mask&d['active']).sum()),
                coordinate_pairs=int(len(np.unique(d['pair'][mask]))))
        results[name]=result
        print(name,json.dumps(result['holdout']),flush=True)
    # Keep complete family62 separate; it overlaps the mechanism sample and is never extra training.
    name='family62-full200k'; d=load_dataset(name,datasets[name]); pred,h,ht=predict(d,base,terr)
    np.savez(OUT/(name+'.predictions.npz'),**pred)
    results[name]={'all':{arm:metric(d['y'],p,d['b']) for arm,p in pred.items()}}
    save(OUT/'fit-results.json',dict(tables=tables,datasets=results,train_rows=int(allx['train'].sum()),
         active_train_rows=int((allx['active']&allx['train']).sum()),protocol_sha256=sha(OUT/'protocol.json')))
    print('fit complete',tables,flush=True)

HEADER = r'''#pragma once
#include <cstdint>
#include <cmath>
namespace patent_calibration {
#include "base.table.hpp"
#if PATENT_ARM == 2
#include "terrain.table.hpp"
#endif
template<class Batch,class Normalized>
inline int64_t apply(const Batch& rows,const Normalized& n,size_t count,const dual150::Context& ctx,int* values) {
  int64_t total=0;
  for(size_t i=0;i<count;++i) {
    if(!n.valid[i]||n.zero[i]||values[i]<=0)continue;
    const auto& r=rows[i].query;
    uint32_t key=(int(r.x2)-int(r.x1)+119)*1099+int(r.y2)-int(r.y1)+549;
    double coef=base_get(key,1.0);
#if PATENT_ARM == 2
    int q=(n.dx[i]<0)|((n.dy[i]<0)<<1),ss=n.source_site[i],ts=n.target_site[i];
    const auto& s=ctx.profile[ctx.class_ids[q*66000+ss]];
    const auto& t=ctx.profile[ctx.class_ids[(q+4)*66000+ts]];
    int sy=ss/120,sx=ss%120,ty=ts/120,tx=ts%120;
    int excess=n.geo[i]-std::abs(int(arch::gx[tx])-int(arch::gx[sx]))-std::abs(int(arch::gy[ty])-int(arch::gy[sy]));
    uint32_t state=(s.valid_mask!=65535)|((t.valid_mask!=65535)<<1)|((s.max_fee>0)<<2)|((t.max_fee>0)<<3)
       |((s.change_mask!=0)<<4)|((t.change_mask!=0)<<5)|((tx-sx!=n.dx[i])<<6)|((excess!=0)<<7);
    coef=terrain_get(key*256+state,coef);
#endif
    int next=int(std::floor(values[i]*coef+0.5)); total+=next-values[i]; values[i]=next;
  }
  return total;
}
}
'''

def run(cmd,log,cwd=ROOT):
    with Path(log).open('xb') as f: subprocess.run(list(map(str,cmd)),cwd=cwd,stdout=f,stderr=subprocess.STDOUT,check=True)

def build():
    source=OUT/'source'; cpp=source/'src/ring/estimate.cpp'
    text=cpp.read_text(); assert 'patent_calibration' not in text
    # Snapshot only: production files and W archive remain untouched.
    text=text.replace('static double cpu_now() {','#if PATENT_ARM > 0\n#include "patent_calibration.hpp"\n#endif\nstatic double cpu_now() {',1)
    anchor='                for (size_t i = 0; i < n; i++)\n                    output.write(batch[i], values[i]);'
    assert text.count(anchor)==1
    text=text.replace(anchor,'#if PATENT_ARM > 0\n                sum+=patent_calibration::apply(batch,normalized,n,residual_context,values.data());\n#endif\n'+anchor)
    cpp.write_text(text)
    (cpp.parent/'patent_calibration.hpp').write_text(HEADER)
    for name in ['base','terrain']:(cpp.parent/(name+'.table.hpp')).write_bytes((OUT/(name+'.table.hpp')).read_bytes())
    flags=['-O3','-std=c++17','-mavx2','-mtune=alderlake','-static','-s',
           '-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS','-DRING_NO_SHIFT_PREFETCH',
           '-DRING_FOREST_LUT_TABLE_HEADER="../../components/forest/forest_lut_support_adapter.hpp"',
           '-DRING_ENDPOINT_LAZY120','-DRING_ENDPOINT_LAZY120_FROZEN_WINNERS']
    compiler='/usr/bin/x86_64-linux-gnu-g++-15'; records={}
    for armno,arm in enumerate(ARMS):
        folder=OUT/'bin'/arm; folder.mkdir(parents=True,exist_ok=False)
        profile=folder/'profile'; profile.mkdir(); exe=folder/'estimate'
        common=[compiler,*flags,f'-DPATENT_ARM={armno}']
        generate=[*common,'-fprofile-generate='+str(profile),str(cpp),'-o',str(exe),'-llzma']
        run(generate,folder/'compile-generate.log')
        for j,inp in enumerate([ROOT/'build/samples/uniform01_1m.request.csv',ROOT/'data/public/public.csv']):
            run(['taskset','-c','2',exe,'-in',inp,'-out',folder/f'train-{j}.csv','--graph',ASSETS,'--model',ASSETS,
                 '--corner',ASSETS/'corner_core36_h48_q4_pruned_none_packed.pack.xz'],folder/f'train-{j}.log')
        use=[*common,'-fprofile-use='+str(profile),'-fprofile-correction','-Werror=missing-profile','-Werror=coverage-mismatch',str(cpp),'-o',str(exe),'-llzma']
        run(use,folder/'compile-use.log')
        records[arm]=dict(binary=ident(exe),generate=generate,use=use)
        print('built',arm,flush=True)
    save(OUT/'build.json',dict(compiler=ident(compiler),records=records,source=ident(cpp),header=ident(cpp.parent/'patent_calibration.hpp')))

def native(arm,inp,output,log):
    exe=OUT/'bin'/arm/'estimate'
    return ['taskset','-c','2',exe,'-in',inp,'-out',output,'--graph',ASSETS,'--model',ASSETS,
            '--corner',ASSETS/'corner_core36_h48_q4_pruned_none_packed.pack.xz']

def validate():
    folder=OUT/'validation';folder.mkdir(exist_ok=False)
    checks=[]
    for name in NAMES+['family62-full200k']:
        expected=np.load(OUT/(name+'.predictions.npz'))
        for arm in ARMS:
            output=folder/(name+'.'+arm+'.csv');log=output.with_suffix('.log')
            run(native(arm,OUT/(name+'.request.csv'),output,log),log)
            with output.open() as f,(OUT/(name+'.request.csv')).open() as q:
                rr=csv.reader(f); qr=csv.reader(q);assert next(rr)==['From','To','delay'];next(qr)
                p=expected[arm]
                for i,(row,request) in enumerate(zip(rr,qr,strict=True)):
                    assert row[:2]==request and int(row[2])==p[i],(name,arm,i,row,int(p[i]))
                assert i+1==len(p)
            checks.append(dict(dataset=name,arm=arm,rows=len(p),output=ident(output)))
        print('validated',name,flush=True)
    # Non-multiple-of-eight and batch tail: 267 real rows, all three arms.
    name=NAMES[0]; request=folder/'tail267.request.csv'
    with (OUT/(name+'.request.csv')).open('rb') as s,request.open('xb') as d:
        for _ in range(268):d.write(next(s))
    expected=np.load(OUT/(name+'.predictions.npz'))
    for arm in ARMS:
        output=folder/(arm+'.tail267.csv');log=output.with_suffix('.log')
        run(native(arm,request,output,log),log)
        with output.open() as f:r=csv.reader(f);next(r);actual=np.array([int(row[2]) for row in r])
        assert np.array_equal(actual,expected[arm][:267])
    # Architecture-invalid endpoint and identical pin: they must stay zero,
    # including the short scalar-only batch not represented in the active fit data.
    request=folder/'inactive.request.csv'
    request.write_text('From,To\nSRB_119_20/ZSEA[0],SRB_40_20/ISEA[0]\nSRB_84_356/ZLE[0],SRB_84_356/ZLE[0]\n')
    for arm in ARMS:
        output=folder/(arm+'.inactive.csv');log=output.with_suffix('.log')
        run(native(arm,request,output,log),log)
        with output.open() as f:r=csv.reader(f);next(r);assert [int(row[2]) for row in r]==[0,0]
    save(folder/'manifest.json',dict(status='passed',checks=checks,tail_rows=267,inactive_rows=2,protected_package_unchanged=sha(PACKAGE)==read(OUT/'protocol.json')['protected_package']['sha256']))

def bench():
    assert read(OUT/'validation/manifest.json')['status']=='passed'
    folder=OUT/'benchmark';folder.mkdir(exist_ok=False)
    assets=read(ROOT/'build/pgo/l120-fit-winner-01/manifest.json')['asset_sha256']
    for name,h in assets.items():assert sha(ASSETS/Path(name).name)==h,name
    save(folder/'asset-audit.json',dict(expected=assets,status='all frozen W assets match'))
    golden=ROOT/'data/uniform_1b/data_02.csv'; request=folder/'U02.request.csv'
    with golden.open('rb') as s,request.open('xb') as d:
        assert next(s).strip()==b'From,To,delay';d.write(b'From,To\n')
        for line in s:d.write(line.rsplit(b',',1)[0]+b'\n')
    save(folder/'inputs.json',dict(golden=ident(golden),request=ident(request)))
    records={}
    # One preregistered order, no fastest-run selection. Warm files before every arm equally.
    for arm in ARMS:
        # Never time alongside another repository workload. Inspect both ends
        # of each run as well; retain evidence rather than claiming isolation.
        while True:
            processes=subprocess.check_output(['ps','-eo','pid,comm,args'],text=True)
            conflicts=[line for line in processes.splitlines() if
                ('/RD_EDA_minimal/' in line or 'python3 -u tools/' in line) and
                'patent_calibration_experiment.py' not in line and
                not re.search(r'\b(sh|bash|ps)\b',line)]
            if not conflicts:break
            print('waiting for timing window',conflicts,flush=True);time.sleep(10)
        for p in [request,*sorted(ASSETS.iterdir())]:
            if p.is_file():
                with p.open('rb') as f:
                    while f.read(8<<20):pass
        others=subprocess.check_output(['ps','-eo','pid,pcpu,comm,args'],text=True)
        (folder/(arm+'.processes.txt')).write_text(others)
        output=folder/(arm+'.csv');log=folder/(arm+'.log');timer=folder/(arm+'.time.json')
        cmd=['/usr/bin/time','-f','{"user_s":%U,"sys_s":%S,"wall_s":%e,"maxrss_kb":%M}','-o',timer,*native(arm,request,output,log)]
        run(cmd,log)
        (folder/(arm+'.processes-after.txt')).write_text(subprocess.check_output(['ps','-eo','pid,pcpu,comm,args'],text=True))
        txt=log.read_text(); last=[l for l in txt.splitlines() if l.startswith('rows=')][-1]
        stats={k:float(v) for k,v in re.findall(r'(\w+)=([0-9.]+)',last)}
        records[arm]=dict(process=read(timer),internal=stats,binary=ident(OUT/'bin'/arm/'estimate'),output=ident(output))
        print('timed',arm,json.dumps(records[arm]['process']),last,flush=True)
    scorer=ROOT/'build/tools/reference-group25000-v1/score'
    for arm in ARMS:
        score=folder/(arm+'.score.json')
        run([scorer,golden,folder/(arm+'.csv'),folder/'baseline.csv'],score)
        obj=read(score);records[arm]['score_file']=ident(score)
        print('scored',arm,str(obj)[:500],flush=True)
    save(folder/'manifest.json',dict(records=records,status='complete',scope='single observations; local warm-file timing, not platform or statistical significance'))

def report():
    f=read(OUT/'fit-results.json'); b=read(OUT/'benchmark/manifest.json')
    protected=ident(PACKAGE);assert protected==read(OUT/'protocol.json')['protected_package']
    rows={}
    base_query=b['records']['baseline']['internal']['query_cpu_s']
    for arm in ARMS:
        s=read(OUT/'benchmark'/(arm+'.score.json')); timing=b['records'][arm]
        assert s['rows']==10000000 and s['checksum']==int(timing['internal']['checksum'])
        rows[arm]=dict(accuracy=s['accuracy'],comparison=s['comparison'],
            query_cpu_s=timing['internal']['query_cpu_s'],
            query_cpu_change_percent=100*(timing['internal']['query_cpu_s']/base_query-1),
            full_process_cpu_s=timing['process']['user_s']+timing['process']['sys_s'],
            internal_total_cpu_s=timing['internal']['total_cpu_s'],
            wall_s=timing['process']['wall_s'],peak_rss_bytes=timing['internal']['peak_rss_bytes'])
    save(OUT/'comparison.json',dict(decision='保留 W；本次两个固定候选均降分、增时，不晋升，不替换现有包。',
        U02_10m=rows,development_holdouts={n:f['datasets'][n]['holdout'] for n in NAMES},
        evidence_scope='320万条开发记录实现等价；每组一次1000万条完整两列CSV实测；固定CPU2、相同编译器及PGO训练策略；本地热文件计时，不是平台成绩或重复试验显著性。',
        interpretation='失败限定于本次比值均值及8位粗地形状态；不是所有地形校准无效的证明。训练数据混合U/C/M，已有W模型和开发数据此前均已暴露。',
        tables=f['tables'],protected_package=protected,
        reproduction_phases=['prepare','fit','build','validate','bench','report'],tool=str(Path(__file__))))
    save(OUT/'completion.json',dict(status='complete',protected_package=protected,fit=ident(OUT/'fit-results.json'),
         benchmark=ident(OUT/'benchmark/manifest.json'),validation=ident(OUT/'validation/manifest.json'),
         executed_tool=ident(Path(__file__)),decision='retain W; both frozen ratio candidates lose accuracy on all three grouped holdouts'))
    print(json.dumps(rows,ensure_ascii=False))

if __name__=='__main__':
    a=argparse.ArgumentParser();a.add_argument('phase',choices=['prepare','fit','build','validate','bench','report']);args=a.parse_args()
    if sys.platform!='linux':raise SystemExit('Run in WSL/Linux')
    globals()[args.phase]()
