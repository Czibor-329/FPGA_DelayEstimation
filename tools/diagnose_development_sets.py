"""Label-independent, matched diagnostic samples covering all development groups.

Mechanism: 250 pairs per sister, every selected target rank once and every
selected source rank two or three times. The same directed shape shares the
same port-pair ranks across all five kinds and all eight sisters.
Coordinate: 40 pairs per coordinate group, using distinct random source and
target ranks. All 25,000 coordinate pairs are represented.

Selectors depend only on metadata, fixed seeds and query identities. Golden
values are copied only after row selection and never affect selection.
"""
import argparse
import csv
import hashlib
import itertools
import json
import re
import time
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
MASK=(1<<64)-1
SEED=0x2026110405D1A6


def mix(value):
    value=(value+0x9e3779b97f4a7c15)&MASK
    value=((value^(value>>30))*0xbf58476d1ce4e5b9)&MASK
    value=((value^(value>>27))*0x94d049bb133111eb)&MASK
    return value^(value>>31)


def permutation(size,identity,salt):
    key=mix(SEED^identity^salt)
    return sorted(range(size),key=lambda i:(mix(key^i),i))


def digest(path):
    with Path(path).open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


def rows(path):
    with Path(path).open(newline='',encoding='utf-8') as f:return list(csv.DictReader(f))


def save(path,value):
    with Path(path).open('x',encoding='utf-8') as f:json.dump(value,f,ensure_ascii=False,indent=2);f.write('\n')


def ports(value):return [int(v) for v in value.split(';')]


def mechanism_offsets(dx,dy):
    identity=((dx&0xffffffff)<<32)|(dy&0xffffffff)
    # Every target is represented once; source ranks have balanced 2/3 counts.
    source_bag=list(range(100))*2+permutation(100,identity,0x51)[:50]
    ordering=permutation(250,identity,0x52)
    return sorted(source_bag[ordering[t]]*250+t for t in range(250))


def coordinate_offsets(sx,sy,tx,ty):
    identity=(sy*120+sx)*66000+ty*120+tx
    a=permutation(200,identity,0x61)[:40]
    b=permutation(200,identity,0x62)[:40]
    return sorted(s*200+t for s,t in zip(a,b))


def metadata(dataset):
    directory=ROOT/'data'/('mechanism_100m' if dataset=='mechanism' else 'coordinate_1b')
    summary=json.loads((directory/'summary.json').read_text())
    sampling=json.loads((directory/'sampling.json').read_text())
    if summary['plan_sha256']!=sampling['plan_sha256']:raise ValueError('Plan signature mismatch')
    names={(p['role'],int(p['canonical_id'])):p['port_name'] for p in rows(directory/'ports.csv')}
    original_groups=rows(directory/'groups.csv')
    groups=[]
    if dataset=='mechanism':
        family={int(f['family_id']):f for f in rows(directory/'families.csv')}
        expected_roles={}
        for f in family.values():
            shape=(int(f['dx']),int(f['dy']))
            role=(f['source_port_ids'],f['target_port_ids'],f['split'])
            if shape in expected_roles and expected_roles[shape]!=role:raise ValueError('Matched shape role/split mismatch')
            expected_roles[shape]=role
        for g in original_groups:
            fid=int(g['family_id']);f=family[fid]
            item=dict(dataset=dataset,group_id=int(g['group_id']),source_id=-1,family_id=fid,
                      sister_id=int(g['sister_id']),kind=f['kind'],split=f['split'],
                      dx=int(f['dx']),dy=int(f['dy']),scan_axis=f['scan_axis'],
                      scan_offset=int(g['scan_offset']),boundary=int(f['boundary']),block_index=int(f['block_index']),
                      source_x=int(g['source_x']),source_y=int(g['source_y']),target_x=int(g['target_x']),target_y=int(g['target_y']),
                      source_stratum=-1,target_stratum=-1,
                      first_data_row=int(g['first_data_row']),rows=int(g['rows']),
                      source_ports=ports(f['source_port_ids']),target_ports=ports(f['target_port_ids']))
            item['offsets']=mechanism_offsets(item['dx'],item['dy'])
            groups.append(item)
        if len(groups)!=4000 or len(family)!=500:raise ValueError('Unexpected mechanism plan')
    else:
        sources={int(s['source_id']):s for s in rows(directory/'sources.csv')}
        for g in original_groups:
            sid=int(g['source_id']);s=sources[sid]
            sx,sy,tx,ty=int(s['x']),int(s['y']),int(g['target_x']),int(g['target_y'])
            item=dict(dataset=dataset,group_id=int(g['group_id']),source_id=sid,family_id=-1,sister_id=-1,
                      kind='coordinate_stratum',split='UNASSIGNED',dx=tx-sx,dy=ty-sy,
                      scan_axis='none',scan_offset=0,boundary=-1,block_index=-1,
                      source_x=sx,source_y=sy,target_x=tx,target_y=ty,
                      source_stratum=int(s['stratum']),target_stratum=int(g['stratum']),
                      first_data_row=int(g['first_data_row']),rows=int(g['rows']),
                      source_ports=ports(s['source_port_ids']),target_ports=ports(g['target_port_ids']))
            item['offsets']=coordinate_offsets(sx,sy,tx,ty);groups.append(item)
        if len(groups)!=25000 or len(sources)!=1000:raise ValueError('Unexpected coordinate plan')
    for i,g in enumerate(groups):
        if g['group_id']!=i or g['rows']!=len(g['source_ports'])*len(g['target_ports']):raise ValueError('Group contract mismatch')
        if len(set(g['offsets']))!=len(g['offsets']):raise ValueError('Duplicate selected offset')
        if not 0<=min(g['offsets'])<=max(g['offsets'])<g['rows']:raise ValueError('Selected row outside group')
    return directory,summary,sampling,names,groups


