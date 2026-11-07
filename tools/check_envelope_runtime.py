"""Bind runtime CSV to v2 diagnostic baseline plus independently exported delta."""
import argparse,array,ast,csv,hashlib,json,struct,sys,zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--dataset',choices=['uniform','family0'],required=True)
    p.add_argument('--output',type=Path,required=True);p.add_argument('--report',type=Path,required=True);a=p.parse_args()
    base=ROOT/'build/experiments/endpoint-envelope-v2/eval';protocol=base/'protocol.json'
    spec=json.loads(protocol.read_text())['datasets'][a.dataset]
    gold=Path(spec['gold']);detail=Path(spec['details']);binding=Path(spec['existing_prediction_crosscheck_summary'])
    assert sha(gold)==spec['gold_sha256'] and sha(detail)==spec['details_sha256']
    assert sha(binding)==spec['crosscheck_summary_sha256']
    # Original v2 protocol predates the strict uniform crosscheck. Preserve its
    # hash binding and additionally require the later independently bound audit.
    if a.dataset=='uniform':binding=ROOT/'build/experiments/accuracy/uniform01_1m.crosschecked.summary.json'
    checked=json.loads(binding.read_text())
    assert checked['golden_sha256']==spec['gold_sha256'] and checked['details_sha256']==spec['details_sha256']
    assert checked['prediction_crosscheck']['all_queries_and_diagnostic_predictions_match']
    delta_path=base/(a.dataset+'.deltas.npz')
    with zipfile.ZipFile(delta_path) as z:
        with z.open('max_both_fee.npy') as f:
            assert f.read(6)==b'\x93NUMPY';version=f.read(2)
            n=struct.unpack('<H' if version[0]==1 else '<I',f.read(2 if version[0]==1 else 4))[0]
            header=ast.literal_eval(f.read(n).decode());assert header['descr']=='<i4' and not header['fortran_order']
            deltas=array.array('i');deltas.frombytes(f.read())
    if sys.byteorder!='little':deltas.byteswap()
    assert len(deltas)==header['shape'][0]
    changed=harmed=outside=invalid=zero=0;witnesses={};rows=0
    with detail.open('rb') as df,gold.open(newline='') as gf,a.output.open(newline='') as pf:
        magic,cols,size=struct.unpack('<8sII',df.read(16));assert magic==b'RDDIAG01' and cols>=69 and size==4
        gr=csv.reader(gf);pr=csv.reader(pf);assert next(gr)==next(pr)==['From','To','delay']
        for index,(g,r) in enumerate(zip(gr,pr,strict=True)):
            row=df.read(cols*4);assert len(row)==cols*4
            x=struct.unpack('<'+str(cols)+'f',row);old=int(x[64]);delta=deltas[index];new=int(r[2]);truth=int(g[2])
            assert g[:2]==r[:2] and new==old+delta,(index,old,delta,new)
            gate=bool(x[67]) and not x[68] and abs(x[10])<=1 and abs(x[11])<=1 and bool(x[10] or x[11]) and x[21]==0 and x[20]==0 and x[51]==0 and x[52]==0
            assert gate or delta==0
            if not gate:outside+=1;assert new==old
            changed+=delta!=0;harmed+=abs(new-truth)>abs(old-truth);invalid+=not x[67];zero+=bool(x[68])
            if index+1 in (125001,130653):witnesses[str(index+1)]=dict(old=old,delta=delta,new=new,gold=truth)
            rows+=1
        assert not df.read(1) and rows==len(deltas)
    report=dict(passed=True,dataset=a.dataset,rows=rows,changed=changed,harmed=harmed,gate_outside_unchanged=outside,
                invalid_unchanged=invalid,same_pin_unchanged=zero,witnesses=witnesses,output_sha256=sha(a.output),
                delta_sha256=sha(delta_path),protocol_sha256=sha(protocol),diagnostic_sha256=sha(detail),crosscheck_sha256=sha(binding),
                golden_sha256=sha(gold),tool_sha256=sha(Path(__file__)),comparison='every CSV query and final integer == crosschecked diagnostic final + v2 max_both_fee')
    with a.report.open('x') as f:json.dump(report,f,indent=2);f.write('\n')
    print(json.dumps(report))
if __name__=='__main__':main()
