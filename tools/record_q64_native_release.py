"""Bind packaged Q64 PGO native execution and all four fixed expected outputs."""
import datetime
import hashlib
import json
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
BINARY_SHA='44a2a4f046aa50c85b307a3563ad0f0d496f6720ee15c18158f24c6f5541a7f4'
EVALUATOR_SHA='b4ad2c656b492546a49dcf8110c9411a20f29d4f5263c87f30998c376566561f'
EXPECTED=ROOT/'build/experiments/endpoint-envelope-v3-64-q2clip127/expected-production-v1/manifest.json'
EXPECTED_SHA='04fda6648ba133d8c518f8c6d0cefe649cfcd180740f46092b5ba22352c79bf0'

def sha(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def identity(path):return dict(path=path.relative_to(ROOT).as_posix(),bytes=path.stat().st_size,sha256=sha(path))
def read(path):return json.loads(path.read_text())
def save(path,value):
    with path.open('x') as f:json.dump(value,f,indent=2);f.write('\n')

def main():
    provenance_path=ROOT/'build/release-provenance/q64-pgo/provenance.json';provenance=read(provenance_path)
    package=ROOT/'dist/candidates/ring-q64-pgo-20261104.zip';binary=ROOT/'build/release-smoke/q64-pgo/bin/estimate'
    assert provenance['binary']['sha256']==sha(binary)==BINARY_SHA
    assert identity(package)==provenance['package'] and package.stat().st_size<=104_857_600
    assert provenance['source_commit']=='d6c1041b568a0cc3a49f6e18ce461f1b7315a4c0'
    assert provenance['dependencies_count']==63 and provenance['all_manifest_dependencies_exactly_match_commit']
    assert all(x['exact'] for x in provenance['dependencies'])
    native_path=ROOT/'build/eval/q64-pgo-native-u1m/summary.json';native=read(native_path)
    development=ROOT/'build/eval/q64-pgo-native-development';summary_path=development/'summary.json';summary=read(summary_path)
    for evidence in (native,summary):
        assert evidence['status']=='passed_local_checks' and evidence['native_invocation']
        assert evidence['artifacts_unchanged'] and evidence['inputs_and_goldens_unchanged']
        assert evidence['evaluator']['sha256']==EVALUATOR_SHA
        assert evidence['binary']['sha256']==BINARY_SHA and evidence['package']['sha256']==provenance['package']['sha256']
        for run in evidence['runs']:
            assert run['failure'] is None and run['peak_rss_bytes']<=2_000_000_000 and run['sampled_max_threads']==1
            assert run['command']==['taskset','-c','6',str(binary),'-in',run['input']['path'],'-out',run['output']]
    assert len(native['runs'])==1 and native['aggregate']['rows']==1_000_000 and native['aggregate']['accuracy']>99.3
    comparison=native['aggregate']['comparison'];assert comparison['harmed_absolute_error']==0 and comparison['original_exact_harmed']==0 and comparison['new_overestimate']==0
    assert sha(EXPECTED)==EXPECTED_SHA;expected=read(EXPECTED);assert expected['status']=='passed'
    names=['mechanism-balanced1m','coordinate-balanced1m','uniform01-1m','family62-full200k']
    labels=['M1M','C1M','U1M','F62-200K'];assert len(summary['runs'])==4
    datasets={}
    for i,(name,label) in enumerate(zip(names,labels)):
        spec=expected['datasets'][name];oracle=Path(spec['expected']['path']);actual=Path(summary['runs'][i]['output'])
        digest=sha(actual);assert digest==spec['expected']['sha256']==sha(oracle)
        assert summary['runs'][i]['input']['golden']['sha256']==spec['golden']['sha256']
        with actual.open('rb') as a,oracle.open('rb') as b:
            while block:=a.read(1<<20):assert block==b.read(len(block))
            assert not b.read(1)
        datasets[name]=dict(display_name=label,rows=spec['rows'],output_sha256=digest,all_bytes_equal_expected=True,
                            output=identity(actual),expected=spec['expected'],score=summary['runs'][i]['score'])
    assert sha(Path(native['runs'][0]['output']))==datasets['uniform01-1m']['output_sha256']
    validation=dict(status='passed',binary_sha256=BINARY_SHA,expected_manifest_sha256=EXPECTED_SHA,datasets=datasets,
                    summary=identity(summary_path),summary_sha256=sha(summary_path),tool=identity(Path(__file__)),
                    native_invocation=True,package=identity(package),aggregate=summary['aggregate'],
                    scope='Four development datasets; every output byte matches the independently frozen Q64 expected CSV. Not U500M/C1B/M100M acceptance.')
    save(development/'validation.json',validation)
    extraction_path=ROOT/'build/release-smoke/q64-pgo/extraction.json';extraction=read(extraction_path)
    assert extraction['selected_payloads_match_pgo_manifest'] and extraction['asset_compressed_records_preserved']
    for key in ('first_direct_unchanged','template_unchanged'):
        assert identity(ROOT/provenance[key]['path'])==provenance[key]
    release_path=package.with_suffix('.release.json');packaging_record=read(release_path)
    assert packaging_record['status']=='packaging_and_source_provenance_verified'
    packaging_record_path=ROOT/'build/release-provenance/q64-pgo/packaging-release.json';save(packaging_record_path,packaging_record)
    release=dict(schema=1,status='passed_local_packaging_native_and_expected',created_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
        package=identity(package),binary=identity(binary),source_commit=provenance['source_commit'],dependency_matches=63,
        zip_limit_margin_bytes=104_857_600-package.stat().st_size,provenance=identity(provenance_path),
        packaging_record=identity(packaging_record_path),extraction_evidence=identity(extraction_path),
        matched_source=provenance['matched_source'],full_commit_archive=provenance['full_commit_archive'],build_evidence=provenance['build_evidence'],
        native_u1m_summary=identity(native_path),native_u1m=dict(rows=1_000_000,accuracy=native['aggregate']['accuracy'],
          peak_rss_bytes=native['aggregate']['peak_rss_bytes'],sampled_max_threads=1,comparison=comparison,
          output=identity(Path(native['runs'][0]['output'])),command=native['runs'][0]['command']),
        expected_validation=identity(development/'validation.json'),expected_manifest_sha256=EXPECTED_SHA,
        peak_rss_bytes=max(native['aggregate']['peak_rss_bytes'],summary['aggregate']['peak_rss_bytes']),sampled_max_threads=1,
        pgo_training_inputs=provenance['pgo_training_inputs'],pgo_training_scope=provenance['pgo_training_scope'],
        checked=dict(package_size=True,crc=True,zip_binary_0755=True,safe_paths=True,symlinks_absent=True,
                     original_compressed_assets_preserved=True,manifest_source_exact=True,native_cli_only_in_out=True,all_expected_output_bytes=True),
        permission_note='ZIP executable mode is 0755. WSL mounted filesystem may report 0777 after chmod; execution is verified, exact mounted permission reproduction is not claimed.',
        scope='Local package, native U1M and four development expected-output checks. U1M is also a PGO input; none of these checks is a blind test, platform submission, official speed result or full U500M/C1B/M100M acceptance.')
    pending=release_path.with_suffix('.json.pending');save(pending,release);pending.replace(release_path)
    print(json.dumps(dict(status=release['status'],package=release['package'],expected_validation=release['expected_validation'],
          native_accuracy=release['native_u1m']['accuracy'],peak_rss_bytes=release['peak_rss_bytes'],reference_comparison=comparison)))

if __name__=='__main__':main()
