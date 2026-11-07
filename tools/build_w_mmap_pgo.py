"""Build the fixed W model with bounded mapped input, from a committed source."""
import argparse,hashlib,json,shutil,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-commit',required=True);p.add_argument('--cpu',type=int,required=True)
    p.add_argument('--execute',action='store_true');a=p.parse_args()
    assert sys.platform=='linux'
    assert a.source_commit==subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    assert len(a.source_commit)==40
    audit_path=ROOT/'build/experiments/csv-window-mmap-audit-v2/manifest.json'
    audit=json.loads(audit_path.read_text());assert audit['status']=='passed_correctness_only'
    assert audit['result']['oversize_cases']==4 and audit['result']['pipe_cases']==2
    for name,digest in audit['dependencies'].items():assert sha(ROOT/name)==digest,name
    run=ROOT/'build/pgo/w-mmap-01';policy=ROOT/'build/release-plan/w-mmap/build-policy.md'
    flags=['-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS','-DRING_NO_SHIFT_PREFETCH',
           '-DRING_FOREST_LUT_TABLE_HEADER="../../components/forest/forest_lut_support_adapter.hpp"',
           '-DRING_ENDPOINT_LAZY120','-DRING_ENDPOINT_LAZY120_FROZEN_WINNERS','-DCSV_IO_WINDOW_MMAP']
    command=[sys.executable,str(ROOT/'tools/build_pgo.py'),'--run-dir',str(run),
        '--data-role','development','--train-input','build/samples/uniform01_1m.request.csv',
        '--train-input','data/public/public.csv','--cpu',str(a.cpu),*['--extra-flag='+f for f in flags]]
    record=dict(candidate='w-mmap',source_commit=a.source_commit,command=command,
        audit_sha256=sha(audit_path),wrapper_sha256=sha(Path(__file__)),policy_snapshot=str(policy),
        scope='PGO only; W model and 22 assets unchanged; only mapped regular-file input. CSE, descriptor audit, stage profile, CSV-fast and P/R disabled.')
    print(json.dumps(record),flush=True)
    if not a.execute:return
    assert not run.exists() and not policy.exists()
    policy.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(ROOT/'docs/optimization-plan.md',policy)
    (policy.parent/'build-registration.json').write_text(json.dumps(record,indent=2)+'\n')
    subprocess.run(command,cwd=ROOT,check=True)
if __name__=='__main__':main()
