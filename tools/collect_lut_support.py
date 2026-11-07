"""Collect the fixed U01..05 development population with the validated Q64 collector."""
import argparse
import json
from pathlib import Path
import struct
import sys
import build_pgo as b

ROOT=b.ROOT

def identity(path):
    return dict(path=str(path),bytes=path.stat().st_size,sha256=b.sha(path))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out-dir',type=Path,required=True);p.add_argument('--cpu',type=int,default=4)
    a=p.parse_args();out=b.inside(a.out_dir,ROOT/'build')
    if sys.platform!='linux' or out.exists():p.error('Use Linux and a fresh output directory')
    collector_path=ROOT/'build/experiments/lut-compact-q64-v2/manifest.json'
    collector=json.loads(collector_path.read_text())
    if collector['status']!='passed' or collector['verified_rows']!=3_200_000:
        raise ValueError('Collector contract has not passed')
    binary=collector_path.parent/'estimate'
    if b.sha(binary)!=collector['binary_sha256']:raise ValueError('Collector binary changed')
    if not all(d['raw_query_ids_independently_match_golden'] for d in collector['datasets'].values()):
        raise ValueError('Missing raw query identity checks')
    source=collector_path.parent/'source'
    for name,digest in collector['source_snapshot'].items():
        if b.sha(source/name)!=digest:raise ValueError('Collector source changed: '+name)
    assets=ROOT/'runtime/assets'
    if {f.name:b.sha(f) for f in assets.iterdir() if f.is_file()}!=collector['asset_sha256']:
        raise ValueError('Model assets changed')
    lineage_path=ROOT/'build/samples/U500M.concat.json'
    lineage=json.loads(lineage_path.read_text());inputs=lineage['inputs'][:5]
    if [Path(i['path']).name for i in inputs]!=[f'data_{i:02d}.csv' for i in range(1,6)]:
        raise ValueError('Unexpected development inputs')
    out.mkdir(parents=True)
    report=dict(status='running',collector_manifest=identity(collector_path),
        collector_binary=identity(binary),lineage=identity(lineage_path),inputs=[],
        tool=identity(Path(__file__).resolve()),source_commit='d6c1041',
        scope='U01..05 fixed 50M optimization data, overlaps U500M acceptance; no blind-test claim; no labels enter collector',
        fitting_contract=dict(candidate_count=1,keys=72576,minimum_train_support=128,
            offset_range=[-32,64],train='Original directed-coordinate pair hash modulo10<7; valid nonzero only',
            objective='Exact official tanh of max(0,plus_median+fitted_leaf)+Q64_envelope_delta',
            holdout='Development comparison only, never used for key/offset selection'))
    b.save(out/'manifest.json',report)
    for item in inputs:
        golden=Path(item['path']);name=golden.stem
        if identity(golden)!={k:item[k] for k in ('path','bytes','sha256')} or item['rows']!=10_000_000:
            raise ValueError('Input identity mismatch: '+name)
        predicted=out/(name+'.predicted.csv');compact=out/(name+'.compact.bin')
        command=[str(binary),'--graph',str(assets),'--model',str(assets),'-in',str(golden),
                 '-out',str(predicted),'--diagnostics',str(compact)]
        run=b.train(command,out/(name+'.log'),900,a.cpu)
        run['scope']='Offline compact collection, real output, no PGO update or submission timing'
        if run['failure']:raise ValueError(run['failure'])
        if compact.stat().st_size!=16+28*item['rows'] or int(run['fields']['rows'])!=item['rows']:
            raise ValueError('Collector row count mismatch')
        with compact.open('rb') as f:
            if struct.unpack('<8sII',f.read(16))!=(b'RDLUTC02',7,4):raise ValueError('Compact schema mismatch')
        if b.sha(golden)!=item['sha256'] or b.sha(binary)!=collector['binary_sha256']:
            raise ValueError('Input/collector changed during collection')
        report['inputs'].append(dict(name=name,golden=identity(golden),predicted=identity(predicted),
                                     compact=identity(compact),rows=item['rows'],run=run))
        b.save(out/'manifest.json',report)
        print(json.dumps(dict(input=name,rows=item['rows'],status='collected')),flush=True)
    if identity(collector_path)!=report['collector_manifest']:
        raise ValueError('Collector validation manifest changed')
    if {f.name:b.sha(f) for f in assets.iterdir() if f.is_file()}!=collector['asset_sha256']:
        raise ValueError('Model assets changed during collection')
    report.update(status='passed',rows=sum(i['rows'] for i in report['inputs']),
        query_join_note='Exact raw6u16 fields are present; fitter must independently join all rows before fitting.')
    if report['rows']!=50_000_000:raise ValueError('Incorrect complete development coverage')
    b.save(out/'manifest.json',report)
    print(json.dumps(dict(status='passed',rows=report['rows'],manifest=str(out/'manifest.json'))))

if __name__=='__main__':main()
