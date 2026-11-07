import json
import sys
import subprocess
import time
import urllib.request
import webbrowser
from pathlib import Path

folder=Path(__file__).resolve().parent
url="http://127.0.0.1:8765"
def ready():
    try:
        with urllib.request.urlopen(url+"/api",timeout=1) as response:
            return json.load(response).get("app")=="rd-eda-testbench"
    except (OSError,ValueError):
        return False
if not ready():
    state = folder.parents[1] / "testbench"
    state.mkdir(exist_ok=True)
    with (state/"server.log").open("ab") as log:
        child=subprocess.Popen(["wsl","--exec","python3","server.py"],cwd=folder,
            stdin=subprocess.DEVNULL,stdout=log,stderr=log,creationflags=subprocess.CREATE_NO_WINDOW)
    for _ in range(60):
        if ready():break
        if child.poll() is not None:break
        time.sleep(1)
if not ready():raise SystemExit("启动失败，请查看 testbench/server.log")
if "--no-open" not in sys.argv:webbrowser.open(url)

