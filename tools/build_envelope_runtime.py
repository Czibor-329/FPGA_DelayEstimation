"""Build/audit optional v2, v3-32 or Q64 runtime without PGO or label fitting."""
import argparse
import json
from pathlib import Path
import shlex
import sys
import subprocess
import build_pgo as b

ROOT=b.ROOT

def dependencies(compiler,flags,source):
    raw=subprocess.check_output([compiler,*flags,"-MM","-MT","dependencies",str(source)],cwd=ROOT,text=True)
    names=shlex.split(raw.replace("\\\n"," ").split(":",1)[1])
    return {str(b.inside(Path(n) if Path(n).is_absolute() else ROOT/n).relative_to(ROOT)):b.sha(ROOT/n) for n in names}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--out-dir",type=Path,required=True)
    p.add_argument("--cpu",type=int,default=6)
    p.add_argument("--version",type=int,choices=[2,3,64],default=2)
    a=p.parse_args()
    if sys.platform!="linux":p.error("Linux/WSL only")
    out=b.inside(a.out_dir,ROOT/"build")
    if out.exists():p.error("New output directory required")
    (out/"bin").mkdir(parents=True)
    compiler,identity=b.compiler_identity("g++")
    flags=b.BASE_FLAGS+["-DRING_FOREST_LUT_DIRECT","-DRING_NO_SOURCE_WORDS","-DRING_NO_SHIFT_PREFETCH","-DRING_ENDPOINT_ENVELOPE"]
    testflags=b.BASE_FLAGS.copy()
    if a.version==3:flags+=["-DRING_ENDPOINT_ENVELOPE_V3"];testflags+=["-DRING_ENDPOINT_ENVELOPE_V3"]
    if a.version==64:flags+=["-DRING_ENDPOINT_ENVELOPE_Q64"];testflags+=["-DRING_ENDPOINT_ENVELOPE_Q64"]
    test=ROOT/"tests/endpoint_envelope_equivalence.cpp"
    sources=b.source_snapshot(compiler,flags)
    tests=dependencies(compiler,testflags,test)
    dense=ROOT/("build/experiments/endpoint-envelope-v2" if a.version==2 else "build/experiments/endpoint-envelope-v3-32")
    if a.version==64:dense=ROOT/'build/experiments/endpoint-envelope-v3-64-q2clip127'
    expected={"source_slack.u16":"5cee4991446c2462649bb525a301c74eabeeee6da91174d9082c7ac91c3c0bce",
              "target_bellman_slack.u16":"e0090618c638f5bb36e6368824f5b23b46e69748ce75a04dcd180b7007d3275c"}
    if a.version==3:expected={
        "source_nominal.i16":"035707d1a03fda06a1472486d8ae2b7f28a0ada70d0eca1fa4fa7091b3f682bd",
        "source_changed.i16":"23a753c0d0583993bb3f48e06ed75441e18df235eb9c7aa36897e4b112ab1bde",
        "target_nominal.i16":"10597502450bcfe206946123609a25ed76244c5f935417b0f14949be679c79f5",
        "target_changed.i16":"376d4472fb56c7846abb44f0c6bd167eb2bbf2d38989164018f2802e47003635"}
    if a.version==64:
        assert b.sha(dense/'manifest.json')=='41794dffc08dbf9be0d39a576932201ef05f439be06cbb6acb7dc6f64c424d6c'
        expected={
            "source_nominal.i16":"2d4671f6245f38cf837c6c9415d1f89f292ea6fa5e4d07178269ae900585bb40",
            "source_changed.i16":"73d38ab319f20377dd833ae209404a488ed8fd8ad9d64350519c7476d8b22e42",
            "target_nominal.i16":"5fc6ede01a4c230b08e1934d148d1a1c121f4864df318ccd0e35f57d07b32840",
            "target_changed.i16":"6fda448501b0835a4e3d1c8aeaba4d9932e2e5dd1ec4db794e1bf879d4d41de8"}
    for name,digest in expected.items():
        if b.sha(dense/name)!=digest:raise RuntimeError("Dense reference changed: "+name)
    assets={p.name:b.sha(p) for p in sorted((ROOT/"runtime/assets").iterdir()) if p.is_file()}
    manifest=dict(status="building",compiler=identity,flags=flags,sources=sources,test_sources=tests,
                  dense_references=expected,assets=assets,tool_sha256=b.sha(Path(__file__)),
                  pgo=False,csv_tail_fast=False,labels_used=False,version=a.version,scope="optional envelope construction/equivalence, not platform timing")
    def save():b.save(out/"manifest.json",manifest)
    save()
    try:
        manifest["test_compile"]=b.compile_stage([compiler,*testflags,str(test),"-o",str(out/"equivalence"),"-llzma"],out/"test-build.log")
        manifest["estimator_compile"]=b.compile_stage([compiler,*flags,str(b.SOURCE),"-o",str(out/"bin/estimate"),"-llzma"],out/"build.log")
        save()
        result=b.train([str(out/"equivalence"),"-in",str(dense),str(ROOT/"runtime/assets")],out/"test-run.log",180,a.cpu)
        result["scope"]="Label-free candidate-table equivalence and gate/tail audit, not PGO training"
        manifest["audit"]=result
        if result["failure"]:raise RuntimeError(result["failure"])
        manifest["audit_result"]=json.loads((out/"test-run.log").read_text().splitlines()[-1])
        b.require_same_sources(compiler,flags,sources)
        if dependencies(compiler,testflags,test)!=tests:raise RuntimeError("Test dependencies changed")
        manifest["binary_sha256"]=b.sha(out/"bin/estimate")
        manifest["test_binary_sha256"]=b.sha(out/"equivalence")
        manifest["status"]="passed"
        save();print(json.dumps(manifest["audit_result"]))
    except BaseException as e:
        manifest.update(status="failed",error=str(e));save();raise

if __name__=="__main__":main()
