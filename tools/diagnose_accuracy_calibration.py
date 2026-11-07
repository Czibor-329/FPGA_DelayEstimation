"""Development-only, deterministic official-loss calibration experiments.

Reads only an explicitly supplied diagnostic partition. All candidates and
their immutable protocol are written to a new experiment directory. The
shipping forest is never changed. No route search or golden query cache is
used: exported parameters are reusable feature/leaf calibration tables.
"""
import argparse
import csv
import json
import re
from pathlib import Path
import numpy as np
from diagnose_accuracy import ROOT, FEATURES, load_matrix, save, sha


def loss(y,p):
    return np.where(y>0,np.tanh(4*np.abs(p-y)/np.maximum(y,1)),p!=0)


def pair_split(x):
    source=x[:,24].astype(np.uint64)*120+x[:,23].astype(np.uint64)
    target=x[:,26].astype(np.uint64)*120+x[:,25].astype(np.uint64)
    h=(source*66000+target)^np.uint64(0x202611040001)
    h=(h^(h>>30))*np.uint64(0xbf58476d1ce4e5b9)
    h=(h^(h>>27))*np.uint64(0x94d049bb133111eb)
    h=h^(h>>31)
    return h%10<7


def fit_table(y,p,key,train,minimum,lo,hi):
    size=int(key.max())+1
    k=key[train];a=y[train];b=p[train]
    counts=np.bincount(k,minlength=size)
    original=np.bincount(k,weights=loss(a,np.maximum(0,b)),minlength=size)
    best=original.copy();offset=np.zeros(size,dtype=np.int16)
    # Prefer zero, then smaller magnitude; tie candidates never overwrite.
    choices=sorted(range(lo,hi+1),key=lambda d:(abs(d),d))
    for delta in choices:
        if delta==0:continue
        cost=np.bincount(k,weights=loss(a,np.maximum(0,b+delta)),minlength=size)
        improve=(counts>=minimum)&(cost<best-1e-12)
        best[improve]=cost[improve];offset[improve]=delta
    return offset,counts


def mixed_key(*parts):
    result=np.zeros(len(parts[0][0]),dtype=np.int64)
    for value,radix in parts:
        value=np.asarray(value,dtype=np.int64)
        if value.min()<0 or value.max()>=radix:raise ValueError('key radix')
        result=result*radix+value
    return result


