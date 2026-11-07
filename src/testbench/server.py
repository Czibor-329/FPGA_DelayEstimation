import argparse
import fcntl
import json
import threading
import sys
import subprocess
import uuid
from datetime import datetime
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from urllib.parse import urlsplit, unquote
from uploads import receive
from bench import CODE, HOME, ROOT, SETS, RUNS, cached, packages, read, save

guard=threading.RLock()
finished={}
live=set()

def recommended_package(available):
    try:
        current=read(ROOT/'dist/current-best.json')
        name=current['package']['path'].replace('\\','/').rsplit('/',1)[-1]
        selected='dist/platform-trial/'+name
        return selected if selected in available else None
    except (OSError,ValueError,KeyError,TypeError):
        return None

def history():
    with guard:
        pending=[]
        for job_id in tuple(live):
            folder=RUNS/job_id
            j=read(folder/"status.json")
            if j["state"]=="running":
                with (folder/"worker.lock").open("a") as owner:
                    try:fcntl.flock(owner,fcntl.LOCK_EX|fcntl.LOCK_NB)
                    except BlockingIOError:pending.append(j);continue
                    j.update(state="failed",phase="已中断",error="测试进程已退出")
                    save(folder/"status.json",j)
            finished[job_id]=j
            live.remove(job_id)
        return sorted([*finished.values(),*pending],key=lambda j:(j.get("created",""),j["id"]),reverse=True)

def dispatch(j):
    folder=RUNS/j["id"]
    with (folder/"worker.lock").open("a") as owner,(folder/"worker.log").open("ab") as log:
        fcntl.flock(owner,fcntl.LOCK_EX)
        save(folder/"status.json",j)
        live.add(j["id"])
        try:
            proc=subprocess.Popen([sys.executable,CODE/"worker.py",j["id"]],stdin=subprocess.DEVNULL,stdout=log,stderr=log,
                start_new_session=True,pass_fds=(owner.fileno(),))
            threading.Thread(target=proc.wait,daemon=True).start()
        except OSError as e:
            j.update(state="failed",phase="启动失败",error=str(e));save(folder/"status.json",j)
            raise ValueError(str(e)) from e

class Handler(BaseHTTPRequestHandler):
    def send(self,code,data,kind="application/json; charset=utf-8"):
        if not isinstance(data,bytes):data=json.dumps(data,ensure_ascii=False).encode()
        self.send_response(code);self.send_header("Content-Type",kind)
        self.send_header("Content-Length",str(len(data)));self.send_header("Cache-Control","no-store")
        self.end_headers();self.wfile.write(data)
    def do_GET(self):
        path=urlsplit(self.path).path
        if path=="/api":
            available=list(packages())
            return self.send(200,dict(app="rd-eda-testbench",packages=available,recommended_package=recommended_package(available),datasets=[dict(id=k,name=v[0],rows=v[2],available=(ROOT/v[1]).is_file(),ready=bool(cached(k))) for k,v in SETS.items()],jobs=history()))
        if path.startswith("/logs/"):
            job_id=path.removeprefix("/logs/")
            if job_id not in {j["id"] for j in history()}:return self.send(404,{"error":"未找到"})
            log=RUNS/job_id/"run.log"
            if not log.exists():return self.send(404,{"error":"没有运行日志"})
            return self.send(200,log.read_bytes(),"text/plain; charset=utf-8")
        if path in ("/","/app.js","/style.css"):
            file,kind={"/":("index.html","text/html"),"/app.js":("app.js","text/javascript"),"/style.css":("style.css","text/css")}[path]
            return self.send(200,(CODE/file).read_bytes(),kind+"; charset=utf-8")
        return self.send(404,{"error":"未找到"})
    def do_POST(self):
        host=self.headers.get("Host","")
        if host.split(":")[0] not in ("127.0.0.1","localhost") or self.headers.get("Origin") not in (None,"http://"+host):
            return self.send(403,{})
        if self.path=="/api/packages":
            try:
                if self.headers.get_content_type()!="application/zip":raise ValueError("需要 ZIP")
                path=receive(self.rfile,int(self.headers.get("Content-Length","0")),unquote(self.headers.get("X-Filename","")))
                return self.send(201,{"package":path})
            except (ValueError,OSError) as e:return self.send(400,{"error":str(e)})
        if self.path!="/api/jobs":return self.send(404,{})
        if self.headers.get("Origin") not in (None,"http://"+self.headers.get("Host","")) or self.headers.get_content_type()!="application/json":return self.send(403,{})
        try:
            size=int(self.headers["Content-Length"])
            if not 0<size<=8192:raise ValueError("请求大小无效")
            v=json.loads(self.rfile.read(size));k=v["dataset"];kind=v["kind"];p=v.get("package","")
            storage=v.get('storage','workspace')
            if storage not in ('workspace','workspace-compressed','wsl-local'):raise ValueError('存储模式无效')
            gold_mode=v.get('gold_mode','full')
            if gold_mode not in ('full','compact'):raise ValueError('金标模式无效')
            repeat=v.get('repeat_of')
            if repeat is not None and (kind!='test' or not isinstance(repeat,str)):
                raise ValueError('复测需要指定已完成的测试 ID')
            if k not in SETS or not (ROOT/SETS[k][1]).is_file() or kind not in ("prepare","test") or (kind=="test" and p not in packages()):raise ValueError("包或数据集无效")
            with guard:
                if any(j["state"]=="running" for j in history()):return self.send(409,{"error":"已有任务正在运行"})
                if repeat is not None and not (repeat in finished and finished[repeat].get('state')=='done'
                                              and finished[repeat].get('kind')=='test' and finished[repeat].get('dataset')==k):
                    raise ValueError('复测回执与所选数据集不匹配')
                j=dict(id=uuid.uuid4().hex,created=datetime.now().astimezone().isoformat(timespec="seconds"),kind=kind,package=p if kind=="test" else "",dataset=k,state="running",phase="等待开始",fraction=None)
                j['storage']=storage
                j['gold_mode']=gold_mode
                if repeat is not None:j['repeat_of']=repeat
                folder=RUNS/j["id"];folder.mkdir();dispatch(j)
            self.send(201,j)
        except (ValueError,TypeError,KeyError) as e:self.send(400,{"error":str(e)})
    def log_message(self,*args):pass

if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("--port",type=int,default=8765)
    args=parser.parse_args()
    lock=(HOME/".server.lock").open("a")
    try:fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
    except BlockingIOError:raise SystemExit("测试台已启动")
    server=ThreadingHTTPServer(("127.0.0.1",args.port),Handler)
    for path in RUNS.glob("*/status.json"):
        j=read(path)
        if j["state"]=="running":live.add(j["id"])
        else:finished[j["id"]]=j
    history()
    server.serve_forever()

