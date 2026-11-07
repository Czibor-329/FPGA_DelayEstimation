"""Parameterized frozen-PGO packaging. --execute is required for ZIP/extraction.

--audit-sources reads only small committed source/build files and the manifest.
It does not read the binary, assets, data, profiles or any existing ZIP.
"""
import argparse,datetime,hashlib,json,shutil,stat,subprocess,sys,zipfile
from pathlib import Path
import package as packaging
from package_q64_release import sha,identity,save,git,safe_relative,zip_bytes,record_hashes

ROOT=Path(__file__).resolve().parents[1]

def need(ok,message):
    if not ok:raise RuntimeError(message)

def inside(name):
    safe_relative(name);p=ROOT/name
    need(p.resolve().is_relative_to(ROOT),'Path escaped workspace: '+name)
    return p

def sources(plan,manifest):
    commit=git('rev-parse',plan['source_commit']).decode().strip()
    need(commit==plan['source_commit'],'Full source commit required')
    payload={};matches=[]
    for name,digest in manifest['dependencies'].items():
        safe_relative(name);data=git('show',commit+':'+name);actual=hashlib.sha256(data).hexdigest()
        need(actual==digest,'Committed dependency mismatch: '+name)
        payload[name]=data;matches.append(dict(path=name,manifest_sha256=digest,commit_sha256=actual,exact=True))
    tool=git('show',commit+':tools/build_pgo.py')
    need(hashlib.sha256(tool).hexdigest()==manifest['tool_sha256'],'Committed PGO builder mismatch')
    payload['tools/build_pgo.py']=tool
    policy=dict(plan['build_policy'])
    need(policy['expected_sha256']==manifest['split_policy_sha256'],'Policy identity changed')
    if policy['kind']=='commit':
        data=git('show',policy['commit']+':docs/optimization-plan.md')
        need(hashlib.sha256(data).hexdigest()==policy['expected_sha256'],'Build policy commit mismatch')
        payload['docs/optimization-plan.md']=data;policy['text_archived']=True
    elif policy['kind']=='snapshot':
        data=inside(policy['path']).read_bytes()
        need(hashlib.sha256(data).hexdigest()==policy['expected_sha256'],'Build policy snapshot mismatch')
        payload['docs/optimization-plan.md']=data;policy['text_archived']=True
    else:
        need(policy['kind']=='unavailable' and policy.get('explanation'),'Policy must be explicitly available or unavailable')
        policy['text_archived']=False
    return payload,matches,policy

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--plan',type=Path,required=True)
    mode=p.add_mutually_exclusive_group(required=True);mode.add_argument('--audit-sources',action='store_true');mode.add_argument('--execute',action='store_true')
    a=p.parse_args();plan_path=a.plan.resolve();need(plan_path.is_relative_to(ROOT),'Plan outside workspace')
    plan_raw=plan_path.read_bytes();plan_sha=hashlib.sha256(plan_raw).hexdigest()
    plan=json.loads(plan_raw);run=inside(plan['run_dir']);manifest_path=run/'manifest.json'
    manifest_raw=manifest_path.read_bytes()
    need(hashlib.sha256(manifest_raw).hexdigest()==plan['manifest_sha256'],'PGO manifest identity changed')
    manifest=json.loads(manifest_raw);need(manifest['status']=='complete' and manifest['pgo'],'PGO build incomplete')
    tool_paths=(Path(__file__).resolve(),ROOT/'tools/package.py',ROOT/'tools/package_q64_release.py')
    tools_before={str(path):identity(path) for path in tool_paths}
    need(manifest['binary_sha256']==plan['binary_sha256'],'Registered binary differs')
    payload,matches,policy=sources(plan,manifest)
    if a.audit_sources:
        print(json.dumps(dict(status='source_dependencies_verified',source_commit=plan['source_commit'],dependencies_count=len(matches),
                              pgo_builder_exact=True,build_policy=policy,compiled_source_bytes=sum(map(len,payload.values())),
                              scope='Static source-only audit; no packaging, extraction, runtime or large hash')))
        return
    need(sys.platform=='linux','Execute packaging in Linux/WSL to verify native executable permissions')
    out=inside(plan['output_zip']);provenance=inside(plan['provenance_dir']);dest=inside(plan['extraction_dir'])
    for path in (out,out.with_suffix('.json'),out.with_suffix('.release.json'),provenance,dest):
        need(not path.exists(),'Refusing overwrite: '+str(path))
    binary=run/'bin/estimate';need(sha(binary)==plan['binary_sha256'],'Frozen binary hash mismatch')
    need(binary.stat().st_size==manifest['binary_bytes'],'Frozen binary size mismatch')
    expected_inputs=['build/samples/uniform01_1m.request.csv','data/public/public.csv']
    need([Path(x['path']).relative_to(ROOT).as_posix() for x in manifest['inputs']]==expected_inputs,'PGO inputs differ')
    need(len(manifest['training'])==2 and all(x['returncode']==0 and x['failure'] is None and x['sampled_threads']==1 and x['peak_rss_bytes']<=2_000_000_000 for x in manifest['training']),'Training resource/exit evidence failed')
    baseline=ROOT/'dist/ring-corner12stream.zip';protected=[baseline]+[inside(x) for x in plan['protected_zips']]
    protected_before={str(x):identity(x) for x in protected}
    provenance.mkdir(parents=True)
    matched=zip_bytes(provenance/'manifest-matched-source.zip',payload)
    full=provenance/('git-'+plan['source_commit'][:7]+'.zip')
    subprocess.run(['git','archive','--format=zip','--output',str(full),plan['source_commit']],cwd=ROOT,check=True)
    with zipfile.ZipFile(full) as z:
        need(z.testzip() is None,'Commit archive CRC failure')
        for name,data in payload.items():
            # A separately recovered policy need not belong to source_commit.
            if name!='docs/optimization-plan.md':need(z.read(name)==data,'Commit archive mismatch: '+name)
    evidence={'manifest.json':manifest_raw,'release-plan.json':plan_raw,
              'build-policy-record.json':(json.dumps(policy,indent=2)+'\n').encode()}
    for path in sorted(run.glob('*.log')):evidence['logs/'+path.name]=path.read_bytes()
    profiles=[]
    for name,meta in manifest['profiles'].items():
        safe_relative(name);path=run/'profile'/name
        need(path.stat().st_size==meta['bytes'] and sha(path)==meta['sha256'],'Profile identity mismatch: '+name)
        evidence['profile/'+name]=path.read_bytes();profiles.append(identity(path))
    need(set(p.relative_to(run/'profile').as_posix() for p in (run/'profile').rglob('*') if p.is_file())==set(manifest['profiles']),'Unexpected PGO profiles')
    build_evidence=zip_bytes(provenance/'build-evidence.zip',evidence);save(provenance/'build-evidence.json',build_evidence)
    packaged=packaging.package(out,binary)
    need(packaged['zip_limit_pass'] and packaged['binary_sha256']==plan['binary_sha256'],'Package size/binary check failed')
    old_records=record_hashes(baseline);new_records=record_hashes(out)
    need(set(old_records)==set(new_records),'Package member set changed')
    for name,entry in old_records.items():
        if name!='bin/estimate':need(entry==new_records[name],'Compressed asset record changed: '+name)
    expected={'bin/estimate':binary};expected.update({'bin/assets/'+n:ROOT/'runtime/assets'/n for n in manifest['asset_sha256']})
    files=[]
    with zipfile.ZipFile(out) as z:
        need(set(z.namelist())==set(expected) and len(z.namelist())==len(expected) and z.testzip() is None,'Payload/CRC mismatch')
        entries=[];seen=set()
        for info in z.infolist():
            name=info.filename;relative=safe_relative(name);permissions=info.external_attr>>16
            need(name.casefold() not in seen and not info.flag_bits&1,'Duplicate/encrypted ZIP member');seen.add(name.casefold())
            need(stat.S_IFMT(permissions) in (0,stat.S_IFREG) and not permissions&0o7000,'Nonregular/privileged member')
            need(permissions&0o777 in ({0o755} if name=='bin/estimate' else {0o600,0o644}),'Unexpected ZIP permissions')
            target=dest.joinpath(*relative.parts);need(target.resolve().is_relative_to(dest.resolve()),'Extraction escape')
            need(info.file_size==expected[name].stat().st_size,'Uncompressed size mismatch');entries.append((info,target,permissions))
        dest.mkdir(parents=True)
        for info,target,permissions in entries:
            target.parent.mkdir(parents=True,exist_ok=True)
            with z.open(info) as src,target.open('xb') as dst:shutil.copyfileobj(src,dst,8<<20)
            target.chmod(permissions&0o777);digest=sha(target)
            need(digest==sha(expected[info.filename]),'Extracted payload differs')
            if info.filename!='bin/estimate':need(digest==manifest['asset_sha256'][info.filename[len('bin/assets/'):]],'Asset differs from PGO build')
            files.append(dict(name=info.filename,bytes=target.stat().st_size,crc32=f'{info.CRC:08x}',sha256=digest,zip_mode=oct(permissions),actual_mode=oct(stat.S_IMODE(target.stat().st_mode))))
    need((dest/'bin/estimate').stat().st_mode&0o111,'Extracted binary is not executable')
    for path in protected:need(identity(path)==protected_before[str(path)],'Protected archive changed')
    need(sha(manifest_path)==plan['manifest_sha256'],'Manifest changed during packaging')
    need(sha(plan_path)==plan_sha,'Parsed release plan changed during packaging')
    for path in tool_paths:need(identity(path)==tools_before[str(path)],'Packaging tool changed during execution')
    need(binary.stat().st_size==manifest['binary_bytes'] and sha(binary)==plan['binary_sha256'],'Selected binary changed during packaging')
    extraction=dict(status='passed',zip=identity(out),binary_sha256=sha(dest/'bin/estimate'),safe_paths_verified=True,symlinks_absent=True,
                    crc_verified=True,zip_limit_pass=True,zip_binary_mode='0755',executable_permission_verified=True,
                    actual_modes_match_zip=all(int(x['actual_mode'],8)==(int(x['zip_mode'],8)&0o777) for x in files),
                    permission_note='A mounted actual-mode mismatch may reflect DrvFS; ZIP bin/estimate mode0755 and native executable permission are checked separately.',
                    selected_payloads_match_pgo_manifest=True,asset_compressed_records_preserved=True,files=files)
    save(dest/'extraction.json',extraction)
    result=dict(schema=1,status='packaging_and_compiled_source_provenance_verified',created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
                source_commit=plan['source_commit'],dependencies_count=len(matches),dependencies=matches,all_manifest_compiled_dependencies_exactly_match_commit=True,
                pgo_builder_matches_commit=True,build_policy=policy,manifest=identity(manifest_path),binary=identity(binary),package=identity(out),
                zip_limit_margin_bytes=104_857_600-out.stat().st_size,matched_source=matched,full_commit_archive=identity(full),build_evidence=build_evidence,
                profiles=profiles,pgo_training_inputs=manifest['inputs'],pgo_training_scope='Only registered two-column U1M plus public; not blind validation.',
                compressed_asset_records={n:v for n,v in new_records.items() if n!='bin/estimate'},extraction_evidence=identity(dest/'extraction.json'),
                protected_archives_unchanged=protected_before,build_commands_preserved=True,bit_identical_rebuild_executed=False,
                runtime_validation='Reuse existing successful same-binary numerical evidence; pending one previously untested native input, with no duplicate candidate/input run. Packaging executes no estimator.',platform_time_score=None,
                tool=tools_before[str(tool_paths[0])],plan=dict(path=plan_path.relative_to(ROOT).as_posix(),bytes=len(plan_raw),sha256=plan_sha),
                package_tool=tools_before[str(tool_paths[1])],helper=tools_before[str(tool_paths[2])],
                plan_tools_manifest_and_binary_unchanged=True,
                scope='Local package/source/PGO provenance only; no platform submission, performance result or accuracy acceptance.')
    save(provenance/'provenance.json',result)
    save(out.with_suffix('.release.json'),dict(status=result['status'],package=result['package'],binary=result['binary'],source_commit=plan['source_commit'],
         dependency_matches=len(matches),build_policy=policy,zip_limit_margin_bytes=result['zip_limit_margin_bytes'],provenance=identity(provenance/'provenance.json'),
         extraction_evidence=result['extraction_evidence'],runtime_validation=result['runtime_validation'],platform_time_score=None,scope=result['scope']))
    print(json.dumps({k:result[k] for k in ('status','source_commit','dependencies_count','package','zip_limit_margin_bytes','runtime_validation')}))

if __name__=='__main__':main()
