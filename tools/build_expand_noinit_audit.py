"""One small ASan/UBSan proof of the production V/H noinit allocator aliases."""
import argparse,json,sys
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
    source=b.ROOT/'tests/expand_noinit_allocator_equivalence.cpp'
    flags=['-O1','-std=c++17','-mavx2','-DRING_EXPAND_NOINIT',
           '-fsanitize=address,undefined','-fno-omit-frame-pointer']
    if not a.execute:
        print(json.dumps(dict(action='plan_only',source=str(source),flags=flags,cpu=a.cpu,
                              scope='One synthetic proof; no assets or inference')));return
    compiler,identity=b.compiler_identity('g++')
    snapshots=dependencies(compiler,flags,source)
    out.mkdir(parents=True)
    record=dict(status='building',compiler=identity,flags=flags,sources=snapshots,
                tool_sha256=b.sha(Path(__file__)),
                scope='One allocator/store correctness fixture; no PGO training, model inference or performance claim')
    def save():b.save(out/'manifest.json',record)
    save()
    try:
        command=['taskset','-c',str(a.cpu),compiler,*flags,str(source),'-o',str(out/'audit'),'-llzma']
        record['compile']=b.compile_stage(command,out/'build.log');save()
        record['binary_sha256']=b.sha(out/'audit')
        record['run']=b.train([str(out/'audit'),'-in','synthetic-fixed-cases'],out/'run.log',120,a.cpu)
        record['run']['scope']=record['scope'];save()
        if record['run']['failure']:raise RuntimeError(record['run']['failure'])
        record['result']=json.loads((out/'run.log').read_text().splitlines()[-1])
        assert record['result']['status']=='passed'
        assert dependencies(compiler,flags,source)==snapshots
        assert b.sha(Path(__file__))==record['tool_sha256']
        record['status']='passed';save();print(json.dumps(record['result']))
    except BaseException as e:
        record.update(status='failed',error=str(e));save();raise

if __name__=='__main__':main()
