"""Fit one fixed 72576-key LUT using frozen Q64 compact-v2 diagnostics.

Training is exactly U01..05 (50M), eligible TRAIN coordinate-pair rows only.
No holdout selection, feature changes or production writes. --self-test runs
small synthetic fixtures, not the 50M corpus. Coordinate execution with root.
"""
import argparse
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
KEYS, LOW, HIGH, SUPPORT = 72576, -32, 64, 128
LUT_SHA = '429a67a5c44e66ab08e5029f074cb78aed4c29923348b18d72b560412598574f'
ARCH_SHA = '65c8be05169d2270317293d60c7da4f556b4e63bf803ef56237363f4559abd58'
ARCHIVE_SHA = '15941e13766d1ccbd6c6d32df6ac6782aed0a11db68b76d3f60b0f44860d0225'
EXPECTED = {'uniform01-1m': 1000000, 'mechanism-balanced1m': 1000000,
            'coordinate-balanced1m': 1000000, 'family62-full200k': 200000}
COUNTERS = ('improved_absolute_error', 'harmed_absolute_error', 'equal_absolute_error',
            'official_score_improved', 'official_score_harmed', 'official_score_equal',
            'original_exact_harmed', 'new_overestimate', 'prediction_lowered',
            'prediction_raised', 'prediction_unchanged')


def require(ok, why):
    if not ok:
        raise ValueError(why)


def local(path):
    text = str(path).replace('\\', '/')
    if sys.platform == 'linux' and re.match(r'^[A-Za-z]:/', text):
        text = '/mnt/' + text[0].lower() + text[2:]
    p = Path(text)
    if not p.is_absolute():
        p = ROOT / p
    require(not p.is_symlink(), 'Symlink input/output refused: ' + str(p))
    p = p.resolve()
    require(p.is_relative_to(ROOT), 'Path outside minimal workspace: ' + str(p))
    return p


def stat_tuple(path):
    s = path.stat()
    return s.st_size, s.st_mtime_ns, s.st_ctime_ns


def identity(path):
    path = local(path)
    before = stat_tuple(path)
    with path.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    require(before == stat_tuple(path), 'File changed while hashing: ' + str(path))
    return dict(path=str(path), bytes=before[0], sha256=digest,
                stat=dict(size=before[0], mtime_ns=before[1], ctime_ns=before[2]))


def same_content(actual, expected):
    return actual['sha256'] == expected['sha256'] and actual['bytes'] == expected['bytes']


def checked(expected, cache):
    path = local(expected['path'])
    if path not in cache:
        cache[path] = identity(path)
    result = cache[path]
    require(same_content(result, expected), 'Input identity differs: ' + str(path))
    return result


def read_json(path, cache):
    path = local(path)
    info = identity(path)
    raw = path.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == info['sha256'] and stat_tuple(path) ==
            tuple(info['stat'][k] for k in ('size', 'mtime_ns', 'ctime_ns')), 'JSON changed while reading')
    cache[path] = info
    return json.loads(raw.decode('utf-8-sig'))


def save(path, data):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False, allow_nan=False) + '\n', encoding='utf-8')


def parse_static(table_path, arch_path):
    table = table_path.read_text()
    match = re.search(r'\bTABLE\[TABLE_SIZE\+3\]\s*=\s*\{(.*?)\};', table, re.S)
    require(match is not None, 'Old LUT definition missing')
    old = [int(x) for x in re.findall(r'-?\d+', match.group(1))]
    require(len(old) == KEYS + 3 and old[-3:] == [0, 0, 0] and min(old) >= -128 and max(old) <= 127, 'Old LUT layout/guard')
    source = arch_path.read_text()
    match = re.search(r'\bnames\[\]\s*=\s*\{(.*?)\};', source, re.S)
    require(match is not None, 'Raw port names missing')
    names = re.findall(r'"([^"\\]+)"', match.group(1))
    require(len(names) == len(set(names)) == 496, 'Raw port names contract')
    return old[:KEYS], names


