"""Build W with only the two fully overwritten V/H outputs default-initialized."""
import argparse,hashlib,json,shutil,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-commit',required=True);p.add_argument('--cpu',type=int,required=True)
    p.add_argument('--execute',action='store_true');a=p.parse_args()
    assert sys.platform=='linux' and len(a.source_commit)==40
    assert a.source_commit==subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    proofs={}
    for name in ('expand-noinit-audit-v1','expand-noinit-fullbytes-v1'):
        path=ROOT/'build/experiments'/name/'manifest.json';m=json.loads(path.read_text())
        assert m['status']=='passed' and m['result']['status']=='passed'
        for dependency,digest in m['sources'].items():assert sha(ROOT/dependency)==digest,dependency
        proofs[name]=dict(path=str(path),sha256=sha(path))
    full=json.loads((ROOT/'build/experiments/expand-noinit-fullbytes-v1/manifest.json').read_text())
    assert full['result']['V']['descriptor_bytes']==799358976
    assert full['result']['H']['descriptor_bytes']==348641280
    run=ROOT/'build/pgo/w-noinit-01';policy=ROOT/'build/release-plan/w-noinit/build-policy.md'
    flags=['-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS','-DRING_NO_SHIFT_PREFETCH',
           '-DRING_FOREST_LUT_TABLE_HEADER="../../components/forest/forest_lut_support_adapter.hpp"',
           '-DRING_ENDPOINT_LAZY120','-DRING_ENDPOINT_LAZY120_FROZEN_WINNERS','-DRING_EXPAND_NOINIT']
    command=[sys.executable,str(ROOT/'tools/build_pgo.py'),'--run-dir',str(run),
        '--data-role','development','--train-input','build/samples/uniform01_1m.request.csv',
        '--train-input','data/public/public.csv','--cpu',str(a.cpu),*['--extra-flag='+f for f in flags]]
    record=dict(candidate='w-noinit',source_commit=a.source_commit,command=command,proofs=proofs,
        wrapper_sha256=sha(Path(__file__)),policy_snapshot=str(policy),
        scope='PGO only. W model, CSV reader/writer, query and assets unchanged. No mmap, CSE, descriptor audit, profile or P/R.')
    print(json.dumps(record),flush=True)
    if not a.execute:return
    assert not run.exists() and not policy.exists()
    policy.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(ROOT/'docs/optimization-plan.md',policy)
    (policy.parent/'build-registration.json').write_text(json.dumps(record,indent=2)+'\n')
    subprocess.run(command,cwd=ROOT,check=True)
if __name__=='__main__':main()
