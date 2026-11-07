"""Windows-only, fixed-scope hardlink dedup of completed identical U100M outputs."""
import ctypes
from ctypes import wintypes
import datetime
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import uuid

ROOT=Path(__file__).resolve().parents[1]
EVAL=ROOT/'build/eval'
NAMES=['frozen-request100m','pgo-lut01-request100m','pgo-baseline-request100m']
EXPECTED_SHA='d51431da61f337174faf2695e3a7a7b2bb16f2cb567cda4b7f6ff7f6bc5e289b'
EXPECTED_BYTES=4013315432
OUT=ROOT/'build/space-maintenance/uniform100m-hardlinks-20261104'
KERNEL=ctypes.WinDLL('kernel32',use_last_error=True) if os.name=='nt' else None

def need(ok,message):
    if not ok:raise RuntimeError(message)

def sha(path):
    h=hashlib.sha256()
    with path.open('rb') as f:
        while data:=f.read(8<<20):h.update(data)
    return h.hexdigest()

def identity(path):
    s=path.lstat()
    need(stat.S_ISREG(s.st_mode) and not s.st_file_attributes&stat.FILE_ATTRIBUTE_REPARSE_POINT,'Nonregular/reparse path')
    return dict(path=str(path),dev=s.st_dev,ino=s.st_ino,bytes=s.st_size,mtime_ns=s.st_mtime_ns,ctime_ns=s.st_ctime_ns,nlink=s.st_nlink)

def idle_windows(path):
    # Zero sharing fails if any existing Windows/DrvFS handle conflicts; this
    # opens read-only and closes immediately. No delete/move shell is involved.
    KERNEL.CreateFileW.argtypes=[wintypes.LPCWSTR,wintypes.DWORD,wintypes.DWORD,wintypes.LPVOID,wintypes.DWORD,wintypes.DWORD,wintypes.HANDLE]
    KERNEL.CreateFileW.restype=wintypes.HANDLE
    KERNEL.CloseHandle.argtypes=[wintypes.HANDLE]
    h=KERNEL.CreateFileW(str(path),0x80000000,0,None,3,0x80,None)
    need(h!=ctypes.c_void_p(-1).value,'File has active/conflicting handle: '+str(path)+' error='+str(ctypes.get_last_error()))
    KERNEL.CloseHandle(h)

def idle_wsl(paths):
    # Read-only inventory; all filesystem mutation remains in this native Python.
    linux=['/mnt/d/project/RD_EDA_minimal/'+p.relative_to(ROOT).as_posix() for p in paths]
    script="""import os,json,pathlib,sys
targets=set(json.loads(sys.argv[1]));found=[];commands=[]
for p in pathlib.Path('/proc').iterdir():
 if not p.name.isdigit() or int(p.name)==os.getpid():continue
 try:
  command=(p/'cmdline').read_bytes().replace(b'\\0',b' ').decode(errors='replace')
  if any(x in command for x in targets):commands.append({'pid':int(p.name),'command':command})
  for f in (p/'fd').iterdir():
   try:
    v=os.readlink(f)
    if v.removesuffix(' (deleted)') in targets:found.append({'pid':int(p.name),'fd':f.name,'path':v})
   except (FileNotFoundError,PermissionError):pass
 except (FileNotFoundError,PermissionError,ProcessLookupError):pass
print(json.dumps({'open_handles':found,'command_references':commands}))
"""
    r=subprocess.run(['wsl.exe','--cd','/mnt/d/project/RD_EDA_minimal','python3','-c',script,json.dumps(linux)],capture_output=True,check=True)
    info=json.loads(r.stdout.decode('utf-8-sig'))
    need(not info['open_handles'] and not info['command_references'],'WSL active file use: '+str(info))
    return info

def save(record):
    tmp=OUT/'manifest.json.tmp'
    tmp.write_text(json.dumps(record,indent=2,ensure_ascii=False)+'\n',encoding='utf-8')
    os.replace(tmp,OUT/'manifest.json')

