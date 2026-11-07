"""One sanitizer comparison of bounded mapped CSV input with committed W reader."""
import argparse,json,subprocess,sys
from pathlib import Path
import build_pgo as b
from build_envelope_runtime import dependencies

BASELINE='dc7cc55260af1f4816a8f87305817d9329fd696e'

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out-dir',type=Path,required=True)
    p.add_argument('--cpu',type=int,required=True)
    p.add_argument('--execute',action='store_true')
    a=p.parse_args()
    assert sys.platform=='linux'
    out=b.inside(a.out_dir,b.ROOT/'build')
    assert not out.exists()
    record=dict(status='registered',baseline_commit=BASELINE,cpu=a.cpu,
        scope='One correctness/sanitizer run, no model inference or performance ranking',
        production_window_bytes=8<<20,max_mapped_bytes_per_window=(8<<20)+4095,
        max_windows_during_remap=2,old_reader_buffer_retained=True,
        parser_writer_model_unchanged=True,tool_sha256=b.sha(Path(__file__)))
    if not a.execute:print(json.dumps(record));return
    out.mkdir(parents=True);fixtures=out/'fixtures';fixtures.mkdir()
    baseline=subprocess.check_output(['git','show',BASELINE+':src/runtime/csv_io_packed_query.hpp'],cwd=b.ROOT)
    (out/'csv_baseline.hpp').write_bytes(baseline)
    header=b'From,To\n';row=b'SRB_10_20/ZSEA[0],SRB_40_20/ISEA[0]\n'
    # More than one production window; small fixtures cover page/window ends.
    normal=(row*(((8<<20)//len(row))+600))
    (fixtures/'normal.csv').write_bytes(header+normal)
    rows=[row,row[:-1]+b'\r\n',row[:-1]+b',123\n',
          b'SRB_119_355/ZLE[7],SRB_0_0/ILE[0]\n',
          b'SRB_1_2/ZSEA[0]\t,SRB_3_4/ISEA[0],7\n']
    (fixtures/'edge.csv').write_bytes(header+b''.join(rows*700))
    count=(4096-len(header)+len(row))//(len(row)+1)
    while not 0<=4096-len(header)-count*len(row)<=count:count+=1
    crlf=4096-len(header)-count*len(row)
    page=header+row*(count-crlf)+(row[:-1]+b'\r\n')*crlf
    assert len(page)==4096
    (fixtures/'page_end.csv').write_bytes(page)
    (fixtures/'no_newline.csv').write_bytes(header+b''.join(rows*20)+row[:-1])
    (fixtures/'small.csv').write_bytes(header+row[:-1])
    (fixtures/'header_only.csv').write_bytes(header)
    long=row[:-1]+b','+b'1'*200+b'\n'
    (fixtures/'long.csv').write_bytes(header+long)
    (fixtures/'long_after_row.csv').write_bytes(header+row+long)
    capacity=row[:-1]+b','+b'1'*(128-len(row))
    assert len(capacity)==128
    (fixtures/'capacity_no_lf.csv').write_bytes(header+capacity)
    (fixtures/'capacity_after_row_no_lf.csv').write_bytes(header+row+capacity)
    record['fixtures']={f.name:dict(bytes=f.stat().st_size,sha256=b.sha(f)) for f in fixtures.iterdir()}
    compiler,identity=b.compiler_identity('g++');record['compiler']=identity
    source=b.ROOT/'tests/csv_window_mmap_equivalence.cpp'
    flags=['-O1','-std=c++17','-mavx2','-fsanitize=address,undefined','-fno-omit-frame-pointer','-I'+str(out)]
    record['dependencies']=dependencies(compiler,flags,source)
    def save():b.save(out/'manifest.json',record)
    save()
    try:
        command=['taskset','-c',str(a.cpu),compiler,*flags,str(source),'-o',str(out/'audit')]
        record['compile']=b.compile_stage(command,out/'build.log');save()
        record['binary_sha256']=b.sha(out/'audit')
        record['run']=b.train([str(out/'audit'),'-in',str(fixtures)],out/'run.log',300,a.cpu)
        record['run']['scope']='One parser/sanitizer correctness audit; no PGO, model inference, or performance ranking'
        save()
        assert record['run']['failure'] is None,record['run']['failure']
        record['result']=json.loads((out/'run.log').read_text().splitlines()[-1])
        assert record['result']['status']=='passed'
        assert record['dependencies']==dependencies(compiler,flags,source)
        for name,meta in record['fixtures'].items():assert b.sha(fixtures/name)==meta['sha256']
        assert record['tool_sha256']==b.sha(Path(__file__))
        record['status']='passed_correctness_only';save();print(json.dumps(record['result']))
    except BaseException as e:
        record.update(status='failed',error=repr(e));save();raise

if __name__=='__main__':main()