def compile_tool(out, cpu):
    source = identity(ROOT / 'tools/fit_lut_support.cpp')
    binary = out / 'fit-lut-support'
    command = ['taskset', '-c', str(cpu), 'nice', '-n', '15', 'g++', '-O3', '-std=c++17',
               '-fno-fast-math', '-ffp-contract=off', str(ROOT / 'tools/fit_lut_support.cpp'), '-o', str(binary)]
    with (out / 'compile.log').open('x') as log:
        p = subprocess.run(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
    require(p.returncode == 0, 'Compilation failed; see compile.log')
    require(identity(ROOT / 'tools/fit_lut_support.cpp') == source, 'Fitter source changed during compilation')
    return dict(source=source, binary=identity(binary), command=command,
                compiler=subprocess.check_output(['g++', '--version'], text=True).splitlines()[0])


def write_config(out, datasets, old, names):
    (out / 'old_lut.i8').write_bytes(struct.pack(f'{KEYS}b', *old))
    (out / 'raw_names.txt').write_text('\n'.join(names) + '\n', encoding='ascii')
    with (out / 'inputs.tsv').open('x', newline='') as stream:
        writer = csv.writer(stream, delimiter='\t', lineterminator='\n')
        writer.writerow(['role', 'name', 'rows', 'golden', 'predicted', 'compact'])
        for item in datasets:
            paths = [str(local(item[k]['path'])) for k in ('golden', 'predicted', 'compact')]
            require(all('\t' not in x and '\n' not in x and '"' not in x for x in paths), 'Unsupported path characters')
            writer.writerow([item['role'], item['name'], item['rows'], *paths])


def execute_tool(out, binary, cpu):
    command = ['taskset', '-c', str(cpu), 'nice', '-n', '15', str(binary),
               str(out / 'inputs.tsv'), str(out / 'old_lut.i8'), str(out / 'raw_names.txt'), str(out)]
    start = time.monotonic()
    with (out / 'run.log').open('x') as log:
        process = subprocess.Popen(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        for line in process.stdout:
            log.write(line)
            log.flush()
            print(line, end='', flush=True)
        code = process.wait()
    require(code == 0, f'Offline fit/evaluation failed ({code}); see run.log')
    return dict(command=command, returncode=code, wall_s=time.monotonic() - start,
                scope='Offline fitting plus strict streaming evaluation; not estimator or platform timing')


def validate_results(results, datasets):
    require(results['status'] == 'passed' and results['key_count'] == KEYS and
            results['minimum_support'] == SUPPORT and results['offset_range'] == [LOW, HIGH], 'Fitter output contract')
    require(set(results['datasets']) == {x['name'] for x in datasets}, 'Missing result dataset')
    for item in datasets + [dict(name='fit_population', rows=sum(d['rows'] for d in datasets if d['role'] == 'fit'))]:
        splits = results[item['name']] if item['name'] == 'fit_population' else results['datasets'][item['name']]
        require(splits['all']['rows'] == item['rows'], 'Scored rows mismatch')
        require(splits['train']['rows'] + splits['holdout']['rows'] == item['rows'], 'Split rows mismatch')
        for group in splits.values():
            n = group['rows']
            require(group['eligible_rows'] <= n, 'Invalid eligible count')
            for metric in ('reference', 'candidate'):
                s = group[metric]
                require(s['rows'] == n and s['exact'] + s['under'] + s['over'] == n, 'Score partition mismatch')
                require(math.isfinite(s['accuracy']) and abs(s['accuracy'] - (100*s['score_sum']/n if n else 0)) < 1e-8, 'Invalid accuracy')
            for keys in (COUNTERS[:3], COUNTERS[3:6], COUNTERS[8:]):
                require(sum(group[k] for k in keys) == n, 'Comparison count partition mismatch')
            require(abs(group['accuracy_delta'] - group['candidate']['accuracy'] + group['reference']['accuracy']) < 1e-8, 'Comparison score delta mismatch')
        require(all(splits['all'][k] == splits['train'][k] + splits['holdout'][k] for k in COUNTERS), 'Split comparison sum mismatch')


def fit(args):
    out = local(args.out_dir)
    require(not out.exists() and out.is_relative_to(ROOT / 'build'), 'Fresh output directory under build required')
    out.mkdir(parents=True)
    cache = {}
    report = dict(status='preparing', tool=identity(Path(__file__)), protocol=dict(
        keys=KEYS, features='unchanged fixed original mixed-radix keys', minimum_train_support=SUPPORT,
        offset_range=[LOW, HIGH], choices=97, accumulator='double per key/offset; no fast-math',
        objective='maximize sum of exact double official points on eligible TRAIN: gold>0 ? 1-tanh(4*abs(actual-gold)/gold) : actual==0',
        actual_prediction='max(0,plus_median+old_leaf+offset)+envelopeDelta',
        envelope_delta='stored_frozen_Q64_prediction-max(0,plus_median+old_leaf)',
        gate='valid && !zero; inactive/zero predictions unchanged; support counts only eligible TRAIN',
        tie='exact accumulator equality: zero first, then (abs(offset),offset); no epsilon',
        split='original directed normalized coordinate-pair SplitMix64 modulo10<7; compact bit2',
        selection='one fixed candidate; no holdout filtering, key removal, extra weights or parameter search',
        exposure='U/C/M may be optimized by user authorization; TRAIN/holdout are development partitions, not independent acceptance',
        query_join='strict golden/predicted raw From/To and compact-v2 six raw u16 IDs plus prediction/row/header checks',
        production='does not alter production tables; fitted table is not equivalent to original forest',
        axis56='not part of frozen Q64 delta; combining later requires fixed-table joint regression'))
    save(out / 'manifest.json', report)
    try:
        training = read_json(args.training_manifest, cache)
        collector_path = local(args.collector_manifest)
        collector = read_json(collector_path, cache)
        require(training['status'] == collector['status'] == 'passed', 'Collection not complete')
        require(same_content(cache[collector_path], training['collector_manifest']), 'Training collector identity mismatch')
        require(collector['source_archive_sha256'] == ARCHIVE_SHA and collector['verified_rows'] == 3200000,
                'Collector not frozen Q64 with complete independent 3.2M checks')
        snapshot = collector['source_snapshot']
        # Bind the actual collector and all frozen source bytes, not just a
        # narrative commit name or a table copied from today's working tree.
        collector_binary=identity(collector_path.parent/'estimate')
        require(collector_binary['sha256']==collector['binary_sha256'],'Collector binary changed')
        cache[local(collector_binary['path'])]=collector_binary
        require(same_content(collector_binary,training['collector_binary']), 'Training used a different collector binary')
        assets=ROOT/'runtime/assets'
        for name,digest in collector['asset_sha256'].items():
            info=identity(assets/name)
            require(info['sha256']==digest,'Frozen collector asset changed: '+name)
            cache[local(info['path'])]=info
        for relative,digest in snapshot.items():
            info=identity(collector_path.parent/'source'/relative)
            require(info['sha256']==digest,'Frozen collector source changed: '+relative)
            cache[local(info['path'])]=info
        table_name, arch_name = 'src/components/forest/forest_lut_table.hpp', 'src/architecture/arch_data.hpp'
        require(snapshot[table_name] == LUT_SHA and snapshot[arch_name] == ARCH_SHA, 'Original LUT/architecture identity changed')
        table_path, arch_path = collector_path.parent/'source'/table_name, collector_path.parent/'source'/arch_name
        require(identity(table_path)['sha256'] == LUT_SHA and identity(arch_path)['sha256'] == ARCH_SHA, 'Frozen source changed')
        cache[table_path], cache[arch_path] = identity(table_path), identity(arch_path)
        old, names = parse_static(table_path, arch_path)
        train = training['inputs']
        require(len(train) == 5 and [Path(x['golden']['path']).name for x in train] == [f'data_{i:02d}.csv' for i in range(1, 6)] and
                all(x['rows'] == 10000000 for x in train), 'Training must be exactly U01..05, 50M rows')
        lineage=read_json(training['lineage']['path'],cache)
        require(same_content(cache[local(training['lineage']['path'])],training['lineage']) and
                lineage['role']=='user-designated-final-comprehensive-acceptance' and len(lineage['inputs'])==50,
                'Unbound U500M lineage')
        require(all(same_content(item['golden'],shard) and local(item['golden']['path'])==local(shard['path']) and
                    item['rows']==shard['rows'] for item,shard in zip(train,lineage['inputs'][:5])),
                'Training shards differ from U500M first five')
        datasets = [dict(x, role='fit') for x in train]
        require(set(collector['datasets']) == set(EXPECTED), 'Independent diagnostic set mismatch')
        for name, count in EXPECTED.items():
            d = collector['datasets'][name]
            require(d['rows'] == count and d['key_base_flags_prediction_all_rows_match'] is True and
                    d.get('raw_query_ids_independently_match_golden') is True, 'Collector independent v2 check missing')
            predicted = d.get('predicted')
            if predicted is None:
                command = d['run']['command']
                path = command[command.index('-out') + 1]
                predicted = dict(path=path, sha256=d['output_sha256'], bytes=local(path).stat().st_size)
            datasets.append(dict(name=name, role='eval', rows=count, golden=d['golden'], predicted=predicted, compact=d['compact']))
        for item in datasets:
            for key in ('golden', 'predicted', 'compact'):
                item[key] = checked(item[key], cache)
            require(item['compact']['bytes'] == 16 + 28 * item['rows'], 'Compact-v2 byte count mismatch')
            with local(item['compact']['path']).open('rb') as stream:
                require(struct.unpack('<8sII', stream.read(16)) == (b'RDLUTC02', 7, 4), 'Only compact-v2 may train')
            run=item['run'] if item['role']=='fit' else collector['datasets'][item['name']]['run']
            expected_command=[str(collector_path.parent/'estimate'),'--graph',str(assets),'--model',str(assets),
                              '-in',item['golden']['path'],'-out',item['predicted']['path'],'--diagnostics',item['compact']['path']]
            require(run['returncode']==0 and run['failure'] is None and run['command']==expected_command,
                    'Collection did not execute the bound frozen binary/files: '+item['name'])
        report.update(status='building', inputs=datasets, source_identities=[cache[table_path], cache[arch_path]],
                      training_manifest=cache[local(args.training_manifest)], collector_manifest=cache[collector_path])
        save(out / 'manifest.json', report)
        build = compile_tool(out, args.cpu)
        report['build'] = build
        write_config(out, datasets, old, names)
        report.update(status='running', configuration=[identity(out/x) for x in ('inputs.tsv', 'old_lut.i8', 'raw_names.txt')])
        save(out / 'manifest.json', report)
        report['run'] = execute_tool(out, local(build['binary']['path']), args.cpu)
        results = json.loads((out / 'results.json').read_text())
        validate_results(results, datasets)
        offsets = struct.unpack(f'{KEYS}b', (out/'offsets.i8').read_bytes())
        fitted = struct.unpack(f'{KEYS}b', (out/'fitted_lut.i8').read_bytes())
        require(all(LOW <= d <= HIGH and v == b+d for b,d,v in zip(old,offsets,fitted)), 'Persisted LUT differs from offset contract')
        header = ['#pragma once', '#include <cstdint>', '// Offline candidate; not equivalent to the original forest.',
                  '// Original LUT SHA256: '+LUT_SHA, 'namespace fitted_lut_support {',
                  'inline constexpr int TABLE_SIZE=72576;', 'alignas(64) inline constexpr int8_t TABLE[TABLE_SIZE+3] = {']
        values = list(fitted)+[0,0,0]
        header += [','.join(map(str,values[i:i+32]))+',' for i in range(0,len(values),32)]
        header += ['};', '}']
        (out/'fitted_lut_support.hpp').write_text('\n'.join(header)+'\n',encoding='ascii')
        # Rehash every source/data identity after BOTH passes; stat includes ctime,
        # so a byte-restored edit cannot silently reuse an earlier identity.
        for path, before in cache.items():
            require(identity(path) == before, 'Input changed during fit/evaluation: '+str(path))
        require(identity(Path(__file__)) == report['tool'] and identity(ROOT/'tools/fit_lut_support.cpp') == build['source'] and
                identity(build['binary']['path']) == build['binary'], 'Fitter tool/binary changed')
        report.update(status='passed', all_sources_unchanged=True, outputs={name:identity(out/name) for name in
                      ('results.json','table.csv','offsets.i8','fitted_lut.i8','fitted_lut_support.hpp')},
                      fit_population=results['fit_population'], supported_keys=results['supported_keys'], nonzero_keys=results['nonzero_keys'])
        save(out/'manifest.json',report)
        print(json.dumps(dict(status='passed',manifest=str(out/'manifest.json'),nonzero_keys=results['nonzero_keys'])))
    except BaseException as error:
        report.update(status='failed', error=f'{type(error).__name__}: {error}')
        save(out/'manifest.json',report)
        raise


def self_test(args):
    # NumPy computes candidate predictions/objectives independently of C++.
    import numpy as np
    out=local(args.out_dir)
    require(not out.exists() and out.is_relative_to(ROOT/'build'), 'Fresh build self-test directory required')
    out.mkdir(parents=True)
    old,names=parse_static(ROOT/'src/components/forest/forest_lut_table.hpp',ROOT/'src/architecture/arch_data.hpp')
    build=compile_tool(out,args.cpu); records=[]
    # (key, unclamped raw, envelope delta, gold, flags, repetitions).
    specifications=[(0,-4,0,1,5,128),(0,-4,0,8,1,11),
        (1,5,0,0,5,128),(2,1000,0,1,5,128),
        (3,5,10,20,5,128),(4,10,0,12,5,127),
        (5,10,0,0,4,128),(6,10,0,0,7,128),
        (7,20,3,23,5,128),(8,5,0,6,5,64),(8,5,0,4,5,64),
        (9,10,0,14,5,128),(9,10,0,1,1,128)]
    for key,raw,env,gold,flags,n in specifications:
        for _ in range(n):records.append((key,raw-old[key],max(0,raw)+env,flags,gold))
    data=out/'fixture';data.mkdir()
    def dataset(name, rows_data, role='fit'):
        g=data/(name+'.gold.csv');p=data/(name+'.pred.csv');c=data/(name+'.compact.bin')
        with g.open('x') as gf,p.open('x') as pf,c.open('xb') as cf:
            gf.write('From,To,delay\n');pf.write('From,To,delay\n');cf.write(struct.pack('<8sII',b'RDLUTC02',7,4))
            for i,(key,plus,pred,flags,gold) in enumerate(rows_data):
                raw=(i%120,(i//120)%550,i%496,(i*7)%120,(i*3)%550,(i+37)%496)
                query=f'SRB_{raw[0]}_{raw[1]}/{names[raw[2]]},SRB_{raw[3]}_{raw[4]}/{names[raw[5]]}'
                gf.write(query+','+str(gold)+'\n');pf.write(query+','+str(pred)+'\n')
                cf.write(struct.pack('<IiiI6H',key,plus,pred,flags,*raw))
        return dict(role=role,name=name,rows=len(rows_data),golden=identity(g),predicted=identity(p),compact=identity(c))
    d=dataset('fixture',records);write_config(out,[d],old,names);execute_tool(out,local(build['binary']['path']),args.cpu)
    result=json.loads((out/'results.json').read_text());validate_results(result,[d])
    k,plus,previous,flags,gold=np.array(records,dtype=np.int64).T
    raw=plus+np.array(old,dtype=np.int64)[k];env=previous-np.maximum(0,raw)
    active=(flags&1!=0)&(flags&2==0);train=flags&4!=0
    candidates=np.arange(LOW,HIGH+1,dtype=np.int64)
    all_predictions=np.maximum(0,raw[:,None]+candidates)+env[:,None]
    with np.errstate(divide='ignore',invalid='ignore'):
        all_points=np.where(gold[:,None]>0,1-np.tanh(4*np.abs(all_predictions-gold[:,None])/np.maximum(gold[:,None],1)),all_predictions==0)
    order=sorted(range(LOW,HIGH+1),key=lambda x:(abs(x),x))
    expected=np.zeros(KEYS,np.int8)
    for key in np.unique(k):
        mask=(k==key)&active&train
        if mask.sum()<SUPPORT:continue
        totals=np.zeros(97,np.float64)
        # Explicit row-ordered double accumulation matches the declared objective,
        # while predictions and tanh above are independent vectorized calculations.
        for row in all_points[mask]:totals+=row
        best=totals[-LOW]
        for off in order:
            if totals[off-LOW]>best:best=totals[off-LOW];expected[key]=off
    actual=np.fromfile(out/'offsets.i8',dtype=np.int8)
    require(np.array_equal(actual,expected),'C++ offsets differ from NumPy brute force')
    require(actual[0]==5 and actual[1]==-5 and actual[2]==0 and actual[3]==5 and actual[4]==0 and actual[5]==actual[6]==0 and actual[9]==4,'Fixture clamp/gold0/saturation/support/invalid/tie behavior')
    pred=np.where(active,np.maximum(0,raw+actual[k])+env,previous)
    metrics=result['datasets']['fixture']['all'];ea=np.abs(previous-gold);eb=np.abs(pred-gold)
    require(metrics['improved_absolute_error']==int((eb<ea).sum()) and metrics['harmed_absolute_error']==int((eb>ea).sum()),'Absolute-error counts differ')
    require(result['datasets']['fixture']['holdout']['harmed_absolute_error']==128,'Holdout must remain reported, not prune key9')
    require(result['datasets']['fixture']['holdout']['official_score_harmed']==0 and
            result['datasets']['fixture']['holdout']['official_score_equal']==128,'Saturated tanh ties must not erase absolute-error harms')
    for label,mask in [('all',np.ones(len(k),bool)),('train',train),('holdout',~train)]:
        y,a,b=gold[mask],previous[mask],pred[mask]
        ap=np.where(y>0,1-np.tanh(4*np.abs(a-y)/np.maximum(y,1)),a==0)
        bp=np.where(y>0,1-np.tanh(4*np.abs(b-y)/np.maximum(y,1)),b==0)
        tests=dict(improved_absolute_error=np.abs(b-y)<np.abs(a-y),harmed_absolute_error=np.abs(b-y)>np.abs(a-y),
                   equal_absolute_error=np.abs(b-y)==np.abs(a-y),official_score_improved=bp>ap,official_score_harmed=bp<ap,
                   official_score_equal=bp==ap,original_exact_harmed=(a==y)&(b!=y),new_overestimate=(a<=y)&(b>y),
                   prediction_lowered=b<a,prediction_raised=b>a,prediction_unchanged=b==a)
        m=result['datasets']['fixture'][label]
        require(all(m[name]==int(values.sum()) for name,values in tests.items()),'NumPy comparison counters differ: '+label)
        require(abs(m['candidate']['score_sum']-float(bp.sum()))<1e-10 and
                abs(m['reference']['score_sum']-float(ap.sum()))<1e-10,'NumPy official score differs: '+label)
    checks=['NumPy brute force all97 offsets','unclamped raw formula','gold0 convention','tanh saturation tie0',
            'support127 rejected/support128 accepted','invalid and zero unchanged','envelope added after clamp',
            'holdout harm reported without key removal','absolute error separate from official score']
    # Direct invocation errors do not get trusted by the wrapper; all mutations
    # below are copies in a fresh small fixture directory, never real evidence.
    def rejection(label,mutate):
        case=out/label;case.mkdir();spec=dataset(label,records[:3]);mutate(spec)
        write_config(case,[spec],old,names)
        command=[str(local(build['binary']['path'])),str(case/'inputs.tsv'),str(case/'old_lut.i8'),str(case/'raw_names.txt'),str(case)]
        p=subprocess.run(command,capture_output=True,text=True)
        require(p.returncode!=0,'Malformed fixture accepted: '+label)
        checks.append(label+' rejected')
    def alter_compact(spec,fn):
        path=local(spec['compact']['path']);raw=bytearray(path.read_bytes());fn(raw);path.write_bytes(raw)
    rejection('compact_query_order',lambda s:alter_compact(s,lambda b:b.__setitem__(slice(16+16,16+18),struct.pack('<H',119))))
    rejection('compact_prediction',lambda s:alter_compact(s,lambda b:b.__setitem__(slice(24,28),struct.pack('<i',99))))
    rejection('compact_v1',lambda s:alter_compact(s,lambda b:b.__setitem__(slice(0,8),b'RDLUTC01')))
    rejection('compact_key_range',lambda s:alter_compact(s,lambda b:b.__setitem__(slice(16,20),struct.pack('<I',KEYS))))
    rejection('compact_unknown_flags',lambda s:alter_compact(s,lambda b:b.__setitem__(slice(28,32),struct.pack('<I',8))))
    rejection('compact_truncated',lambda s:local(s['compact']['path']).write_bytes(local(s['compact']['path']).read_bytes()[:-1]))
    rejection('compact_extra',lambda s:local(s['compact']['path']).write_bytes(local(s['compact']['path']).read_bytes()+b'x'))
    rejection('predicted_missing',lambda s:local(s['predicted']['path']).write_text('\n'.join(local(s['predicted']['path']).read_text().splitlines()[:-1])+'\n'))
    rejection('predicted_query_order',lambda s:local(s['predicted']['path']).write_text(local(s['predicted']['path']).read_text().replace('SRB_0_0/','SRB_1_0/',1)))
    rejection('negative_delay',lambda s:local(s['golden']['path']).write_text(local(s['golden']['path']).read_text().replace(',1\n',',-1\n',1)))
    rejection('wrong_csv_header',lambda s:local(s['golden']['path']).write_text(local(s['golden']['path']).read_text().replace('From,To,delay','From,To,Delay',1)))
    changed=data/'identity.txt';changed.write_text('a');before=identity(changed);changed.write_text('b')
    try:checked(before,{})
    except ValueError:checks.append('changed source identity rejected')
    else:raise AssertionError('Changed source accepted')
    summary=dict(status='passed',scope='Small synthetic fixtures only, no estimator/large corpus',build=build,checks=checks,
                 fixture_rows=len(records),outputs={x:identity(out/x) for x in ('results.json','table.csv','offsets.i8','fitted_lut.i8')})
    save(out/'selftest.json',summary);print(json.dumps(dict(status='passed',selftest=str(out/'selftest.json'),checks=len(checks))))


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--training-manifest',type=Path,default=ROOT/'build/experiments/lut-compact-U50M-v1/manifest.json')
    p.add_argument('--collector-manifest',type=Path,default=ROOT/'build/experiments/lut-compact-q64-v2/manifest.json')
    p.add_argument('--out-dir',type=Path,required=True);p.add_argument('--cpu',type=int,default=0);p.add_argument('--self-test',action='store_true')
    a=p.parse_args()
    if sys.platform!='linux' or sys.byteorder!='little':p.error('Run with Linux/WSL little-endian Python')
    if a.cpu<0:p.error('CPU must be nonnegative')
    try:(self_test if a.self_test else fit)(a);return 0
    except Exception as error:print(f'{type(error).__name__}: {error}',file=sys.stderr);return 1


if __name__=='__main__':sys.exit(main())
