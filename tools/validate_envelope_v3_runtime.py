"""Run four preregistered v3 development cases and compare all output bytes."""
import argparse,json,subprocess,sys
from pathlib import Path
import build_pgo as b
ROOT=b.ROOT
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--binary',type=Path,required=True);p.add_argument('--out-dir',type=Path,required=True);p.add_argument('--cpu',type=int,default=6)
    p.add_argument('--candidate',choices=['v3-32','q64'],default='v3-32');a=p.parse_args()
    if a.candidate=='q64':
        EXPECTED=ROOT/'build/experiments/endpoint-envelope-v3-64-q2clip127/expected-production-v1/manifest.json'
        EXPECTED_SHA='04fda6648ba133d8c518f8c6d0cefe649cfcd180740f46092b5ba22352c79bf0'
    else:
        EXPECTED=ROOT/'build/experiments/endpoint-envelope-v3-32/expected-production-v1/manifest.json'
        EXPECTED_SHA='051774db6a77a32f5b77c38266dd10a2a3791ee8548a2443905f2c1e50440874'
    out=b.inside(a.out_dir,ROOT/'build');binary=b.inside(a.binary)
    if out.exists():p.error('New output directory required')
    assert b.sha(EXPECTED)==EXPECTED_SHA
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
                  tool_sha256=b.sha(Path(__file__)),scope='Development equivalence, not independent accuracy acceptance or platform timing')
    b.save(out/'manifest.json',manifest)
    cmd=[sys.executable,str(ROOT/'tools/evaluate.py'),'--manifest',str(out/'inputs.json'),'--binary',str(binary),'--out-dir',str(out/'runs'),'--cpu',str(a.cpu),'--timeout','180']
    subprocess.run(cmd,cwd=ROOT,check=True)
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
if __name__=='__main__':main()