GROUP_FIELDS=['dataset','group_id','source_id','family_id','sister_id','kind','split','dx','dy',
              'scan_axis','scan_offset','boundary','block_index','source_x','source_y','target_x','target_y',
              'source_stratum','target_stratum','first_data_row','rows']
ROW_FIELDS=['sample_row','original_global_data_row','shard','original_shard_data_row','group_id',
            'source_id','family_id','sister_id','split','source_port_rank','target_port_rank',
            'source_canonical_id','target_canonical_id']


def prepare(dataset,out):
    out=Path(out);out.mkdir(parents=True,exist_ok=False)
    directory,summary,sampling,names,groups=metadata(dataset)
    meta_names=['summary.json','sampling.json','groups.csv','ports.csv',
                'families.csv' if dataset=='mechanism' else 'sources.csv']
    plan=dict(schema=1,dataset=dataset,source=str(directory),seed_hex=hex(SEED),
              source_plan_sha256=summary['plan_sha256'],architecture_sha256=sampling['architecture_sha256'],
              metadata_sha256={n:digest(directory/n) for n in meta_names},
              original_rows=summary['rows'],groups=len(groups),sample_rows=sum(len(g['offsets']) for g in groups),
              per_group=len(groups[0]['offsets']),
              selector=('shape-shared balanced250: each target rank once, each source rank2/3; all500families and8sisters'
                        if dataset=='mechanism' else '40 distinct source ranks matched to40 distinct target ranks; all25000coordinate pairs'),
              selector_hash='SplitMix64 finalizer with fixed seed; hash-sort permutations; no labels/predictions',
              original_split=('preserved directed-shape TRAIN/CAL/DEV' if dataset=='mechanism' else 'none present; UNASSIGNED'),
              population_scope='Equal per-group sample estimates this existing development dataset; not a uniform-chip estimate.',
              pair_inclusion_probability=(0.01 if dataset=='mechanism' else 0.001),
              inclusion_interpretation='nominal under hash-as-random permutation; fixed seed is deterministic, not an IID sampling claim',
              uncertainty_unit=('directed shape, not individual rows; sisters and five kinds are matched' if dataset=='mechanism' else 'source/coordinate group, not individual rows'),
              paired_comparison=('same port-rank pairs across sisters and all five kinds of each shape' if dataset=='mechanism' else 'group coverage only'),
              no_frozen_uniform_data_read=True)
    save(out/'plan.json',plan)
    with (out/'groups.csv').open('x',newline='') as f:
        writer=csv.DictWriter(f,fieldnames=GROUP_FIELDS);writer.writeheader()
        for g in groups:writer.writerow({k:g[k] for k in GROUP_FIELDS})
    return directory,summary,names,groups,plan


