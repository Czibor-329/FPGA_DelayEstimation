"""Build the registered Q64+CSV+axis56 candidate and audit fixed-array algebra."""
import argparse
import json
from pathlib import Path
import os
import sys
import build_pgo as b
from build_envelope_runtime import dependencies

ROOT=b.ROOT
REFERENCE=ROOT/'build/experiments/endpoint-axis-lazy56-v1'
REFERENCE_SHA='fe99816705d1fa93f6557f6d2fea3e81e580cb1dc9c98a5ef2381e815823569c'
EXPECTED_SHA='192926d6ac57a1a013cd03053b90db6113f5ae5b8d4d3a534f58a6a5883f387c'

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out-dir',type=Path,required=True)
    p.add_argument('--cpu',type=int,default=6)
    a=p.parse_args()
    if sys.platform!='linux':p.error('Linux/WSL only')
    out=b.inside(a.out_dir,ROOT/'build')
    if out.exists():p.error('New output directory required')
    assert b.sha(REFERENCE/'manifest.json')==REFERENCE_SHA
    assert b.sha(REFERENCE/'expected-production-v1/manifest.json')==EXPECTED_SHA
    reference=json.loads((REFERENCE/'manifest.json').read_text())
    inputs={'manifest.json':REFERENCE_SHA,'contract.json':'e38187459515ba79d54596698c38fcbf555901debc17ce02708ca952fee758fc',
            'queries.bin':reference['query_input']['sha256']}
    inputs.update({name:reference['files'][name]['sha256'] for name in ('winner.u8','responses.bin')})
    for name,digest in inputs.items():assert b.sha(REFERENCE/name)==digest,name
    compiler,identity=b.compiler_identity('g++')
    flags=b.BASE_FLAGS+['-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS','-DRING_NO_SHIFT_PREFETCH',
                        '-DRING_ENDPOINT_ENVELOPE','-DRING_ENDPOINT_ENVELOPE_Q64','-DCSV_IO_TWO_COLUMN_FAST','-DRING_ENDPOINT_AXIS_LAZY56']
    testflags=b.BASE_FLAGS+['-DRING_ENDPOINT_ENVELOPE_Q64']
    test=ROOT/'tests/endpoint_axis56_equivalence.cpp'
    sources=b.source_snapshot(compiler,flags)
    tests=dependencies(compiler,testflags,test)
    assets={p.name:b.sha(p) for p in sorted((ROOT/'runtime/assets').iterdir()) if p.is_file()}
    (out/'bin/assets').mkdir(parents=True)
    # Native CLI uses adjacent assets. Hardlinks are immutable input aliases,
    # verified by content before and after; no asset or frozen binary is edited.
    for name in assets:os.link(ROOT/'runtime/assets'/name,out/'bin/assets'/name)
    manifest=dict(status='building',compiler=identity,flags=flags,test_flags=testflags,sources=sources,test_sources=tests,
                  reference_sha256=REFERENCE_SHA,reference_inputs=inputs,expected_manifest_sha256=EXPECTED_SHA,
                  assets=assets,tool_sha256=b.sha(Path(__file__)),pgo=False,csv_tail_fast=True,labels_used_in_construction=False,
                  scope='Q64 original64 preserved plus exact registered axis56; development equivalence, not platform timing')
    def save():b.save(out/'manifest.json',manifest)
    save()
    try:
        manifest['test_compile']=b.compile_stage([compiler,*testflags,str(test),'-o',str(out/'equivalence'),'-llzma'],out/'test-build.log')
        manifest['estimator_compile']=b.compile_stage([compiler,*flags,str(b.SOURCE),'-o',str(out/'bin/estimate'),'-llzma'],out/'build.log')
        save()
        result=b.train([str(out/'equivalence'),'-in',str(REFERENCE),str(ROOT/'runtime/assets')],out/'test-run.log',180,a.cpu)
        result['scope']='Label-free winner/profile/algebra and frozen prototype response equivalence; not PGO training'
        manifest['audit']=result
        if result['failure']:raise RuntimeError(result['failure'])
        manifest['audit_result']=json.loads((out/'test-run.log').read_text().splitlines()[-1])
        b.require_same_sources(compiler,flags,sources)
        if dependencies(compiler,testflags,test)!=tests:raise RuntimeError('Test dependencies changed')
        for name,digest in inputs.items():assert b.sha(REFERENCE/name)==digest,name
        for name,digest in assets.items():assert b.sha(out/'bin/assets'/name)==digest,name
        manifest.update(status='passed',binary_sha256=b.sha(out/'bin/estimate'),test_binary_sha256=b.sha(out/'equivalence'))
        save();print(json.dumps(manifest['audit_result']))
    except BaseException as e:
        manifest.update(status='failed',error=str(e));save();raise

if __name__=='__main__':main()
