"""Losslessly compile the frozen four-tree forest into a small integer LUT.

Uses architecture identities kx=abs(dx)//10, ky=abs(dy)//12 and min_x<=max_x
to combine related feature partitions. No labels or fitted data are used.
"""
import argparse
import hashlib
import json
from pathlib import Path
import numpy as np
from diagnose_accuracy import ROOT, load_matrix, save, sha
from diagnose_accuracy_calibration import read_forest


DIMENSIONS=[7,6,6,6,2,2,2,2,3]


def keys(x):
    dx=x[:,10];ax=x[:,12];ay=x[:,13]
    minimum=x[:,33];maximum=x[:,34];slope=x[:,60]
    integer=lambda a:np.asarray(a,dtype=np.int64)
    xbin=integer(ax>37)+integer(ax>=50)+integer(ax>=70)+2*integer(ax>=80)+integer(dx<= -70)
    ybin=sum(integer(ay>b) for b in [47,81,83,85,107])
    position=integer(maximum>75)+integer(maximum>84)+2*integer(minimum>82)+integer(minimum>88)
    slopebin=sum(integer(slope>b) for b in [127,128,132,133,134])
    values=[xbin,ybin,position,slopebin,integer(x[:,1]>0),integer(x[:,59]>0),
            integer(x[:,0]>2141),integer(x[:,62]>0),integer(x[:,61]>22)+integer(x[:,61]>42)]
    result=np.zeros(len(x),dtype=np.int64)
    for a,radix in zip(values,DIMENSIONS):
        if a.min()<0 or a.max()>=radix:raise ValueError('LUT key range')
        result=result*radix+a
    return result


