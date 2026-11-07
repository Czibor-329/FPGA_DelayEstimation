import os
from bench import ROOT,INPUTS,SETS,read,save,identity
for key, rel in [("U1B","build/tes99/U1B.request.csv"),("U100M","build/samples/uniform-screen100m.request.csv"),("U1M","build/samples/uniform01_1m.request.csv")]:
    old=ROOT/rel
    folder=INPUTS/key
    folder.mkdir(exist_ok=True)
    req=folder/"request.csv"
    m=read(old.with_suffix(".csv.json"))
    if not req.exists():
        if not old.exists():continue
        os.link(old,req)
    assert req.stat().st_size==m["request_bytes"] and m["rows"]==SETS[key][2]
    save(folder/"manifest.json",dict(rows=m["rows"],gold=identity(ROOT/SETS[key][1]),input=identity(req),sha256=m["request_sha256"]))

