"""Native-CLI L120 exact output comparison against four independent expected CSVs."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import build_pgo as b

ROOT=b.ROOT
EXPECTED=ROOT/'build/experiments/endpoint-lazy120-exact-v1/expected-production-v1/manifest.json'
EXPECTED_SHA='5c54ed56cc42a81233f189a6d1ec7cb460f634f32a91bacd48db90ee23504345'
EVALUATOR_SHA='b4ad2c656b492546a49dcf8110c9411a20f29d4f5263c87f30998c376566561f'

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--binary',type=Path,required=True)
    p.add_argument('--out-dir',type=Path,required=True)
    p.add_argument('--cpu',type=int,default=6)
    a=p.parse_args();out=b.inside(a.out_dir,ROOT/'build');binary=b.inside(a.binary)
    if out.exists():p.error('New output directory required')
    assert b.sha(EXPECTED)==EXPECTED_SHA
    assert b.sha(ROOT/'tools/evaluate.py')==EVALUATOR_SHA
    reference=json.loads(EXPECTED.read_text());assert reference['status']=='passed'
    names=['mechanism-balanced1m','coordinate-balanced1m','uniform01-1m','family62-full200k']
    inputs=[]
    for name in names:
        spec=reference['datasets'][name];gold=spec['golden']
        assert b.sha(Path(gold['path']))==gold['sha256']
        assert b.sha(Path(spec['expected']['path']))==spec['expected']['sha256']
        item=dict(path=gold['path'],rows=spec['rows'],sha256=gold['sha256'])
        if name=='uniform01-1m':
            request=ROOT/'build/samples/uniform01_1m.request.csv';digest=b.sha(request)
            b.registered_sample_provenance(request,digest)
            item.update(path=str(request),sha256=digest,golden=gold['path'],golden_sha256=gold['sha256'])
        inputs.append(item)
    out.mkdir(parents=True);b.save(out/'inputs.json',inputs)
    manifest=dict(status='running',binary_sha256=b.sha(binary),expected_manifest_sha256=EXPECTED_SHA,
                  tool_sha256=b.sha(Path(__file__)),evaluator_sha256=EVALUATOR_SHA,native_invocation=True,
                  scope='Previously exposed development equivalence, not independent accuracy acceptance or platform timing')
    b.save(out/'manifest.json',manifest)
    try:
        subprocess.run([sys.executable,str(ROOT/'tools/evaluate.py'),'--manifest',str(out/'inputs.json'),'--binary',str(binary),
                        '--assets',str(binary.parent/'assets'),'--native-invocation','--out-dir',str(out/'runs'),'--cpu',str(a.cpu),'--timeout','180'],cwd=ROOT,check=True)
        summary=json.loads((out/'runs/summary.json').read_text());assert summary['status']=='passed_local_checks'
        results={}
        for i,name in enumerate(names):
            output=out/'runs'/f'{i+1:04d}-r01.csv';expected=Path(reference['datasets'][name]['expected']['path'])
            digest=b.sha(output);assert digest==reference['datasets'][name]['expected']['sha256'],name
            with output.open('rb') as actual,expected.open('rb') as oracle:
                while data:=actual.read(1<<20):assert data==oracle.read(len(data)),name
                assert not oracle.read(1)
            results[name]=dict(output_sha256=digest,all_bytes_equal_expected=True,rows=reference['datasets'][name]['rows'])
        assert b.sha(EXPECTED)==EXPECTED_SHA and b.sha(binary)==manifest['binary_sha256']
        manifest.update(status='passed',datasets=results,aggregate=summary['aggregate'],summary_sha256=b.sha(out/'runs/summary.json'))
        b.save(out/'manifest.json',manifest);print(json.dumps(manifest))
    except BaseException as e:
        manifest.update(status='failed',error=str(e));b.save(out/'manifest.json',manifest);raise

if __name__=='__main__':main()