def sample(dataset,out,plan_only=False):
    out=Path(out)
    directory,summary,names,groups,plan=prepare(dataset,out)
    if plan_only:
        print(json.dumps(plan,ensure_ascii=False));return
    started=time.monotonic();count=0;files=[]
    # Pre-register every selected row before opening any labeled data shard.
    selected=[]
    for g in groups:
        width=len(g['target_ports'])
        for offset in g['offsets']:
            s,t=divmod(offset,width)
            selected.append((g['first_data_row']+offset,g,s,t))
    selected.sort(key=lambda v:v[0])
    signature=hashlib.sha256()
    for global_row,g,s,t in selected:signature.update(f'{global_row},{g["group_id"]},{s},{t}\n'.encode())
    save(out/'selection.json',dict(rows=len(selected),sha256=signature.hexdigest(),labels_used=False))
    cursor=0;global_start=0
    with (out/'sample.csv').open('xb') as dest,(out/'rows.csv').open('x',newline='') as mapping:
        dest.write(b'From,To,delay\n');writer=csv.writer(mapping);writer.writerow(ROW_FIELDS)
        for entry in summary['files']:
            file_start=global_start;global_start+=entry['rows'];path=directory/entry['name'];before=count
            with path.open('rb',buffering=8<<20) as source:
                if next(source).strip()!=b'From,To,delay':raise ValueError(f'Unexpected CSV header: {path}')
                consumed=0
                while cursor<len(selected) and selected[cursor][0]<=global_start:
                    global_row,g,s,t=selected[cursor];row=global_row-file_start
                    skip=row-consumed-1
                    if skip<0:raise ValueError('Sampling order')
                    line=next(itertools.islice(source,skip,skip+1),None)
                    if line is None:raise ValueError(f'Truncated CSV: {path} at {row}')
                    consumed=row
                    sp=g['source_ports'][s];tp=g['target_ports'][t]
                    expected=(f'SRB_{g["source_x"]}_{g["source_y"]}/{names[("source",sp)]},'
                              f'SRB_{g["target_x"]}_{g["target_y"]}/{names[("target",tp)]}').encode()
                    if line.rsplit(b',',1)[0]!=expected:
                        raise ValueError(f'Query identity/metadata mismatch in {path.name} row {row}')
                    # The exact label bytes are copied, not parsed or used by the selector.
                    dest.write(line.rstrip(b'\r\n')+b'\n');count+=1
                    writer.writerow([count,global_row,entry['name'],row,g['group_id'],g['source_id'],
                                     g['family_id'],g['sister_id'],g['split'],s,t,sp,tp])
                    cursor+=1
                # Verify the declared row count and EOF without parsing labels.
                remainder=entry['rows']-consumed
                if remainder:
                    if next(itertools.islice(source,remainder-1,remainder),None) is None:raise ValueError('Truncated final rows')
                if next(source,None) is not None:raise ValueError('Extra rows beyond manifest')
            files.append(dict(name=entry['name'],rows=entry['rows'],sampled=count-before,
                              declared_sha256=entry['sha256'],bytes=path.stat().st_size,
                              full_sha_rechecked=False,selected_queries_match_metadata=True))
            if len(files)%10==0:print(json.dumps(dict(dataset=dataset,files=len(files),sample_rows=count,wall_s=time.monotonic()-started)),flush=True)
    if count!=plan['sample_rows'] or cursor!=len(selected):raise ValueError('Incomplete sample')
    result=dict(schema=1,status='complete',rows=count,groups=len(groups),selection_sha256=signature.hexdigest(),
                sample_sha256=digest(out/'sample.csv'),row_mapping_sha256=digest(out/'rows.csv'),
                wall_s=time.monotonic()-started,files=files,
                scope='Representative development diagnostic only; no model fitted, no frozen uniform data used.')
    save(out/'sample.json',result);print(json.dumps({k:v for k,v in result.items() if k!='files'}),flush=True)


