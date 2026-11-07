"""One bounded lead32 fixture build/run; no estimator data or performance run."""
import hashlib,json,os,subprocess,sys
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'build/experiments/prefetch-lead32-v1'
COMMIT='fd35c105bfd479538ff7d0740fdf2477f26b7a02'
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def main():
    if sys.platform!='linux':raise RuntimeError('Run in WSL')
    OUT.mkdir(parents=True,exist_ok=False)
    original=subprocess.check_output(['git','show',COMMIT+':src/ring/runtime/site-pipeline.hpp'],cwd=ROOT)
    oracle=OUT/'original-site-pipeline.hpp'
    oracle.write_bytes(original.replace(b'namespace fused_pipeline {',b'namespace fused_pipeline_original {'))
    paths=['src/ring/estimate.cpp','src/ring/runtime/site-pipeline.hpp','src/ring/runtime/prefetch_lead32.hpp',
           'tests/prefetch_lead32_equivalence.cpp']
    identity={p:sha(ROOT/p) for p in paths}
    report=dict(status='running',source_commit=COMMIT,dependencies=identity,oracle_sha256=sha(oracle),runs=[])
    record=OUT/'manifest.json'
    def save():record.write_text(json.dumps(report,indent=2)+'\n')
    save()
    for name,extra in [('optimized',['-O2']),('sanitized',['-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer'])]:
        binary=OUT/name
        command=['g++','-std=c++17','-mavx2',*extra,'-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS',
                 '-DRING_NO_SHIFT_PREFETCH','-DRING_PREFETCH_LEAD32','-DCSV_IO_TWO_COLUMN_FAST',
                 '-DPREFETCH_ORACLE_HEADER="'+str(oracle)+'"','-I'+str(ROOT/'src/ring/runtime'),
                 str(ROOT/'tests/prefetch_lead32_equivalence.cpp'),'-o',str(binary),'-llzma']
        with (OUT/(name+'-build.log')).open('xb') as log:subprocess.run(command,cwd=ROOT,stdout=log,stderr=log,check=True)
        env=os.environ.copy();env['ASAN_OPTIONS']='detect_leaks=0'
        result=subprocess.run(['taskset','-c','6',str(binary)],cwd=ROOT,env=env,capture_output=True,text=True,timeout=60)
        (OUT/(name+'-run.log')).write_text(result.stdout+result.stderr)
        if result.returncode:raise RuntimeError(name+' fixture failed: '+result.stderr)
        report['runs'].append(dict(name=name,command=command,binary_sha256=sha(binary),result=json.loads(result.stdout)))
        save();print(name+' passed',flush=True)
    assert all(sha(ROOT/p)==digest for p,digest in identity.items())
    report['status']='passed';save();print(json.dumps(report))
if __name__=='__main__':main()
