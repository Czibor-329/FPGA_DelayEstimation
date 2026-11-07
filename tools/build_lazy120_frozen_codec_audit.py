"""One small label-free codec fixture; never loads model assets or runs inference."""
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
    a=p.parse_args()
    if sys.platform!='linux':p.error('Linux/WSL only')
    out=b.inside(a.out_dir,b.ROOT/'build')
    if out.exists():p.error('Fresh output directory required; one fixture execution')
    out.mkdir(parents=True)
    generator=b.ROOT/'build/experiments/lazy120-frozen-winners-v1/generation.json'
    generated=json.loads(generator.read_text())
    assert generated['status']=='passed'
    raw=b.ROOT/'build/experiments/endpoint-lazy120-exact-v1/winner.u8'
    encoded=b.ROOT/'build/experiments/lazy120-winner-layouts-v1/shape-last.xz'
    assert b.sha(raw)==generated['raw']['sha256'] and b.sha(encoded)==generated['encoded']['sha256']
    compiler,identity=b.compiler_identity('g++')
    source=b.ROOT/'tests/lazy120_frozen_codec_audit.cpp'
    flags=['-O2','-std=c++17','-static','-s']
    sources=dependencies(compiler,flags,source)
    record=dict(status='building',compiler=identity,flags=flags,sources=sources,
                generation_sha256=b.sha(generator),tool_sha256=b.sha(Path(__file__)),
                raw_sha256=b.sha(raw),encoded_sha256=b.sha(encoded),
                scope='Pure codec proof only, no C reconstruction, inference, labels or performance ranking')
    def save():b.save(out/'manifest.json',record)
    save()
    try:
        command=['taskset','-c',str(a.cpu),compiler,*flags,str(source),'-o',str(out/'audit'),'-llzma']
        record['compile']=b.compile_stage(command,out/'build.log')
        record['binary_sha256']=b.sha(out/'audit')
        record['run']=b.train([str(out/'audit'),'-in',str(raw),str(encoded)],out/'run.log',120,a.cpu)
        record['run']['scope']='Pure codec correctness fixture; not PGO training, model inference or a performance comparison'
        if record['run']['failure']:raise RuntimeError(record['run']['failure'])
        record['result']=json.loads((out/'run.log').read_text().splitlines()[-1])
        assert record['result']['status']=='passed'
        assert dependencies(compiler,flags,source)==sources
        assert b.sha(generator)==record['generation_sha256']
        assert b.sha(raw)==record['raw_sha256'] and b.sha(encoded)==record['encoded_sha256']
        record['status']='passed';save()
        print(json.dumps(record['result']))
    except BaseException as e:
        record.update(status='failed',error=str(e));save();raise

if __name__=='__main__':main()