def summarize(dataset,sample_dir,details,predictions,out):
    import numpy as np
    from diagnose_accuracy import load_matrix
    out=Path(out);out.mkdir(parents=True,exist_ok=False);sample_dir=Path(sample_dir)
    plan=json.loads((sample_dir/'plan.json').read_text());assert plan['dataset']==dataset
    x=load_matrix(details);n=len(x);y=np.empty(n,dtype=np.int32)
    with (sample_dir/'sample.csv').open(newline='') as gf,Path(predictions).open(newline='') as pf:
        gr=csv.reader(gf);pr=csv.reader(pf);next(gr);next(pr)
        for i,g in enumerate(gr):
            p=next(pr,None)
            if i>=n or p is None or p[:2]!=g[:2] or int(p[-1])!=int(x[i,64]):raise ValueError('Diagnostic/prediction/golden mismatch')
            y[i]=int(g[-1])
        if i+1!=n or next(pr,None) is not None:raise ValueError('Prediction count mismatch')
    mapping=np.empty((n,3),dtype=np.int32)
    with (sample_dir/'rows.csv').open(newline='') as f:
        for i,r in enumerate(csv.DictReader(f)):
            if int(r['sample_row'])!=i+1:raise ValueError('Mapping row order')
            mapping[i]=[int(r['group_id']),int(r['source_canonical_id']),int(r['target_canonical_id'])]
    assert i+1==n
    group_metadata=rows(sample_dir/'groups.csv');gid=mapping[:,0]
    assert len(group_metadata)==plan['groups']
    def field(name,numeric=True):
        a=np.array([int(g[name]) if numeric else g[name] for g in group_metadata])
        return a[gid]
    stages={'core_plus_geo':x[:,2],'plus_median':x[:,0],'final':x[:,64]}
    errors={k:p-y for k,p in stages.items()}
    losses={k:np.where(y>0,np.tanh(4*np.abs(e)/np.maximum(y,1)),e!=0) for k,e in errors.items()}
    def aggregate(labels):
        keys,indices=np.unique(labels,return_inverse=True);count=np.bincount(indices)
        gold=np.bincount(indices,weights=y)
        sums={k:dict(loss=np.bincount(indices,weights=losses[k]),
                     mae=np.bincount(indices,weights=np.abs(e)),bias=np.bincount(indices,weights=e),
                     exact=np.bincount(indices,weights=e==0),under=np.bincount(indices,weights=e<0),
                     over=np.bincount(indices,weights=e>0)) for k,e in errors.items()}
        result=[]
        for j,key in enumerate(keys):
            c=int(count[j]);result.append(dict(key=key.item(),rows=c,mass=c/n,mean_gold=float(gold[j]/c),
                stages={k:dict(accuracy=100*(1-float(v['loss'][j]/c)),
                               loss_contribution=100*float(v['loss'][j]/n),
                               mae=float(v['mae'][j]/c),bias=float(v['bias'][j]/c),
                               exact=int(v['exact'][j]),under=int(v['under'][j]),over=int(v['over'][j])) for k,v in sums.items()}))
        result.sort(key=lambda r:r['stages']['final']['loss_contribution'],reverse=True)
        return result
    dx=field('dx');dy=field('dy');distance=np.maximum(np.abs(dx),np.abs(dy))
    axis=(dx==0)|(dy==0)
    groups={
        'split':field('split',False),'kind':field('kind',False),
        'raw_distance_band':np.where(distance<=32,0,np.where(distance<=128,1,2)),
        'pure_axis':axis,'family_id':field('family_id'),'sister_id':field('sister_id'),
        'source_id':field('source_id'),'source_stratum':field('source_stratum'),
        'target_stratum':field('target_stratum'),
        'shape':np.array([f'{a},{b}' for a,b in zip(dx,dy)]),
        'execution_region':np.where((x[:,12]<=36)&(x[:,13]<=36),0,
            np.where((x[:,12]<=36)&(x[:,13]<=48),1,np.where(x[:,13]<=48,2,3))),
        'source_class':x[:,45].astype(np.int32),'target_class':x[:,46].astype(np.int32),
        'source_valid_mask':x[:,49].astype(np.int32),'target_valid_mask':x[:,50].astype(np.int32),
        'source_change_mask':x[:,51].astype(np.int32),'target_change_mask':x[:,52].astype(np.int32),
        'source_edge_band':np.searchsorted([0,1,2,3,5,9,11],x[:,31]),
        'target_edge_band':np.searchsorted([0,1,2,3,5,9,11],x[:,32]),
        'correction_eligible':x[:,59].astype(np.int32),
        'median_nonzero':x[:,1]>0,'source_family':x[:,6].astype(np.int32),'target_family':x[:,7].astype(np.int32),
        'sp':x[:,3].astype(np.int32),'tp':x[:,4].astype(np.int32),
        'source_y_phase10':(x[:,37]//10).astype(np.int32),'target_y_phase10':(x[:,38]//10).astype(np.int32),
        'x_region_pair':(3*x[:,39]+x[:,40]).astype(np.int32),
    }
    summaries={k:aggregate(v) for k,v in groups.items()}
    per_group=aggregate(gid)
    with (out/'group_scores.csv').open('x',newline='') as f:
        writer=csv.writer(f)
        metric_names=['accuracy','loss_contribution','mae','bias','exact','under','over']
        writer.writerow(GROUP_FIELDS+['sample_rows','mean_gold']+[f'{k}_{m}' for k in stages for m in metric_names])
        for r in sorted(per_group,key=lambda r:r['key']):
            g=group_metadata[int(r['key'])]
            writer.writerow([g[k] for k in GROUP_FIELDS]+[r['rows'],r['mean_gold']]+
                            [r['stages'][k][m] for k in stages for m in metric_names])
    paired=[]
    if dataset=='mechanism':
        width=plan['per_group'];assert n==500*8*width
        for family in range(500):
            a=family*8*width;b=a+8*width
            role=mapping[a:b,1:].reshape(8,width,2)
            if not np.all(role==role[:1]):raise ValueError('Unmatched sister ports')
            p=x[a:b,64].reshape(8,width);g=y[a:b].reshape(8,width)
            core=(x[a:b,2]-x[a:b,19]).reshape(8,width)
            pp=np.ptp(p,axis=0);gg=np.ptp(g,axis=0);cc=np.ptp(core,axis=0)
            meta=group_metadata[family*8]
            paired.append(dict(family_id=family,kind=meta['kind'],split=meta['split'],
                               dx=int(meta['dx']),dy=int(meta['dy']),paired_ports=width,
                               same_final_prediction_ports=int((pp==0).sum()),
                               same_prediction_but_different_gold_ports=int(((pp==0)&(gg>0)).sum()),
                               same_core_prediction_ports=int((cc==0).sum()),
                               golden_range_mean=float(gg.mean()),golden_range_max=int(gg.max()),
                               prediction_range_mean=float(pp.mean())))
    result=dict(schema=1,dataset=dataset,rows=n,plan=plan,
                prediction_crosscheck=True,sample_sha256=digest(sample_dir/'sample.csv'),
                details_sha256=digest(details),prediction_sha256=digest(predictions),
                overall=aggregate(np.zeros(n,dtype=int))[0],groups=summaries,
                worst_coordinate_groups=[dict(**r,metadata=group_metadata[int(r['key'])]) for r in per_group[:100]],
                matched_sister_analysis=paired,
                scope='Development diagnostic; no fitted correction; all500x8 or25000groups represented.')
    save(out/'summary.json',result)
    print(json.dumps(dict(dataset=dataset,rows=n,overall=result['overall'],
                         kind=summaries['kind'],raw_distance_band=summaries['raw_distance_band']),ensure_ascii=False),flush=True)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('command',choices=['plan','sample','summarize'])
    p.add_argument('--dataset',choices=['mechanism','coordinate'],required=True)
    p.add_argument('--output-dir',type=Path,required=True)
    p.add_argument('--sample-dir',type=Path);p.add_argument('--details',type=Path);p.add_argument('--predictions',type=Path)
    a=p.parse_args()
    if a.command=='summarize':
        if not all([a.sample_dir,a.details,a.predictions]):p.error('summarize requires sample-dir, details, predictions')
        summarize(a.dataset,a.sample_dir,a.details,a.predictions,a.output_dir)
    else:sample(a.dataset,a.output_dir,a.command=='plan')


if __name__=='__main__':main()