def read_forest(path):
    text=Path(path).read_text()
    def array(name):
        return re.search(r'\b'+name+r'\[\]\s*=\s*\{(.*?)\};',text,re.S).group(1)
    fids=np.array([int(s) for s in re.findall(r'-?\d+',array('FEATURE_IDS'))])
    splits=np.array([list(map(int,m)) for m in re.findall(r'\{(-?\d+),(-?\d+)\}',array('SPLITS'))])
    trees=np.array([list(map(int,m)) for m in re.findall(r'\{(-?\d+),(-?\d+),(-?\d+)\}',array('TREES'))])
    leaves=np.array([int(s) for s in re.findall(r'-?\d+',array('LEAVES'))],dtype=np.int64)
    return text,fids,splits,trees,leaves


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--golden',required=True,type=Path)
    parser.add_argument('--details',required=True,type=Path)
    parser.add_argument('--output-dir',required=True,type=Path)
    parser.add_argument('--base',choices=['final','plus_median'],default='final')
    parser.add_argument('--skip-forest',action='store_true')
    args=parser.parse_args()
    args.output_dir.mkdir(parents=True,exist_ok=False)
    x=load_matrix(args.details)
    with args.golden.open(newline='') as f:
        reader=csv.reader(f);next(reader);y=np.fromiter((int(r[-1]) for r in reader),dtype=np.int32)
    if len(x)!=len(y):raise ValueError('Row mismatch')
    base=x[:,64 if args.base=='final' else 0].astype(np.int32);train=pair_split(x);hold=~train
    def evaluate(p):
        e=loss(y,p)
        return dict(train_accuracy=100*(1-float(e[train].mean())),
                    holdout_accuracy=100*(1-float(e[hold].mean())),
                    all_accuracy=100*(1-float(e.mean())),
                    changed=int((p!=base).sum()),max_abs_change=int(np.max(np.abs(p-base))))
    protocol=dict(schema=1,source_golden=str(args.golden.resolve()),source_details=str(args.details.resolve()),
        golden_sha256=sha(args.golden),details_sha256=sha(args.details),
        split='directed normalized source_site*66000+target_site; xor 0x202611040001; SplitMix64 finalizer; modulo10<7 trains',
        train_rows=int(train.sum()),holdout_rows=int(hold.sum()),
        split_scope='Development holdout only: whole partition was already inspected diagnostically.',
        objective='mean tanh(4*abs(max(0,p+delta)-gold)/gold); gold0 exact-match convention; no extra weights',
        table_minimum=128,table_delta_range=[-48,64],forest_minimum=128,forest_delta_range=[-32,32],
        forest_sweeps=3,candidate_policy='All candidates reported; no per-bin holdout selection.',
        base=args.base,baseline=evaluate(base))
    save(args.output_dir/'protocol.json',protocol)
    results=[]
    def record(name,p,**extra):
        r=dict(name=name,**evaluate(p),**extra)
        results.append(r);print(json.dumps(r),flush=True)
        np.save(args.output_dir/(name+'.pred.npy'),p)
        return r
    phase_s=(x[:,37]//10).astype(np.int32);phase_t=(x[:,38]//10).astype(np.int32)
    region=(x[:,39]*3+x[:,40]).astype(np.int32);q=x[:,18].astype(np.int32)
    dybin=np.searchsorted([11,23,36,48,60,96,128,256],x[:,13],side='left')
    slope=np.maximum(0,x[:,60]-124).astype(np.int32)
    margin=np.searchsorted([0,1,3,8,16,32,64],x[:,61],side='left')
    keys={
        'block_phase':mixed_key((region,9),(phase_s,10),(phase_t,10),(q,4)),
        'block_phase_distance':mixed_key((region,9),(phase_s,10),(phase_t,10),(dybin,9),(q//2,2)),
        'slope_shape':mixed_key((slope,12),(x[:,16],12),(dybin,9),(margin,8),(q,4)),
        'endpoint_median_shape':mixed_key((np.minimum(x[:,1],16),17),(region,9),(dybin,9),(q,4)),
        'slope_region_distance':mixed_key((slope,12),(x[:,16],12),(dybin,9),(region,9),(q//2,2)),
    }
    for name,key in keys.items():
        offsets,counts=fit_table(y,base,key,train,128,-48,64)
        p=np.maximum(0,base+offsets[key]);np.save(args.output_dir/(name+'.offsets.npy'),offsets)
        record(name,p,entries=len(offsets),nonzero_entries=int((offsets!=0).sum()))
    if args.skip_forest:
        save(args.output_dir/'results.json',dict(protocol=protocol,candidates=results))
        return
    if args.base!='final':raise ValueError('Forest refit requires final base')
    # Refit existing four-tree leaves at the exact same inference cost.
    text,fids,splits,trees,leaves=read_forest(ROOT/'src/components/forest/fitted_model.hpp')
    indices=[]
    for begin,leaf_begin,depth in trees:
        index=np.zeros(len(x),dtype=np.int32)
        for d in range(depth):
            feature,border=splits[begin+d]
            index|=(x[:,fids[feature]]>border).astype(np.int32)<<d
        indices.append(index+leaf_begin)
    total=sum(leaves[i] for i in indices)
    rounded=np.sign(total)*((np.abs(total)+2048)//4096)
    reference=np.maximum(0,x[:,0].astype(np.int32)+rounded)
    if not np.array_equal(reference,base):raise AssertionError('Forest reproduction failed')
    p=base.copy();rawp=x[:,0].astype(np.int32)+rounded
    for sweep in range(3):
        for j,index in enumerate(indices):
            offsets,counts=fit_table(y,rawp,index,train,128,-32,32)
            leaves[:len(offsets)]+=offsets.astype(np.int64)*4096
            rawp+=offsets[index];p=np.maximum(0,rawp)
        name=f'forest_refit_sweep{sweep+1}'
        record(name,p,inference_shape='same four depth8 trees; same13 features; only leaves change')
        header=re.sub(r'(\bLEAVES\[\]\s*=\s*\{).*?(\};)',
                      lambda m:m.group(1)+','.join(map(str,leaves))+m.group(2),text,flags=re.S)
        (args.output_dir/(name+'.hpp')).write_text(header)
    save(args.output_dir/'results.json',dict(protocol=protocol,candidates=results))


if __name__=='__main__':main()
