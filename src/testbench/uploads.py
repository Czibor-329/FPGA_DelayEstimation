import os
import tempfile
import zipfile
from pathlib import Path
from bench import HOME, ROOT

def receive(stream, size, name):
    if not 0<size<=100*1024**2:
        raise ValueError("提交包大小须在 100 MiB 以内")
    if not name or Path(name).name!=name or len(name)>120 or any(c in '<>:"/\\|?*' or ord(c)<32 for c in name) or not name.lower().endswith(".zip"):
        raise ValueError("ZIP 文件名无效")
    target=HOME/"packages"/name
    with tempfile.NamedTemporaryFile(dir=target.parent,suffix=".part") as tmp:
        left=size
        while left:
            part=stream.read(min(1<<20,left))
            if not part:raise ValueError("上传中断")
            tmp.write(part);left-=len(part)
        tmp.flush()
        try:
            with zipfile.ZipFile(tmp.name) as z:
                if "bin/estimate" not in z.namelist() or sum(e.file_size for e in z.infolist())>3*1024**3:
                    raise ValueError("需要包含 bin/estimate 的提交包")
        except zipfile.BadZipFile as e:raise ValueError("ZIP 文件损坏") from e
        try:os.link(tmp.name,target)
        except FileExistsError as e:raise ValueError("已存在同名包") from e
    return str(target.relative_to(ROOT))

