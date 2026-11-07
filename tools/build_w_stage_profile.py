"""Build a fresh instrumented W PGO diagnostic; never a submission candidate."""
import argparse,hashlib,json,shutil,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source-commit',required=True)
    p.add_argument('--cpu',type=int,required=True)
    p.add_argument('--execute',action='store_true')
    a=p.parse_args()
    assert sys.platform=='linux','Build in Linux/WSL'
    head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    assert a.source_commit==head and len(head)==40
    run=ROOT/'build/pgo/w-stage-profile-01'
    registration=ROOT/'build/campaign/w-stage-profile-build-20261105.json'
    policy=ROOT/'build/campaign/w-stage-profile-build-policy-20261105.md'
    flags=['-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS','-DRING_NO_SHIFT_PREFETCH',
           '-DRING_FOREST_LUT_TABLE_HEADER="../../components/forest/forest_lut_support_adapter.hpp"',
           '-DRING_ENDPOINT_LAZY120','-DRING_ENDPOINT_LAZY120_FROZEN_WINNERS','-DRING_STAGE_PROFILE']
    command=[sys.executable,str(ROOT/'tools/build_pgo.py'),'--run-dir',str(run),
             '--data-role','development','--train-input','build/samples/uniform01_1m.request.csv',
             '--train-input','data/public/public.csv','--cpu',str(a.cpu),
             *['--extra-flag='+flag for flag in flags]]
    record=dict(status='registered_diagnostic_build',source_commit=head,command=command,
                tool_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                submission_candidate=False,scope='Fresh instrumented PGO; one U10M diagnostic later, no W benchmark repeat and no performance ranking')
    print(json.dumps(record),flush=True)
    if not a.execute:return
    assert not run.exists() and not registration.exists() and not policy.exists()
    shutil.copyfile(ROOT/'docs/optimization-plan.md',policy)
    registration.write_text(json.dumps(record,indent=2)+'\n')
    subprocess.run(command,cwd=ROOT,check=True)

if __name__=='__main__':main()
