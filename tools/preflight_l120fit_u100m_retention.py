"""Prepare one exact old L120-FIT duplicate-output receipt. Never deletes files."""
import argparse, datetime, hashlib, json, stat
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
TARGET=ROOT/'build/benchmarks/fit-u100m-single-v1/variants/L120-FIT/0001-r01.csv'
KEEP=ROOT/'build/eval/l120-fit-winner-U100M/0001-r01.csv'
SHA='4dd6c5da115345113075d188e4081a128fb548387b7b450ad5f670f306f278c7'
BYTES=4013314288
def need(ok,msg):
    if not ok:raise ValueError(msg)
def local(value):
    s=str(value).replace('\\','/')
    for prefix in ('/mnt/d/project/RD_EDA_minimal/','D:/project/RD_EDA_minimal/'):
        if s.startswith(prefix):s=s[len(prefix):]
    p=(ROOT/s).resolve();need(p.is_relative_to(ROOT),'Outside minimal workspace');return p
def snapshot(p):
    need(p.resolve()==p and not any(q.is_symlink() for q in [p,*p.parents] if q.is_relative_to(ROOT)), 'Symlink/redirected path')
    s=p.lstat();need(stat.S_ISREG(s.st_mode) and s.st_nlink==1,'Nonregular or multiply linked file')
    return dict(dev=s.st_dev,ino=s.st_ino,size=s.st_size,mtime_ns=s.st_mtime_ns,ctime_ns=s.st_ctime_ns,nlink=s.st_nlink)
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--output',required=True);a=ap.parse_args();out=local(a.output)
    need(not out.exists() and out.is_relative_to(ROOT/'build/campaign'),'New campaign receipt required')
    records=[]
    def read(name):
        p=ROOT/name;s=p.stat();need(s.st_size<5000000,'Metadata too large');raw=p.read_bytes()
        need((s.st_size,s.st_mtime_ns,s.st_ctime_ns)==(p.stat().st_size,p.stat().st_mtime_ns,p.stat().st_ctime_ns),'Metadata changed')
        records.append(dict(path=name,bytes=len(raw),sha256=hashlib.sha256(raw).hexdigest()))
        return json.loads(raw)
    old=read('build/benchmarks/fit-u100m-single-v1/summary.json')
    winner=read('build/eval/l120-fit-winner-U100M/summary.json')
    need(old['status']=='passed_local_single_measurement_checks' and winner['status']=='passed_local_checks','Evidence not closed/passed')
    selected=[r for r in old['runs'] if local(r['output_identity']['path'])==TARGET]
    need(len(selected)==1 and len(winner['runs'])==1,'Ambiguous run')
    before=[]
    for path,run in ((TARGET,selected[0]),(KEEP,winner['runs'][0])):
        need(local(run['output_identity']['path'])==path and run['output_identity']['sha256']==SHA and run['output_identity']['bytes']==BYTES,'Not registered equal output')
        need(run['returncode']==0 and run['failure'] is None and run['score']['rows']==100000000,'Run not accepted U100M')
        s=snapshot(path);need(s==run['output_stat_after_scoring'],'Raw stat changed since full identity')
        before.append(s)
    need(TARGET!=KEEP and before[0]['ino']!=before[1]['ino'],'Target is protected W output')
    for path,s in zip((TARGET,KEEP),before):need(snapshot(path)==s,'Stat changed during preflight')
    receipt=dict(schema='old-l120fit-u100m-duplicate-retention-preflight-v1',status='preflight_passed_pending_root_single_file_execution',
        checked_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),target=str(TARGET),protected_identical_W_output=str(KEEP),
        target_stat=before[0],protected_stat=before[1],historical_full_sha256=SHA,bytes=BYTES,
        complete_output_identity_equal=True,sha256_recomputed=False,evidence=records,
        scope='Only old L120-FIT U100M derived duplicate. Preserve W, all original data, model/ZIP/source, score/log/summary and every external-task file.',
        exact_windows_target='D:\\project\\RD_EDA_minimal\\build\\benchmarks\\fit-u100m-single-v1\\variants\\L120-FIT\\0001-r01.csv',
        deletion_executed=False,raw_retained=True,protected_W_raw_retained=True,
        next_step='Root independently rechecks exact absolute LiteralPath/reparse flags immediately and executes at most this one file deletion. Stop on rejection; write separate completion receipt, do not rewrite historical reports.',
        tool_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
    with out.open('x',encoding='utf-8') as f:json.dump(receipt,f,indent=2);f.write('\n')
    print(json.dumps(dict(status=receipt['status'],receipt=str(out),bytes=BYTES,deletion_executed=False)))
if __name__=='__main__':main()
