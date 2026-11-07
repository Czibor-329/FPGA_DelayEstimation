"""Build exact-label Windows generators; does not generate any dataset."""
import argparse, hashlib, json, os, shutil, subprocess
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

def main():
    p=argparse.ArgumentParser();p.add_argument('kind',choices=['uniform','coordinate','mechanism','all']);p.add_argument('--compiler',type=Path);args=p.parse_args()
    compiler=args.compiler
    if compiler is None:
        paths=list((Path(os.environ['LOCALAPPDATA'])/'Microsoft/WinGet/Packages').glob('BrechtSanders.WinLibs.POSIX.*/mingw64/bin/g++.exe'))
        compiler=paths[0] if paths else Path(shutil.which('g++') or 'g++')
    results=[]
    for kind in (['uniform','coordinate','mechanism'] if args.kind=='all' else [args.kind]):
        src=ROOT/'src/generators'/kind/'generator.cpp';out=ROOT/'build/generators'/kind/'generate_data.exe';out.parent.mkdir(parents=True,exist_ok=True)
        dep_text=subprocess.check_output([str(compiler),'-std=c++17','-MM',str(src)],text=True).replace('\\\n',' ')
        deps={}
        for name in dep_text.split(': ',1)[1].split():
            path=Path(name).resolve();assert path.is_relative_to(ROOT),('external source dependency',path)
            with path.open('rb') as f:deps[path.relative_to(ROOT).as_posix()]=hashlib.file_digest(f,'sha256').hexdigest()
        cmd=[str(compiler),'-std=c++17','-O3','-static','-municode','-DTORUS_X=60','-DTORUS_Y=60',str(src),'-o',str(out),'-lbcrypt','-lpsapi']
        subprocess.run(cmd,check=True)
        with out.open('rb') as f:digest=hashlib.file_digest(f,'sha256').hexdigest()
        results.append(dict(kind=kind,command=cmd,binary_sha256=digest,dependencies=deps))
    (ROOT/'build/generator-build.json').write_text(json.dumps(results,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(results,indent=2))
if __name__=='__main__':main()