def forest(x, fids,splits,trees,leaves):
    total=np.zeros(len(x),dtype=np.int64)
    for begin,leaf_begin,depth in trees:
        index=np.zeros(len(x),dtype=np.int32)
        for d in range(depth):
            fid,border=splits[begin+d]
            index|=(x[:,fids[fid]]>border).astype(np.int32)<<d
        total+=leaves[index+leaf_begin]
    return np.sign(total)*((np.abs(total)+2048)//4096)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output',required=True,type=Path)
    p.add_argument('--details',type=Path)
    args=p.parse_args()
    source=ROOT/'src/components/forest/fitted_model.hpp'
    text,fids,splits,trees,leaves=read_forest(source)
    total=int(np.prod(DIMENSIONS))
    grid=np.array(np.unravel_index(np.arange(total),DIMENSIONS)).T
    x=np.zeros((total,64),dtype=np.int32)
    x[:,10]=np.array([0,38,50,70,-70,80,-80])[grid[:,0]]
    x[:,12]=np.abs(x[:,10]);x[:,16]=x[:,12]//10
    x[:,13]=np.array([0,48,82,84,86,108])[grid[:,1]];x[:,17]=x[:,13]//12
    pos=np.array([[0,0],[0,76],[0,85],[83,83],[83,85],[89,89]])[grid[:,2]]
    x[:,33]=pos[:,0];x[:,34]=pos[:,1]
    x[:,60]=np.array([-1,128,129,133,134,135])[grid[:,3]]
    x[:,1]=grid[:,4];x[:,59]=grid[:,5];x[:,0]=grid[:,6]*2142
    x[:,62]=grid[:,7];x[:,61]=np.array([0,23,43])[grid[:,8]]
    table=forest(x,fids,splits,trees,leaves)
    assert np.array_equal(keys(x),np.arange(total))
    assert table.min()>=-128 and table.max()<=127
    # All possible architecture-valid single-dimension inputs induce exactly
    # the same original forest predicates as their assigned representatives.
    def validate_dimension(raw,columns,representatives,index):
        for fid,border in splits:
            fid=int(fids[fid])
            if fid in columns:
                if not np.array_equal(raw[:,fid]>border,representatives[index,fid]>border):
                    raise AssertionError((fid,int(border)))
    dx=np.arange(-32768,32768);raw=np.zeros((len(dx),64),dtype=np.int32)
    raw[:,10]=dx;raw[:,12]=np.abs(dx);raw[:,16]=np.abs(dx)//10
    xb=(raw[:,12]>37).astype(int)+(raw[:,12]>=50)+(raw[:,12]>=70)+2*(raw[:,12]>=80)+(dx<= -70)
    representatives=x[np.arange(7)*int(np.prod(DIMENSIONS[1:]))]
    validate_dimension(raw,[10,12,16],representatives,xb)
    dy=np.arange(550);raw=np.zeros((len(dy),64),dtype=np.int32);raw[:,13]=dy;raw[:,17]=dy//12
    yb=sum((dy>b).astype(int) for b in [47,81,83,85,107])
    representatives=x[np.arange(6)*int(np.prod(DIMENSIONS[2:]))]
    validate_dimension(raw,[13,17],representatives,yb)
    pairs=np.array([(a,b) for a in range(120) for b in range(a,120)])
    raw=np.zeros((len(pairs),64),dtype=np.int32);raw[:,33:35]=pairs
    pb=(pairs[:,1]>75).astype(int)+(pairs[:,1]>84)+2*(pairs[:,0]>82)+(pairs[:,0]>88)
    representatives=x[np.arange(6)*int(np.prod(DIMENSIONS[3:]))]
    validate_dimension(raw,[33,34],representatives,pb)
    checks=dict(all_representative_keys=True,all_signed_int16_dx=len(dx),
                all_abs_dy=550,all_ordered_x_pairs=len(pairs))
    covered={10,12,16,13,17,33,34}
    independent={3:60,4:1,5:59,6:0,7:62,8:61}
    independent_checks={}
    for dimension,feature in independent.items():
        borders=sorted({int(border) for fid,border in splits if int(fids[fid])==feature})
        if not borders:raise AssertionError(('Expected independent split missing',feature))
        # Comparison predicates are piecewise constant between borders; include
        # each border and both neighbors, plus both outer intervals. Testing
        # current Model borders also catches a future unsupported split.
        values=sorted({-32768,32767,*[v for b in borders for v in [b-1,b,b+1]]})
        raw=np.zeros((len(values),64),dtype=np.int32);raw[:,feature]=values
        stride=int(np.prod(DIMENSIONS[dimension+1:]))
        representatives=x[np.arange(DIMENSIONS[dimension])*stride]
        index=(keys(raw)//stride)%DIMENSIONS[dimension]
        validate_dimension(raw,[feature],representatives,index)
        independent_checks[feature]=dict(borders=borders,test_values=values)
        covered.add(feature)
    split_features={int(fids[fid]) for fid,border in splits}
    if split_features!=covered:
        raise AssertionError(('Unverified model split dimensions',sorted(split_features-covered),sorted(covered-split_features)))
    checks['independent_border_predicates']=independent_checks
    checks['all_model_split_feature_ids_covered']=sorted(covered)
    if args.details:
        data=load_matrix(args.details)
        direct=forest(data,fids,splits,trees,leaves)
        lookup=table[keys(data)]
        assert np.array_equal(direct,lookup)
        prediction=np.maximum(0,data[:,0].astype(np.int64)+lookup)
        active=(data[:,67]!=0)&(data[:,68]==0)
        assert np.array_equal(prediction[active],data[active,64])
        checks['diagnostic_rows_equal']=len(data)
    fingerprint=14695981039346656037
    fingerprint_values=[0,len(trees),len(fids),0]+fids.tolist()+trees.ravel().tolist()+splits.ravel().tolist()+leaves.tolist()
    for value in fingerprint_values:
        for byte in (int(value)&0xffffffff).to_bytes(4,'little'):
            fingerprint=((fingerprint^byte)*1099511628211)&0xffffffffffffffff
    lines=['#pragma once','#include <cstdint>',
           '// Generated by tools/diagnose_accuracy_forest_lut.py, without labels.',
           '// Source SHA256: '+sha(source),
           '// Key mixed radices: x7,y6,position6,slope6,median2,eligible2,q1_2,lift2,margin3.',
           '// x = (ax>37)+(ax>=50)+(ax>=70)+2*(ax>=80)+(dx<=-70).',
           '// y = sum(ay > {47,81,83,85,107}).',
           '// position = (maxx>75)+(maxx>84)+2*(minx>82)+(minx>88).',
           '// slope = sum(slope > {127,128,132,133,134}).',
           '// final bits: median>0, correction_eligible>0, q1>2141, H_lift>0.',
           '// margin = (V_margin>22)+(V_margin>42).',
           'namespace compact_forest4_lut {',
           f'inline constexpr uint64_t MODEL_FINGERPRINT=0x{fingerprint:016x}ULL;',
           'template<class Model> constexpr uint64_t model_fingerprint() {',
           'uint64_t h=14695981039346656037ULL;',
           'auto add=[&](int value){uint32_t u=uint32_t(value);for(int b=0;b<4;++b){h^=uint8_t(u>>(8*b));h*=1099511628211ULL;}};',
           'add(Model::KIND);add(Model::TREE_COUNT);add(Model::FEATURE_COUNT);add(Model::BIAS_Q);',
           'for(int value:Model::FEATURE_IDS)add(value);',
           'for(auto t:Model::TREES){add(t.split_begin);add(t.leaf_begin);add(t.depth);}',
           'for(auto s:Model::SPLITS){add(s.feature);add(s.border);}',
           'for(int value:Model::LEAVES)add(value);return h;',
           '}',
           f'inline constexpr int TABLE_SIZE={total};',
           f'inline constexpr int VALUE_MIN={int(table.min())},VALUE_MAX={int(table.max())};',
           '// Three guard bytes make the final AVX2 32-bit byte-offset gather readable.',
           'alignas(64) inline constexpr int8_t TABLE[TABLE_SIZE+3] = {']
    values=table.tolist()+[0,0,0]
    for i in range(0,len(values),32):lines.append(','.join(map(str,values[i:i+32]))+',')
    lines+=['};','}']
    args.output.parent.mkdir(parents=True,exist_ok=True)
    with args.output.open('x') as f:f.write('\n'.join(lines)+'\n')
    report=dict(source=str(source),source_sha256=sha(source),output=str(args.output),
                output_sha256=sha(args.output),dimensions=DIMENSIONS,entries=total,
                bytes_with_guard=total+3,min=int(table.min()),max=int(table.max()),
                histogram={int(v):int(c) for v,c in zip(*np.unique(table,return_counts=True))},
                verification=checks,scope='Exact original frozen forest; no fitted labels used.')
    save(str(args.output)+'.json',report)
    print(json.dumps(report,indent=2))


if __name__=='__main__':main()
