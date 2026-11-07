"""Structured argv for registered fixed-U50M-LUT PGO candidates."""
import argparse,hashlib,json,shutil,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--variant',choices=['fit','l120-fit','l120-fit-winner'],required=True)
    p.add_argument('--source-commit',required=True)
    p.add_argument('--cpu',type=int,required=True)
    p.add_argument('--execute',action='store_true')
    a=p.parse_args()
    if sys.platform!='linux':p.error('Run in Linux/WSL')
    commit=subprocess.check_output(['git','rev-parse',a.source_commit],cwd=ROOT,text=True).strip()
    head=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    if commit!=a.source_commit or commit!=head:p.error('Full frozen source commit must equal HEAD')
    candidate={'fit':'direct-fit-u50m','l120-fit':'l120-fit-u50m',
               'l120-fit-winner':'l120-fit-winner'}[a.variant]
    run='build/pgo/'+candidate+'-01'
    policy=ROOT/'build/release-plan'/candidate/'build-policy.md'
    flags=['-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS','-DRING_NO_SHIFT_PREFETCH',
           '-DRING_FOREST_LUT_TABLE_HEADER="../../components/forest/forest_lut_support_adapter.hpp"']
    if a.variant in ('l120-fit','l120-fit-winner'):flags.append('-DRING_ENDPOINT_LAZY120')
    if a.variant=='l120-fit-winner':flags.append('-DRING_ENDPOINT_LAZY120_FROZEN_WINNERS')
    command=[sys.executable,str(ROOT/'tools/build_pgo.py'),'--run-dir',run,'--data-role','development',
             '--train-input','build/samples/uniform01_1m.request.csv','--train-input','data/public/public.csv',
             '--cpu',str(a.cpu),*['--extra-flag='+flag for flag in flags]]
    record=dict(candidate=candidate,source_commit=commit,command=command,policy_snapshot=str(policy),
                wrapper_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                scope='PGO build only; no native evaluation; CSV/P/R disabled')
    print(json.dumps(record),flush=True)
    if not a.execute:return
    if (ROOT/run).exists() or policy.exists():p.error('New PGO run and policy snapshot required')
    policy.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(ROOT/'docs/optimization-plan.md',policy)
    (policy.parent/'build-registration.json').write_text(json.dumps(record,indent=2)+'\n')
    subprocess.run(command,cwd=ROOT,check=True)
if __name__=='__main__':main()
