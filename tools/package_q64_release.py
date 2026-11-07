"""Package the frozen Q64 PGO build and archive exact build/source evidence.

This performs no estimator execution, compilation, training or acceptance run.
"""
import datetime
import hashlib
import json
from pathlib import Path, PurePosixPath
import shutil
import stat
import subprocess
import zipfile
import package as packaging

ROOT=Path(__file__).resolve().parents[1]
COMMIT='d6c1041b568a0cc3a49f6e18ce461f1b7315a4c0'
BINARY_SHA='44a2a4f046aa50c85b307a3563ad0f0d496f6720ee15c18158f24c6f5541a7f4'
RUN=ROOT/'build/pgo/endpoint-q64-csv-01'
OUT=ROOT/'dist/candidates/ring-q64-pgo-20261104.zip'
PROVENANCE=ROOT/'build/release-provenance/q64-pgo'
DEST=ROOT/'build/release-smoke/q64-pgo'

def sha(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def identity(path):
    return dict(path=path.relative_to(ROOT).as_posix(),bytes=path.stat().st_size,sha256=sha(path))

def save(path,obj):
    with path.open('x',encoding='utf-8') as f:json.dump(obj,f,ensure_ascii=False,indent=2);f.write('\n')

def git(*args):return subprocess.check_output(['git',*args],cwd=ROOT)

def safe_relative(name):
    p=PurePosixPath(name)
    if '\\' in name or ':' in name or p.is_absolute() or any(x in ('','.','..') for x in name.split('/')):
        raise ValueError('Unsafe member: '+name)
    return p

def zip_bytes(path,payload):
    result={}
    with zipfile.ZipFile(path,'x',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for name,data in sorted(payload.items()):
            safe_relative(name);info=zipfile.ZipInfo(name,(1980,1,1,0,0,0));info.create_system=3
            info.external_attr=0o100644<<16;info.compress_type=zipfile.ZIP_DEFLATED
            z.writestr(info,data);result[name]=dict(bytes=len(data),sha256=hashlib.sha256(data).hexdigest())
    with zipfile.ZipFile(path) as z:
        assert z.testzip() is None and set(z.namelist())==set(payload)
        for name,data in payload.items():assert z.read(name)==data
    return dict(**identity(path),entries=result,all_entries_readback_verified=True)

def record_hashes(path):
    result={}
    with zipfile.ZipFile(path) as z,path.open('rb') as f:
        ordered=sorted(z.infolist(),key=lambda i:i.header_offset)
        for index,entry in enumerate(ordered):
            end=ordered[index+1].header_offset if index+1<len(ordered) else z.start_dir
            f.seek(entry.header_offset);remaining=end-entry.header_offset;h=hashlib.sha256()
            while remaining:
                data=f.read(min(8<<20,remaining));assert data;remaining-=len(data);h.update(data)
            result[entry.filename]=dict(bytes=end-entry.header_offset,sha256=h.hexdigest())
    return result

def main():
    for path in (OUT,PROVENANCE,DEST):
        assert path.resolve().is_relative_to(ROOT) and not path.exists(),str(path)
    manifest_path=RUN/'manifest.json';manifest=json.loads(manifest_path.read_text())
    binary=RUN/'bin/estimate';assert manifest['status']=='complete' and manifest['pgo']
    assert manifest['binary_sha256']==sha(binary)==BINARY_SHA
    assert manifest['binary_bytes']==binary.stat().st_size
    assert git('rev-parse',COMMIT).decode().strip()==COMMIT
    first=ROOT/'dist/candidates/ring-direct-20261104.zip';first_before=identity(first)
    baseline=ROOT/'dist/ring-corner12stream.zip';baseline_before=identity(baseline)

    inputs=manifest['inputs']
    assert [Path(x['path']).relative_to(ROOT).as_posix() for x in inputs]==[
        'build/samples/uniform01_1m.request.csv','data/public/public.csv']
    assert len(manifest['training'])==2
    assert all(x['returncode']==0 and x['failure'] is None and x['sampled_threads']==1 and x['peak_rss_bytes']<=2_000_000_000 for x in manifest['training'])
    source={};matches=[]
    for name,digest in manifest['dependencies'].items():
        safe_relative(name);data=git('show',COMMIT+':'+name)
        actual=hashlib.sha256(data).hexdigest()
        assert actual==digest==sha(ROOT/name),name
        source[name]=data;matches.append(dict(path=name,manifest_sha256=digest,commit_sha256=actual,working_tree_sha256=sha(ROOT/name),exact=True))
    for name,expected in [('tools/build_pgo.py',manifest['tool_sha256']),('docs/optimization-plan.md',manifest['split_policy_sha256'])]:
        data=git('show',COMMIT+':'+name);assert hashlib.sha256(data).hexdigest()==expected,name
        source[name]=data
    PROVENANCE.mkdir(parents=True)
    matched=zip_bytes(PROVENANCE/'manifest-matched-source.zip',source)
    full=PROVENANCE/'git-d6c1041.zip'
    subprocess.run(['git','archive','--format=zip','--output',str(full),COMMIT],cwd=ROOT,check=True)
    with zipfile.ZipFile(full) as z:
        assert z.testzip() is None
        for name,data in source.items():assert z.read(name)==data

    evidence={'manifest.json':manifest_path.read_bytes()}
    for path in sorted(RUN.glob('*.log')):evidence['logs/'+path.name]=path.read_bytes()
    profiles=[]
    for name,meta in manifest['profiles'].items():
        safe_relative(name);path=RUN/'profile'/name;assert path.stat().st_size==meta['bytes'] and sha(path)==meta['sha256']
        evidence['profile/'+name]=path.read_bytes();profiles.append(identity(path))
    assert set(p.relative_to(RUN/'profile').as_posix() for p in (RUN/'profile').rglob('*') if p.is_file())==set(manifest['profiles'])
    build_evidence=zip_bytes(PROVENANCE/'build-evidence.zip',evidence)
    save(PROVENANCE/'build-evidence.json',build_evidence)

    package_result=packaging.package(OUT,binary)
    assert package_result['zip_limit_pass'] and package_result['binary_sha256']==BINARY_SHA
    template_records=record_hashes(baseline);new_records=record_hashes(OUT)
    assert set(template_records)==set(new_records)
    for name,record in template_records.items():
        if name!='bin/estimate':assert record==new_records[name],name
    expected={'bin/estimate':binary}
    expected.update({'bin/assets/'+name:ROOT/'runtime/assets'/name for name in manifest['asset_sha256']})
    files=[]
    with zipfile.ZipFile(OUT) as z:
        assert set(z.namelist())==set(expected) and len(z.namelist())==len(expected) and z.testzip() is None
        entries=[];seen=set()
        for info in z.infolist():
            name=info.filename;relative=safe_relative(name);mode=info.external_attr>>16
            assert name.casefold() not in seen and not info.flag_bits&1;seen.add(name.casefold())
            assert stat.S_IFMT(mode) in (0,stat.S_IFREG) and not mode&0o7000
            assert mode&0o777 in ({0o755} if name=='bin/estimate' else {0o600,0o644})
            target=DEST.joinpath(*relative.parts);assert target.resolve().is_relative_to(DEST.resolve())
            assert info.file_size==expected[name].stat().st_size
            entries.append((info,target,mode))
        DEST.mkdir(parents=True)
        for info,path,mode in entries:
            path.parent.mkdir(parents=True,exist_ok=True)
            with z.open(info) as src,path.open('xb') as dst:shutil.copyfileobj(src,dst,8<<20)
            path.chmod(mode&0o777);digest=sha(path);assert digest==sha(expected[info.filename])
            if info.filename!='bin/estimate':assert digest==manifest['asset_sha256'][info.filename[len('bin/assets/'):]]
            files.append(dict(name=info.filename,bytes=path.stat().st_size,crc32=f'{info.CRC:08x}',sha256=digest,
                              zip_mode=oct(mode),actual_mode=oct(stat.S_IMODE(path.stat().st_mode))))
    assert (DEST/'bin/estimate').stat().st_mode&0o111
    assert first_before==identity(first) and baseline_before==identity(baseline)
    extraction=dict(status='passed',zip=identity(OUT),binary_sha256=sha(DEST/'bin/estimate'),
                    safe_paths_verified=True,symlinks_absent=True,crc_verified=True,zip_limit_pass=True,
                    zip_binary_mode='0755',executable_permission_verified=True,
                    actual_modes_match_zip=all(int(x['actual_mode'],8)==(int(x['zip_mode'],8)&0o777) for x in files),
                    selected_payloads_match_pgo_manifest=True,asset_compressed_records_preserved=True,files=files)
    save(DEST/'extraction.json',extraction)
    result=dict(schema=1,status='packaging_and_source_provenance_verified',created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                source_commit=COMMIT,dependencies_count=len(matches),dependencies=matches,
                all_manifest_dependencies_exactly_match_commit=True,manifest=identity(manifest_path),binary=identity(binary),
                package=identity(OUT),zip_limit_margin_bytes=104_857_600-OUT.stat().st_size,
                matched_source=matched,full_commit_archive=identity(full),build_evidence=build_evidence,
                profiles=profiles,pgo_training_inputs=inputs,pgo_training_scope='Only U1M (registered two-column uniform01 sample) plus public; no C1B/M100M/U500M input in this PGO training.',
                policy_note='Archived optimization-plan bytes are the policy recorded at PGO build time. Later user authorization allows U/C/M optimization and does not retroactively change which PGO inputs were used. These inputs are not blind tests.',
                compressed_asset_records={name:record for name,record in new_records.items() if name!='bin/estimate'},
                extraction_evidence=identity(DEST/'extraction.json'),first_direct_unchanged=first_before,template_unchanged=baseline_before,
                build_commands_preserved=True,bit_identical_rebuild_executed=False,
                runtime_validation='Pending frozen reference evaluator; no estimator was executed by this packaging task.',
                tool=identity(Path(__file__)),package_tool=identity(ROOT/'tools/package.py'),
                scope='Local package/source/PGO provenance only; not a platform submission, speed result, accuracy acceptance or U500M run.')
    save(PROVENANCE/'provenance.json',result)
    save(OUT.with_suffix('.release.json'),dict(status=result['status'],package=result['package'],binary=result['binary'],source_commit=COMMIT,
         dependency_matches=len(matches),zip_limit_margin_bytes=result['zip_limit_margin_bytes'],provenance=identity(PROVENANCE/'provenance.json'),
         extraction_evidence=result['extraction_evidence'],runtime_validation=result['runtime_validation'],scope=result['scope']))
    print(json.dumps({k:result[k] for k in ('status','source_commit','dependencies_count','package','zip_limit_margin_bytes','runtime_validation')}))

if __name__=='__main__':main()
