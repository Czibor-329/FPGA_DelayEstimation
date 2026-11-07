from datetime import datetime
from pathlib import Path
import shutil
from bench import ROOT, RUNS, read, save

def record(source, label, key, fields, identity_key=None):
    name="prior-"+(identity_key or source.stem)
    folder=RUNS/name
    folder.mkdir(exist_ok=True)
    if not (folder/"original.json").exists():shutil.copy2(source,folder/"original.json")
    log=source.with_suffix(".log")
    if source.name.endswith(".run.json"):log=source.with_suffix("").with_suffix(".log")
    if log.exists() and not (folder/"run.log").exists():shutil.copy2(log,folder/"run.log")
    stamp=datetime.fromtimestamp(source.stat().st_mtime).astimezone().isoformat(timespec="seconds")
    job=dict(id=name,state="done",kind="test",phase="完成",dataset=key,label=label,created=stamp,source=str(source.relative_to(ROOT)))
    job.update({k:v for k,v in fields.items() if v is not None and k in ("cpu","wall","init","query","accuracy","rows","conditional_total","package_sha256","request_sha256","created","state","phase","error","input_file")})
    save(folder/"status.json",job)

if __name__=="__main__":
    lab=ROOT/"build/tes99"
    for r in read(ROOT/"dist/platform-trial/TES-U1B-results.json")["full_u1b"]:
        record(ROOT/r["receipt"],r["label"],"U1B",r)
    for path in lab.glob("ring-regular-U1B-*.json"):
        r=read(path)
        record(path,"ring-corner12stream","U1B",dict(r,init=r.get("init_cpu_s"),query=r.get("query_cpu_s")))
    for p in sorted((ROOT/"build/eval").glob("*/*.run.json")):
        r=read(p);f=r.get("estimator_fields") or {};s=r.get("score") or {}
        inp=Path((r.get("input") or {}).get("path",""))
        ds=inp.stem.removesuffix(".request")
        if ds in ("request","sample"):ds=inp.parent.name
        label=p.parent.name
        identifier=label+"-"+p.name.removesuffix(".run.json")
        if label=="reference-q2-u01-1m":label,ds,identifier="q2","U1M","q2-U1M"
        err=r.get("failure");failed=bool(err) or r.get("returncode")!=0
        record(p,label,ds,dict(rows=f.get("rows"),cpu=r.get("cpu_s"),wall=r.get("wall_s"),query=f.get("query_cpu_s"),init=f.get("init_cpu_s"),accuracy=s.get("accuracy") if isinstance(s,dict) else None,created=datetime.fromisoformat(r["started_utc"]).astimezone().isoformat(timespec="seconds"),state="failed" if failed else "done",phase="失败" if failed else "完成",error=str(err) if err else None,input_file=str(inp)),identifier)

