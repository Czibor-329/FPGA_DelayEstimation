"""Compile optional diagnostics and summarize stage/group accuracy without training.

Diagnostic files are little-endian float32 matrices with a 16-byte header.
They contain 64 existing architecture features, the delivered prediction,
individual endpoint medians, validity flags and original port IDs. All values
are exactly represented integers; no golden labels enter the executable.
"""
import argparse
import csv
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FEATURES = [
    'q1','median','core_plus_geo','sp','tp','port_pair','source_family','target_family',
    'source_channel','target_channel','dx','dy','abs_dx','abs_dy','rx10','ry12','kx10','ky12',
    'quadrant','geo','geo_excess','actual_minus_projected_dx','actual_dx','sx','sy','tx','ty',
    'sx_mod10','sy_mod12','tx_mod10','ty_mod12','source_edge','target_edge','min_x','max_x',
    'min_y','max_y','sy_mod100','ty_mod100','source_region','target_region','source_gx','target_gx',
    'source_gy','target_gy','source_class','target_class','source_gated_class','target_gated_class',
    'source_valid_mask','target_valid_mask','source_change_mask','target_change_mask',
    'source_max_fee','target_max_fee','source_min_fee','target_min_fee','sy_mod50','ty_mod50',
    'correction_eligible','V_slope','V_margin','H_lift','branch','final','median_source',
    'median_target','valid','zero','flags','raw_source_port','raw_target_port',
]


