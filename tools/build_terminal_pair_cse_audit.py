"""Build and run one synthetic proof plus one streaming full-table CSE proof."""
import argparse
import json
import sys
from pathlib import Path
import build_pgo as b
from build_envelope_runtime import dependencies

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out-dir',type=Path,required=True)
    p.add_argument('--cpu',type=int,default=6)
    p.add_argument('--execute',action='store_true')
    a=p.parse_args()
    if sys.platform!='linux':p.error('Linux/WSL only')
    out=b.inside(a.out_dir,b.ROOT/'build')
    if out.exists():p.error('Fresh output directory required')
    tests=[('synthetic',b.ROOT/'tests/terminal_pair_cse16_equivalence.cpp',
            ['-O1','-std=c++17','-mavx2','-fsanitize=address,undefined','-fno-omit-frame-pointer']),
           ('fulltiles',b.ROOT/'tests/terminal_pair_cse16_fulltiles.cpp',b.BASE_FLAGS.copy())]
    if not a.execute:
        print(json.dumps({'action':'plan_only','out_dir':str(out),'cpu':a.cpu,
                          'tests':[dict(name=n,source=str(s),flags=f) for n,s,f in tests],
                          'scope':'No CSV inference; no expanded table files; one run per test executable'}))
        return
    compiler,identity=b.compiler_identity('g++')
    registration=b.ROOT/'build/experiments/terminal-pair-cse-static-v1/manifest.json'
    plan=b.ROOT/'src/tables/terminal_pair_cse_plan.hpp'
    assert b.sha(registration)=='d850c4686b62e39dcdc150de07e9241ca2679a64197922c97f746bca14639630'
    assert b.sha(plan)=='1beb482e373e867e7d4bfc0af72b9335162b51c502e00133d5138dce19745c1d'
    required=json.loads((b.ROOT/'build/experiments/lazy120-frozen-winners-v1/generation.json').read_text())['required_assets_sha256']
    assets={p.name:b.sha(p) for p in sorted((b.ROOT/'runtime/assets').iterdir()) if p.is_file()}
    assert assets==required and len(assets)==22
    sources={name:dependencies(compiler,flags,source) for name,source,flags in tests}
    out.mkdir(parents=True)
    record=dict(status='building',compiler=identity,cpu=a.cpu,sources=sources,assets=assets,
                plan_sha256=b.sha(plan),registration_sha256=b.sha(registration),
                tool_sha256=b.sha(Path(__file__)),tests={},
                scope='One synthetic sanitizer proof; one full V/H tile byte proof. Stage intervals diagnose arithmetic overhead, not production ranking.')
    def save():b.save(out/'manifest.json',record)
    save()
    try:
        for name,source,flags in tests:
            compile_command=['taskset','-c',str(a.cpu),compiler,*flags,str(source),'-o',str(out/name),'-llzma']
            result=dict(flags=flags,compile=b.compile_stage(compile_command,out/(name+'-build.log')))
            result['binary_sha256']=b.sha(out/name)
            # The monitor expects -in for its human-readable label. The small
            # synthetic test accepts and ignores CLI arguments intentionally.
            command=[str(out/name),'-in',str(b.ROOT/'runtime/assets') if name=='fulltiles' else 'synthetic-fixed-cases']
            result['run']=b.train(command,out/(name+'-run.log'),300,a.cpu)
            result['run']['scope']='Correctness audit only; neither PGO training nor estimator evaluation'
            record['tests'][name]=result;save()
            if result['run']['failure']:raise RuntimeError(result['run']['failure'])
            result['result']=json.loads((out/(name+'-run.log')).read_text().splitlines()[-1])
            assert result['result']['status']=='passed'
            assert dependencies(compiler,flags,source)==sources[name]
            save()
        for name,digest in assets.items():assert b.sha(b.ROOT/'runtime/assets'/name)==digest,name
        assert b.sha(plan)==record['plan_sha256'] and b.sha(registration)==record['registration_sha256']
        record['status']='passed';save()
        print(json.dumps({name:item['result'] for name,item in record['tests'].items()}))
    except BaseException as e:
        record.update(status='failed',error=str(e));save();raise

if __name__=='__main__':main()
