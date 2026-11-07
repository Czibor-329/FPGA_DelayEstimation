"""Compile L120 separately; execute equivalence only with an explicit --audit."""
import argparse,json,os,sys
from pathlib import Path
import build_pgo as b
from build_envelope_runtime import dependencies
ROOT=b.ROOT
REFERENCE=ROOT/'build/experiments/endpoint-lazy120-exact-v1'
REFERENCE_SHA='d83f56b603c87b2bbb2f613e3320f320920eb5fcf46a9cb6765320f3e09a9cd3'
EXPECTED_SHA='5c54ed56cc42a81233f189a6d1ec7cb460f634f32a91bacd48db90ee23504345'
IDENTITY_AUDIT_SHA='f506ab220f2f77d6f94b3c786765a07966e24397dc9a28a34b99505b7916f125'

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--out-dir',type=Path,required=True)
    p.add_argument('--cpu',type=int,default=6);p.add_argument('--audit',action='store_true');a=p.parse_args()
    if sys.platform!='linux':p.error('Linux/WSL only')
    out=b.inside(a.out_dir,ROOT/'build')
    assert b.sha(REFERENCE/'manifest.json')==REFERENCE_SHA
    assert b.sha(REFERENCE/'expected-production-v1/manifest.json')==EXPECTED_SHA
    assert b.sha(REFERENCE/'expected-production-v1/absolute-error-identity-audit.json')==IDENTITY_AUDIT_SHA
    reference=json.loads((REFERENCE/'manifest.json').read_text())
    inputs={'manifest.json':REFERENCE_SHA,'contract.json':'1c9ba57c88c29b19bae77409dc648be79080e0f4985352da84eb47024bb1f297',
            'queries.bin':reference['query_input']['sha256']}
    inputs.update({name:reference['files'][name]['sha256'] for name in ('winner.u8','responses.bin')})
    for name,digest in inputs.items():assert b.sha(REFERENCE/name)==digest,name
    compiler,identity=b.compiler_identity('g++')
    flags=b.BASE_FLAGS+['-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS','-DRING_NO_SHIFT_PREFETCH','-DCSV_IO_TWO_COLUMN_FAST','-DRING_ENDPOINT_LAZY120']
    # The test uses Q64's shape constants only; it never constructs Q64 Tables.
    testflags=b.BASE_FLAGS+['-DRING_ENDPOINT_ENVELOPE_Q64'];test=ROOT/'tests/endpoint_lazy120_equivalence.cpp'
    sources=b.source_snapshot(compiler,flags);tests=dependencies(compiler,testflags,test)
    assets={p.name:b.sha(p) for p in sorted((ROOT/'runtime/assets').iterdir()) if p.is_file()}
    if a.audit:
        manifest=json.loads((out/'manifest.json').read_text())
        assert manifest['status']=='compiled_waiting_native_window'
        assert manifest['sources']==sources and manifest['test_sources']==tests and manifest['flags']==flags and manifest['test_flags']==testflags
        assert manifest['reference_inputs']==inputs and manifest['assets']==assets and manifest['compiler']==identity
        assert manifest['tool_sha256']==b.sha(Path(__file__))
        assert b.sha(out/'bin/estimate')==manifest['binary_sha256'] and b.sha(out/'equivalence')==manifest['test_binary_sha256']
    else:
        if out.exists():p.error('New output directory required')
        (out/'bin/assets').mkdir(parents=True)
        for name in assets:os.link(ROOT/'runtime/assets'/name,out/'bin/assets'/name)
        manifest=dict(status='building',compiler=identity,flags=flags,test_flags=testflags,sources=sources,test_sources=tests,
                      reference_sha256=REFERENCE_SHA,reference_inputs=inputs,expected_manifest_sha256=EXPECTED_SHA,
                      identity_audit_sha256=IDENTITY_AUDIT_SHA,assets=assets,tool_sha256=b.sha(Path(__file__)),pgo=False,csv_tail_fast=True,
                      labels_used_in_construction=False,q64_vector_constructed=False,scope='Exact registered L120 replaces Q64+axis; development equivalence, not platform timing')
    def save():b.save(out/'manifest.json',manifest)
    save()
    try:
        if not a.audit:
            manifest['test_compile']=b.compile_stage([compiler,*testflags,str(test),'-o',str(out/'equivalence'),'-llzma'],out/'test-build.log')
            manifest['estimator_compile']=b.compile_stage([compiler,*flags,str(b.SOURCE),'-o',str(out/'bin/estimate'),'-llzma'],out/'build.log')
            manifest.update(status='compiled_waiting_native_window',binary_sha256=b.sha(out/'bin/estimate'),test_binary_sha256=b.sha(out/'equivalence'))
        else:
            result=b.train([str(out/'equivalence'),'-in',str(REFERENCE),str(ROOT/'runtime/assets')],out/'test-run.log',180,a.cpu)
            result['scope']='Label-free winner/profile/algebra and frozen prototype response equivalence; not PGO training';manifest['audit']=result
            if result['failure']:raise RuntimeError(result['failure'])
            manifest.update(status='passed',audit_result=json.loads((out/'test-run.log').read_text().splitlines()[-1]))
        b.require_same_sources(compiler,flags,sources)
        if dependencies(compiler,testflags,test)!=tests:raise RuntimeError('Test dependencies changed')
        for name,digest in inputs.items():assert b.sha(REFERENCE/name)==digest,name
        for name,digest in assets.items():assert b.sha(out/'bin/assets'/name)==digest,name
        save();print(json.dumps({k:manifest[k] for k in ('status','binary_sha256','scope')}))
    except BaseException as e:
        manifest.update(status='failed',error=str(e));save();raise

if __name__=='__main__':main()
