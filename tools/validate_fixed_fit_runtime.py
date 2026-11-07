"""Run a frozen FIT or L120-FIT binary once on each of four expected inputs."""
import argparse,json,subprocess,sys
from pathlib import Path
import build_pgo as b
ROOT=b.ROOT
EVALUATOR_SHA='b4ad2c656b492546a49dcf8110c9411a20f29d4f5263c87f30998c376566561f'
NAMES=['mechanism-balanced1m','coordinate-balanced1m','uniform01-1m','family62-full200k']

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--binary',type=Path,required=True)
    p.add_argument('--package',type=Path,required=True)
    p.add_argument('--out-dir',type=Path,required=True)
    p.add_argument('--expected-manifest',type=Path,required=True)
    p.add_argument('--expected-sha256',required=True)
    p.add_argument('--cpu',type=int,required=True)
    a=p.parse_args();out=b.inside(a.out_dir,ROOT/'build');binary=b.inside(a.binary)
    package=b.inside(a.package,ROOT/'dist')
    expected=b.inside(a.expected_manifest,ROOT/'build/experiments')
    if out.exists():p.error('New output directory required; no repeated candidate/input runs')
    assert b.sha(expected)==a.expected_sha256,'Expected manifest identity changed'
    assert b.sha(ROOT/'tools/evaluate.py')==EVALUATOR_SHA,'Evaluator changed'
    reference=json.loads(expected.read_text());assert reference['status']=='passed'
    inputs=[]
    for name in NAMES:
        spec=reference['datasets'][name];gold=spec['golden'];oracle=spec['expected']
        assert b.sha(b.inside(gold['path']))==gold['sha256']
        assert b.sha(b.inside(oracle['path']))==oracle['sha256']
        item=dict(path=gold['path'],rows=spec['rows'],sha256=gold['sha256'])
        if name=='uniform01-1m':
            request=ROOT/'build/samples/uniform01_1m.request.csv';digest=b.sha(request)
            b.registered_sample_provenance(request,digest)
            item.update(path=str(request),sha256=digest,golden=gold['path'],golden_sha256=gold['sha256'])
        inputs.append(item)
    out.mkdir(parents=True);b.save(out/'inputs.json',inputs)
    report=dict(status='running',binary_sha256=b.sha(binary),expected_manifest=str(expected),
                expected_manifest_sha256=a.expected_sha256,tool_sha256=b.sha(Path(__file__)),
                package=dict(path=str(package),bytes=package.stat().st_size,sha256=b.sha(package)),
                evaluator_sha256=EVALUATOR_SHA,native_invocation=True,evaluations_per_input=1,
                scope='Exposed development expected-output validation; not platform timing or independent accuracy acceptance')
    b.save(out/'manifest.json',report)
    try:
        subprocess.run([sys.executable,str(ROOT/'tools/evaluate.py'),'--manifest',str(out/'inputs.json'),
                        '--binary',str(binary),'--assets',str(binary.parent/'assets'),'--package',str(package),'--native-invocation',
                        '--out-dir',str(out/'runs'),'--cpu',str(a.cpu),'--timeout','180','--repeats','1'],cwd=ROOT,check=True)
        summary=json.loads((out/'runs/summary.json').read_text());assert summary['status']=='passed_local_checks'
        assert len(summary['runs'])==4
        assert summary['package']['sha256']==report['package']['sha256']
        results={}
        for i,name in enumerate(NAMES):
            output=out/'runs'/f'{i+1:04d}-r01.csv';oracle=reference['datasets'][name]['expected']
            digest=b.sha(output);assert digest==oracle['sha256'],name
            with output.open('rb') as actual,Path(oracle['path']).open('rb') as wanted:
                while data:=actual.read(1<<20):assert data==wanted.read(len(data)),name
                assert not wanted.read(1)
            results[name]=dict(output_sha256=digest,all_bytes_equal_expected=True,rows=reference['datasets'][name]['rows'])
        assert b.sha(expected)==a.expected_sha256 and b.sha(binary)==report['binary_sha256']
        assert b.sha(package)==report['package']['sha256']
        report.update(status='passed',datasets=results,aggregate=summary['aggregate'],summary_sha256=b.sha(out/'runs/summary.json'))
        b.save(out/'manifest.json',report);print(json.dumps(report))
    except BaseException as e:
        report.update(status='failed',error=str(e));b.save(out/'manifest.json',report);raise
if __name__=='__main__':main()
