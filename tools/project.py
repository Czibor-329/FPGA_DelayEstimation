"""Small Linux/WSL entry point; paths always resolve inside this workspace."""
import argparse, hashlib, json, os, re, subprocess, sys, time, tarfile
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
BIN=ROOT/'build/bin'

def sha(p):
    with Path(p).open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def save(p,x):
    p.parent.mkdir(parents=True,exist_ok=True)
    p.write_text(json.dumps(x,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
def linux():
    if sys.platform!='linux':raise SystemExit('Estimator commands require Linux/WSL; see README.md.')
def build(scorer=False, legacy=False):
    linux();BIN.mkdir(parents=True,exist_ok=True)
    if not scorer and not legacy:
        current=json.loads((ROOT/'dist/current-best.json').read_text(encoding='utf8'))
        relative=current.get('rebuild',{}).get('source_directory','build/net-group-20261106/'+current['code'])
        frozen=(ROOT/relative).resolve()
        if not frozen.is_relative_to(ROOT.resolve()):raise ValueError('Frozen source must be inside the workspace')
        if not (frozen/'build.json').is_file():
            archive=ROOT/'dist/platform-trial'/Path(current['source']['path'].replace('\\','/')).name
            if sha(archive)!=current['source']['sha256']:raise ValueError('Published source archive identity changed')
            frozen.parent.mkdir(parents=True,exist_ok=True)
            with tarfile.open(archive) as bundle:bundle.extractall(frozen.parent,filter='data')
        record=json.loads((frozen/'build.json').read_text(encoding='utf8'))
        if record['tes_zip_sha256']!=current['package']['sha256']:raise ValueError('Rebuild source does not match the indexed package')
        for name,expected in record['inputs'].items():
            if sha(frozen/name)!=expected:raise ValueError('Frozen input changed: '+name)
        out=BIN/(current['code']+'-estimate')
        if out.exists():
            if sha(out)!=record['binary_sha256']:raise ValueError('Existing rebuild differs: '+str(out))
        else:
            subprocess.run([sys.executable,str(frozen/'rebuild.py'),'--output',str(out)],check=True)
        result=dict(binary=str(out),binary_sha256=sha(out),release=current['code'],source_directory=relative,
                    scope='Verified rebuild of the indexed current submission; run package tests through testbench')
        save(ROOT/'build/current-release-build.json',result);print(json.dumps(result));return out
    if legacy and not scorer:
        current=json.loads((ROOT/'dist/current-best.json').read_text(encoding='utf8'))
        frozen=ROOT/current['rebuild']['source_directory']
        if not (frozen/'build.json').is_file():
            archive=ROOT/'dist/platform-trial'/Path(current['source']['path'].replace('\\','/')).name
            if sha(archive)!=current['source']['sha256']:raise ValueError('Published source archive identity changed')
            frozen.parent.mkdir(parents=True,exist_ok=True)
            with tarfile.open(archive) as bundle:bundle.extractall(frozen.parent,filter='data')
        record=json.loads((frozen/'build.json').read_text(encoding='utf8'))
        out=BIN/'estimate';flags=[]
        substitutions={'{src}':str(ROOT/'src'),'{out}':str(out),'{pgo}':str(frozen/'profile.data')}
        for flag in record['flags']:
            for key,value in substitutions.items():flag=flag.replace(key,value)
            flags.append(flag)
        compiler=record['compiler'];env=dict(os.environ)
        libs=Path(compiler).parents[1]/'lib/x86_64-linux-gnu'
        if libs.is_dir():env['LD_LIBRARY_PATH']=os.pathsep.join(filter(None,(str(libs),env.get('LD_LIBRARY_PATH'))))
        subprocess.run([compiler,*flags],check=True,env=env)
        result=dict(binary=str(out),binary_sha256=sha(out),flags=flags,
                    scope='Explicit research build from root src using current release parameters; not release acceptance')
        save(ROOT/'build/research-build.json',result);print(json.dumps(result));return out
    src=ROOT/('tools/score_output.cpp' if scorer else 'src/ring/estimate.cpp')
    out=BIN/('score' if scorer else 'estimate')
    cmd=['g++','-O3','-std=c++17']+([] if scorer else ['-mavx2','-mtune=alderlake','-static','-s','-DREPAIR_NEAR_MODE=1','-DREPAIR_IO_MIB=16'])+[str(src),'-o',str(out)]+([] if scorer else ['-llzma'])
    dep=subprocess.check_output(['g++','-std=c++17','-mavx2','-MM',str(src)],text=True).replace('\\\n',' ').split(':',1)[1].split()
    deps={}
    for name in dep:
        p=Path(name).resolve();assert p.is_relative_to(ROOT),('external source dependency',p)
        deps[p.relative_to(ROOT).as_posix()]=sha(p)
    subprocess.run(cmd,check=True,cwd=ROOT)
    result=dict(command=cmd,binary_sha256=sha(out),dependencies=deps,compiler=subprocess.check_output(['g++','--version'],text=True).splitlines()[0],pgo=False,scope='Relocated source rebuild; frozen runtime/estimate remains the delivered performance baseline.')
    save(ROOT/'build'/('scorer-build.json' if scorer else 'build.json'),result)
    print(json.dumps(dict(binary=str(out),sha256=result['binary_sha256'],dependencies=len(deps))))
    return out

def run(binary,inp,out,record,cpu=None):
    linux();binary=Path(binary).resolve();inp=Path(inp).resolve();out=Path(out).resolve()
    assert inp.is_file() and binary.is_file()
    if out.exists():raise SystemExit('Refusing to overwrite output: '+str(out))
    out.parent.mkdir(parents=True,exist_ok=True)
    cmd=[str(binary),'--graph',str(ROOT/'runtime/assets'),'--model',str(ROOT/'runtime/assets'),'-in',str(inp),'-out',str(out)]
    if cpu is not None:cmd=['taskset','-c',str(cpu)]+cmd
    env=os.environ.copy()
    for k in ['OMP_NUM_THREADS','OPENBLAS_NUM_THREADS','MKL_NUM_THREADS']:env[k]='1'
    log=record.with_suffix('.log');record.parent.mkdir(parents=True,exist_ok=True)
    if record.exists() or log.exists():raise SystemExit('Run evidence already exists: '+str(record))
    save(record.with_suffix('.protocol.json'),dict(hypothesis='Relocation correctness diagnostic unless explicitly registered as performance',input=str(inp),input_bytes=inp.stat().st_size,rss_limit_bytes=3000000000,timeout_s=180,stop='Nonzero return, extra thread, RSS>3GB or timeout',command=cmd))
    import resource,signal
    peak=threads=0;tick=time.monotonic();failure=None
    with log.open('xb') as err:
        proc=subprocess.Popen(cmd,stdout=err,stderr=err,cwd=ROOT,env=env,start_new_session=True)
        while True:
            pid,status,usage=os.wait4(proc.pid,os.WNOHANG)
            if pid:proc.returncode=os.waitstatus_to_exitcode(status);break
            try:
                stat=dict(x.split(':',1) for x in Path(f'/proc/{proc.pid}/status').read_text().splitlines() if ':' in x)
                peak=max(peak,int(stat.get('VmHWM','0').split()[0])*1024)
                threads=max(threads,int(stat.get('Threads','0').strip()))
            except (FileNotFoundError,ProcessLookupError):pass
            if peak>3000000000 or threads>1 or time.monotonic()-tick>180:
                failure='resource_or_time_guard';os.killpg(proc.pid,signal.SIGKILL)
                _,status,usage=os.wait4(proc.pid,0);proc.returncode=os.waitstatus_to_exitcode(status);break
            time.sleep(.03)
    fields={k:float(v) for k,v in re.findall(r'(\w+)=([0-9.eE+-]+)',log.read_text())}
    result=dict(command=cmd,returncode=proc.returncode,failure=failure,cpu_s=usage.ru_utime+usage.ru_stime,wall_s=time.monotonic()-tick,peak_rss_bytes=max(peak,usage.ru_maxrss*1024),sampled_threads=threads,fields=fields,input_sha256=sha(inp),binary_sha256=sha(binary),output_sha256=sha(out) if out.exists() else None,scope='Diagnostic only; not100M screening, full1B acceptance or platform score')
    save(record,result);assert proc.returncode==0 and failure is None,result
    print(json.dumps(result));return result

def score(gold,pred):
    linux();scorer=BIN/'score'
    if not scorer.exists():build(True)
    predicted='-' if str(pred)=='-' else str(Path(pred).resolve())
    return json.loads(subprocess.check_output([str(scorer),str(Path(gold).resolve()),predicted],text=True))

def main():
    parser=argparse.ArgumentParser();sub=parser.add_subparsers(dest='cmd',required=True)
    build_parser=sub.add_parser('build');build_parser.add_argument('--legacy',action='store_true',help='Explicit research build from root src; not the current frozen release')
    sub.add_parser('build-scorer')
    p=sub.add_parser('run');p.add_argument('--input',required=True,type=Path);p.add_argument('--output',required=True,type=Path);p.add_argument('--binary',type=Path,default=ROOT/'runtime/estimate');p.add_argument('--cpu',type=int)
    p=sub.add_parser('score');p.add_argument('gold',type=Path);p.add_argument('predictions',type=Path)
    args=parser.parse_args()
    if args.cmd in ['build','build-scorer']:build(args.cmd=='build-scorer',getattr(args,'legacy',False))
    elif args.cmd=='run':raise SystemExit('Submission tests must use testbench/ (POST http://127.0.0.1:8765/api/jobs); see src/testbench/README.md. This legacy direct-run CLI is retired.')
    else:print(json.dumps(score(args.gold,args.predictions),indent=2))
if __name__=='__main__':main()