def main():
    need(os.name=='nt','Use native Windows Python')
    need(ROOT==Path(r'D:\project\RD_EDA_minimal'),'Wrong workspace')
    need(not OUT.exists(),'Evidence directory already exists')
    KERNEL.GetVolumeInformationW.argtypes=[wintypes.LPCWSTR,wintypes.LPWSTR,wintypes.DWORD,ctypes.POINTER(wintypes.DWORD),ctypes.POINTER(wintypes.DWORD),ctypes.POINTER(wintypes.DWORD),wintypes.LPWSTR,wintypes.DWORD]
    KERNEL.GetVolumeInformationW.restype=wintypes.BOOL
    fs=ctypes.create_unicode_buffer(32)
    need(KERNEL.GetVolumeInformationW(str(ROOT.anchor),None,0,None,None,None,fs,len(fs)),'Volume identity failure')
    need(fs.value=='NTFS','Hardlink dedup requires NTFS')
    KERNEL.GetCurrentProcess.restype=wintypes.HANDLE
    KERNEL.SetProcessAffinityMask.argtypes=[wintypes.HANDLE,ctypes.c_size_t]
    need(KERNEL.SetProcessAffinityMask(KERNEL.GetCurrentProcess(),1<<6),'CPU6 affinity failed')
    paths=[EVAL/name/'0001-r01.csv' for name in NAMES]
    for path in paths:
        need(path.resolve(strict=True)==path and path.is_relative_to(EVAL.resolve(strict=True)),'Target escapes build/eval')
        for parent in (path,*path.parents):
            need(not parent.is_symlink(),'Symlink ancestor')
            if parent==ROOT:break
    records=[]
    for path in paths:
        summary=path.parent/'summary.json';run=path.parent/'0001-r01.run.json'
        m=json.loads(summary.read_text(encoding='utf-8'));r=m['runs'][0]
        need(m['status']=='passed_local_checks' and not r.get('failure') and r['score']['rows']==100000000,'Run is not complete/passed U100M')
        need(r['output_identity']['sha256']==EXPECTED_SHA and r['output_identity']['bytes']==EXPECTED_BYTES,'Historical content differs')
        need('output_stat_after_scoring' not in r and 'stat_snapshot' not in r['output_identity'],'Output stat binding exists')
        refs=subprocess.run(['rg','-l','-F',path.parent.name+'/0001-r01.csv','build','docs','tools','-g','*.json','-g','*.py','-g','*.sh','-g','*.ps1','-g','*.md'],cwd=ROOT,capture_output=True,text=True,check=True)
        refs=[(ROOT/p).resolve() for p in refs.stdout.splitlines()]
        need(set(refs)=={summary,run},'Unexpected external reference: '+str(refs))
        rr=json.loads(run.read_text(encoding='utf-8'))
        need(not rr.get('failure') and 'output_stat_after_scoring' not in rr,'Run record stat binding')
        before=identity(path);need(before['bytes']==EXPECTED_BYTES and before['nlink']==1,'Unexpected size/link count')
        records.append(dict(before=before,summary=dict(path=str(summary),sha256=sha(summary)),run_record=dict(path=str(run),sha256=sha(run)),references=[str(x) for x in refs]))
    need(len({x['before']['dev'] for x in records})==1 and len({x['before']['ino'] for x in records})==3,'Files must be distinct same-volume records')
    OUT.mkdir(parents=True)
    record=dict(status='checking',started_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),tool_sha256=sha(Path(__file__)),filesystem=fs.value,
                source=str(paths[0]),files=records,expected_sha256=EXPECTED_SHA,expected_bytes=EXPECTED_BYTES,free_before=shutil.disk_usage(ROOT).free,
                protected_scope='No M100M/C1B references, active Q64 outputs, user data, ZIPs, inputs or golden files touched',operations=[])
    save(record)
    try:
        record['initial_wsl_check']=idle_wsl(paths)
        for path,item in zip(paths,records):
            idle_windows(path);print('Full SHA before: '+str(path),flush=True)
            item['before_sha256']=sha(path)
            need(item['before_sha256']==EXPECTED_SHA and identity(path)==item['before'],'Content/stat changed during full SHA')
            idle_windows(path);save(record)
        record['pre_mutation_wsl_check']=idle_wsl(paths);save(record)
        source=paths[0]
        for path,item in zip(paths[1:],records[1:]):
            idle_windows(source);idle_windows(path)
            need(identity(path)==item['before'],'Target changed before link')
            need(identity(source)['ino']==records[0]['before']['ino'] and identity(source)['bytes']==EXPECTED_BYTES,'Source changed')
            temporary=path.with_name('.dedup-'+uuid.uuid4().hex+'.tmp')
            need(temporary.parent==path.parent and temporary.is_relative_to(EVAL),'Temp escaped target directory')
            operation=dict(target=str(path),temporary=str(temporary),source=str(source),status='prepared')
            record['operations'].append(operation);save(record)
            os.link(source,temporary)
            need(os.path.samefile(source,temporary),'Temporary link identity mismatch')
            # The old target remains intact until this atomic replacement.
            os.replace(temporary,path)
            need(os.path.samefile(source,path),'Replacement did not preserve source identity')
            operation.update(status='replaced',after=identity(path));save(record)
        for path,item in zip(paths,records):
            idle_windows(path);print('Full SHA after: '+str(path),flush=True)
            item['after_sha256']=sha(path);item['after']=identity(path)
            need(item['after_sha256']==EXPECTED_SHA and item['after']['bytes']==EXPECTED_BYTES and item['after']['nlink']==3,'Post-link identity/hash failure')
            need(os.path.samefile(source,path),'Paths do not share identical file record')
            need(sha(Path(item['summary']['path']))==item['summary']['sha256'] and sha(Path(item['run_record']['path']))==item['run_record']['sha256'],'Historical evidence changed')
            save(record)
        record.update(status='passed',completed_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),free_after=shutil.disk_usage(ROOT).free,
                      logical_duplicate_bytes_released=EXPECTED_BYTES*2,all_original_paths_retained=True,all_bytes_and_sha_preserved=True,
                      filesystem_identity='All three paths share one NTFS file record; final link count=3')
        record['observed_free_delta']=record['free_after']-record['free_before']
        record['free_delta_note']='Concurrent authorized workloads may change volume free space; duplicate-record release is separately counted.'
        save(record);print(json.dumps({k:record[k] for k in ('status','logical_duplicate_bytes_released','free_before','free_after','observed_free_delta')}),flush=True)
    except BaseException as e:
        record.update(status='failed',error=str(e));save(record);raise

if __name__=='__main__':main()
