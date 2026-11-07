"""Build offline compact diagnostics from the frozen minimal-repo Q64 snapshot.

Production sources, packages and assets remain untouched. Compare all compact
fields with the earlier independent 72-feature matrices and Q64 expected CSVs.
"""
import argparse
import json
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import zipfile
import numpy as np
import build_pgo as b
from diagnose_accuracy import load_matrix
from diagnose_accuracy_calibration import pair_split
from diagnose_accuracy_forest_lut import keys

ROOT=b.ROOT
DTYPE=np.dtype([('key','<u4'),('plus_median','<i4'),('prediction','<i4'),('flags','<u4'),
                ('x1','<u2'),('y1','<u2'),('portid1','<u2'),('x2','<u2'),('y2','<u2'),('portid2','<u2')])

def load_compact(path):
    with Path(path).open('rb') as f:
        if struct.unpack('<8sII',f.read(16))!=(b'RDLUTC02',7,4):
            raise ValueError('Compact header mismatch')
    size=Path(path).stat().st_size-16
    if size%28: raise ValueError('Truncated compact record')
    return np.memmap(path,mode='r',offset=16,dtype=DTYPE,shape=(size//28,))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out-dir',type=Path,required=True);p.add_argument('--cpu',type=int,default=4)
    a=p.parse_args();out=b.inside(a.out_dir,ROOT/'build')
    if sys.platform!='linux' or sys.byteorder!='little' or out.exists():
        p.error('Linux little-endian and fresh build directory required')
    out.mkdir(parents=True)
    archive=ROOT/'build/release-provenance/q64-pgo/manifest-matched-source.zip'
    archive_sha='15941e13766d1ccbd6c6d32df6ac6782aed0a11db68b76d3f60b0f44860d0225'
    if b.sha(archive)!=archive_sha: raise ValueError('Frozen source archive changed')
    pgo=json.loads((ROOT/'build/pgo/endpoint-q64-csv-01/manifest.json').read_text())
    source=out/'source';source.mkdir()
    with zipfile.ZipFile(archive) as z:
        for name,digest in pgo['dependencies'].items():
            target=(source/name).resolve()
            if not target.is_relative_to(source): raise ValueError('Unsafe source path')
            target.parent.mkdir(parents=True,exist_ok=True)
            target.write_bytes(z.read(name))
            if b.sha(target)!=digest: raise ValueError('Frozen dependency mismatch: '+name)
    writer=ROOT/'tools/diagnose_lut_compact.hpp'
    substitute=source/'tools/diagnose_accuracy.hpp';substitute.parent.mkdir(exist_ok=True)
    shutil.copyfile(writer,substitute)
    snapshot={str(f.relative_to(source)):b.sha(f) for f in source.rglob('*') if f.is_file()}
    binary=out/'estimate'
    flags=['-DACCURACY_DIAGNOSTICS','-DRING_FOREST_LUT_DIRECT','-DRING_NO_SOURCE_WORDS',
           '-DRING_NO_SHIFT_PREFETCH','-DRING_ENDPOINT_ENVELOPE','-DRING_ENDPOINT_ENVELOPE_Q64',
           '-DCSV_IO_TWO_COLUMN_FAST']
    command=['g++','-O3','-std=c++17','-mavx2','-mtune=alderlake','-static','-s',*flags,
             str(source/'src/ring/estimate.cpp'),'-o',str(binary),'-llzma']
    build=b.compile_stage(command,out/'compile.log')
    assets={f.name:b.sha(f) for f in sorted((ROOT/'runtime/assets').iterdir()) if f.is_file()}
    if assets!=pgo['asset_sha256']: raise ValueError('Assets differ from Q64')
    expected_path=ROOT/'build/experiments/endpoint-envelope-v3-64-q2clip127/expected-production-v1/manifest.json'
    if b.sha(expected_path)!='04fda6648ba133d8c518f8c6d0cefe649cfcd180740f46092b5ba22352c79bf0':
        raise ValueError('Q64 expected manifest changed')
    expected=json.loads(expected_path.read_text())
    report=dict(status='running',source_commit=pgo['source_commit'] if 'source_commit' in pgo else 'd6c1041',
        source_archive_sha256=archive_sha,source_snapshot=snapshot,writer_sha256=b.sha(writer),
        binary_sha256=b.sha(binary),build=build,compiler=subprocess.check_output(['g++','--version'],text=True).splitlines()[0],
        asset_sha256=assets,tool_sha256=b.sha(Path(__file__)),datasets={},
        record_layout='16-byte header; 28B/row: key:u32,plus_median:i32,prediction:i32,flags:u32,x1/y1/portid1/x2/y2/portid2:u16; little-endian',
        flags='bit0 valid, bit1 zero, bit2 TRAIN coordinate-pair hash; all other bits zero',
        scope='Offline diagnostics, no labels in collector; frozen Q64 model, not PGO training or submission timing')
    b.save(out/'manifest.json',report)
    arch=(source/'src/architecture/arch_data.hpp').read_text()
    names=re.findall(r'"([^"]+)"',re.search(r'\bnames\[\]\s*=\s*\{(.*?)\};',arch,re.S).group(1))
    if len(names)!=496 or len(set(names))!=496: raise ValueError('Raw port name map mismatch')
    port_ids={name:i for i,name in enumerate(names)}
    pin=re.compile(r'SRB_(\d+)_(\d+)/(.+)')
    def query_ids(line):
        fields=line.rstrip('\r\n').split(',')
        if len(fields)!=3: raise ValueError('Golden field count')
        result=[]
        for endpoint in fields[:2]:
            m=pin.fullmatch(endpoint)
            if not m or m[3] not in port_ids: raise ValueError('Golden endpoint syntax or raw port')
            result.extend((int(m[1]),int(m[2]),port_ids[m[3]]))
        return result
    datasets=[('uniform01-1m','uniform01_1m'),('mechanism-balanced1m','mechanism-balanced1m'),
              ('coordinate-balanced1m','coordinate-balanced1m'),('family62-full200k','mechanism63')]
    for name,old_name in datasets:
        spec=expected['datasets'][name];gold=Path(spec['golden']['path'])
        if b.sha(gold)!=spec['golden']['sha256']: raise ValueError('Input changed')
        predicted=out/(name+'.csv');compact=out/(name+'.compact.bin')
        cmd=[str(binary),'--graph',str(ROOT/'runtime/assets'),'--model',str(ROOT/'runtime/assets'),
             '-in',str(gold),'-out',str(predicted),'--diagnostics',str(compact)]
        run=b.train(cmd,out/(name+'.log'),300,a.cpu)
        run['scope']='Offline compact collection with real CSV output, not PGO training or a performance benchmark'
        if run['failure']: raise ValueError(run['failure'])
        if b.sha(predicted)!=spec['expected']['sha256']: raise ValueError('Q64 output mismatch: '+name)
        old_path=ROOT/'build/experiments/accuracy'/(old_name+'.diag.bin')
        old=load_matrix(old_path);actual=load_compact(compact)
        if len(actual)!=len(old) or len(actual)!=spec['rows']: raise ValueError('Row count mismatch')
        if not np.array_equal(actual['key'],keys(old)): raise ValueError('Independent key mismatch')
        if not np.array_equal(actual['plus_median'],old[:,0]): raise ValueError('Pre-clamp baseline mismatch')
        expected_flags=old[:,67].astype(np.uint32)+(old[:,68].astype(np.uint32)<<1)+(pair_split(old).astype(np.uint32)<<2)
        if not np.array_equal(actual['flags'],expected_flags): raise ValueError('Pair split or gates mismatch')
        with predicted.open() as f:
            if next(f).strip()!='From,To,delay': raise ValueError('Prediction header')
            y=np.fromiter((int(line.rsplit(',',1)[1]) for line in f),dtype=np.int32)
        if not np.array_equal(actual['prediction'],y): raise ValueError('Compact prediction mismatch')
        with gold.open() as f:
            if next(f).strip()!='From,To,delay': raise ValueError('Golden header')
            raw=np.array([query_ids(line) for line in f],dtype=np.uint16)
        for column,field in enumerate(('x1','y1','portid1','x2','y2','portid2')):
            if not np.array_equal(actual[field],raw[:,column]): raise ValueError('Raw query identity mismatch: '+field)
        if b.sha(gold)!=spec['golden']['sha256']: raise ValueError('Input changed during collection')
        report['datasets'][name]=dict(rows=len(actual),run=run,golden=spec['golden'],
            compact=dict(path=str(compact),sha256=b.sha(compact),bytes=compact.stat().st_size),
            output_sha256=b.sha(predicted),independent_matrix_sha256=b.sha(old_path),
            key_base_flags_prediction_all_rows_match=True,raw_query_ids_independently_match_golden=True)
        b.save(out/'manifest.json',report)
        print(json.dumps(dict(dataset=name,rows=len(actual),all_fields_verified=True)),flush=True)
    if snapshot!={str(f.relative_to(source)):b.sha(f) for f in source.rglob('*') if f.is_file()}:
        raise ValueError('Source changed')
    if b.sha(writer)!=report['writer_sha256'] or b.sha(binary)!=report['binary_sha256']:
        raise ValueError('Collector identity changed')
    if assets!={f.name:b.sha(f) for f in sorted((ROOT/'runtime/assets').iterdir()) if f.is_file()}:
        raise ValueError('Assets changed')
    report.update(status='passed',verified_rows=sum(x['rows'] for x in report['datasets'].values()))
    b.save(out/'manifest.json',report)
    print(json.dumps(dict(status='passed',manifest=str(out/'manifest.json'),verified_rows=report['verified_rows'])))

if __name__=='__main__':main()