def save(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('x', encoding='utf-8') as f:
        json.dump(value, f, ensure_ascii=False, indent=2)
        f.write('\n')


def sha(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def build(output):
    if sys.platform != 'linux':
        raise SystemExit('Build and run the diagnostic executable in WSL/Linux.')
    output = Path(output).resolve()
    if output.exists():
        raise SystemExit(f'Refusing to overwrite {output}')
    output.parent.mkdir(parents=True, exist_ok=True)
    command = ['g++','-O3','-std=c++17','-mavx2','-mtune=alderlake','-static','-s',
               '-DACCURACY_DIAGNOSTICS',str(ROOT/'src/ring/estimate.cpp'),'-o',str(output),'-llzma']
    subprocess.run(command, check=True, cwd=ROOT)
    save(str(output)+'.build.json', dict(command=command,binary_sha256=sha(output),
         source_sha256=sha(ROOT/'src/ring/estimate.cpp'),scope='Diagnostic executable; timing is not a submission benchmark.'))
    print(output)


def sample(source, output, rows):
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with open(source, 'rb') as src, output.open('xb') as dst:
        dst.write(next(src))
        for _ in range(rows):
            try:
                dst.write(next(src))
            except StopIteration:
                raise RuntimeError('Source has fewer rows than requested')
    save(str(output)+'.sample.json',dict(source=str(Path(source).resolve()),rows=rows,
         sha256=sha(output),selection='contiguous prefix; diagnostic partition only'))
    print(output)


def load_matrix(path):
    import numpy as np
    with open(path,'rb') as f:
        magic,cols,itemsize=struct.unpack('<8sII',f.read(16))
    if magic != b'RDDIAG01' or cols != len(FEATURES) or itemsize != 4:
        raise ValueError('Unrecognized diagnostics header')
    payload=Path(path).stat().st_size-16
    if payload%(cols*itemsize):
        raise ValueError('Truncated diagnostics record')
    return np.memmap(path,mode='r',offset=16,dtype='<f4',shape=(payload//(cols*itemsize),cols))


def summarize(golden, details, output, predictions=None):
    import numpy as np
    x=load_matrix(details)
    n=len(x)
    with open(golden,newline='') as f:
        reader=csv.reader(f)
        header=next(reader)
        if header != ['From','To','delay']:
            raise ValueError('Unexpected golden header')
        y=np.fromiter((int(r[-1]) for r in reader),dtype=np.int32)
    if len(y)!=n:
        raise ValueError(f'Row mismatch: golden={len(y)}, details={n}')
    prediction_check=None
    if predictions:
        with open(golden,newline='') as gf,open(predictions,newline='') as pf:
            gr=csv.reader(gf);pr=csv.reader(pf);next(gr)
            if next(pr)!=['From','To','delay']:raise ValueError('Unexpected prediction header')
            checked=0
            for checked,g in enumerate(gr,1):
                try:p=next(pr)
                except StopIteration:raise ValueError('Missing prediction row')
                if p[:2]!=g[:2] or int(p[2])!=int(x[checked-1,64]):
                    raise ValueError(f'Prediction/query order mismatch at row {checked}')
            if next(pr,None) is not None:raise ValueError('Extra prediction row')
        prediction_check=dict(rows=checked,all_queries_and_diagnostic_predictions_match=True,
                              prediction_sha256=sha(predictions))
    stages={'core_only':x[:,2]-x[:,19],'core_plus_geo':x[:,2],
            'plus_median':x[:,0],'final':x[:,64]}
    errors={k:v-y for k,v in stages.items()}
    losses={k:np.where(y>0,np.tanh(4*np.abs(v)/np.maximum(y,1)),v!=0)
            for k,v in errors.items()}
    def metrics(mask):
        count=int(np.count_nonzero(mask))
        return dict(rows=count,mass=count/n,mean_gold=float(y[mask].mean()),stages={
            k:dict(accuracy=100*(1-float(losses[k][mask].mean())),
                   loss_contribution=100*float(losses[k][mask].sum())/n,
                   mae=float(np.abs(e[mask]).mean()),bias=float(e[mask].mean()),
                   exact_rate=float((e[mask]==0).mean()),under_rate=float((e[mask]<0).mean()))
            for k,e in errors.items()})
    ax=x[:,12];ay=x[:,13];sx=x[:,23];tx=x[:,25]
    groups={
        'execution_region':np.where((ax<=36)&(ay<=36),0,
                                   np.where((ax<=36)&(ay<=48),1,np.where(ay<=48,2,3))),
        'chebyshev_bin':np.searchsorted([12,24,36,48,60,96,128,256],np.maximum(ax,ay),side='left'),
        'abs_dx_bin':np.searchsorted([0,9,19,36,48,59,69,89],ax,side='left'),
        'abs_dy_bin':np.searchsorted([0,11,23,36,48,60,96,128,256],ay,side='left'),
        'quadrant':x[:,18], 'branch':x[:,63], 'V_slope':x[:,60],
        'median_nonzero':x[:,1]>0,'correction_eligible':x[:,59],
        'source_class':x[:,45],'target_class':x[:,46],
        'source_family':x[:,6],'target_family':x[:,7],'sp':x[:,3],'tp':x[:,4],
        'source_edge_near':x[:,31]<12,'target_edge_near':x[:,32]<12,
        'x_region_pair':x[:,39]*3+x[:,40],
        'compressed_crossing':x[:,21]!=0,'both_central':(sx>=76)&(sx<90)&(tx>=76)&(tx<90),
        'source_y_phase10':(x[:,37]//10),'target_y_phase10':(x[:,38]//10),
        'source_change_mask':x[:,51], 'target_change_mask':x[:,52],
        'rx10':x[:,14], 'ry12':x[:,15],
        'raw_source_port':x[:,70], 'raw_target_port':x[:,71],
    }
    summaries={}
    for name,g in groups.items():
        # Non-overlapping groups partition all rows. Rank by contribution to
        # final score loss, not by small-group mean error.
        keys,index=np.unique(g,return_inverse=True)
        counts=np.bincount(index)
        golds=np.bincount(index,weights=y)
        aggregate={k:{
            'loss':np.bincount(index,weights=losses[k]),
            'abs_error':np.bincount(index,weights=np.abs(e)),
            'signed_error':np.bincount(index,weights=e),
            'exact':np.bincount(index,weights=e==0),
            'under':np.bincount(index,weights=e<0)} for k,e in errors.items()}
        rows=[]
        for j,key in enumerate(keys):
            count=int(counts[j])
            m=dict(key=int(key),rows=count,mass=count/n,mean_gold=float(golds[j]/count),stages={
                k:dict(accuracy=100*(1-float(a['loss'][j]/count)),
                       loss_contribution=100*float(a['loss'][j])/n,
                       mae=float(a['abs_error'][j]/count),bias=float(a['signed_error'][j]/count),
                       exact_rate=float(a['exact'][j]/count),under_rate=float(a['under'][j]/count))
                for k,a in aggregate.items()})
            rows.append(m)
        rows.sort(key=lambda r:r['stages']['final']['loss_contribution'],reverse=True)
        summaries[name]=rows
    delta=losses['plus_median']-losses['final']
    med_delta=losses['core_plus_geo']-losses['plus_median']
    result=dict(schema=1,rows=n,features=FEATURES,golden=str(Path(golden).resolve()),
                details=str(Path(details).resolve()),golden_sha256=sha(golden),details_sha256=sha(details),
                overall=metrics(np.ones(n,dtype=bool)),
                ablation=dict(median_score_gain=100*float(med_delta.mean()),
                              forest_score_gain=100*float(delta.mean()),
                              median_helped=int((med_delta>0).sum()),median_hurt=int((med_delta<0).sum()),
                              forest_helped=int((delta>0).sum()),forest_hurt=int((delta<0).sum())),
                groups=summaries,prediction_crosscheck=prediction_check,
                scope='Diagnostic partition only; labels were not used in inference.')
    save(output,result)
    print(json.dumps({k:result[k] for k in ['rows','overall','ablation']},ensure_ascii=False,indent=2))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest='command',required=True)
    p=sub.add_parser('build');p.add_argument('--output',required=True,type=Path)
    p=sub.add_parser('sample');p.add_argument('--source',required=True,type=Path);p.add_argument('--output',required=True,type=Path);p.add_argument('--rows',type=int,default=1000000)
    p=sub.add_parser('summarize');p.add_argument('--golden',required=True,type=Path);p.add_argument('--details',required=True,type=Path);p.add_argument('--output',required=True,type=Path);p.add_argument('--predictions',type=Path)
    a=parser.parse_args()
    if a.command=='build':build(a.output)
    elif a.command=='sample':sample(a.source,a.output,a.rows)
    else:summarize(a.golden,a.details,a.output,a.predictions)


if __name__=='__main__':main()
