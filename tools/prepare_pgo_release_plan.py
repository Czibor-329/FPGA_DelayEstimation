"""Register a completed frozen PGO build for packaging; no binary/data hash or run."""
import argparse,hashlib,json,re
from pathlib import Path
import package_pgo_release as release
ROOT=release.ROOT

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--run-dir',type=Path,required=True);p.add_argument('--source-commit',required=True)
    p.add_argument('--candidate',required=True);p.add_argument('--date',default='20261104')
    p.add_argument('--policy-snapshot',type=Path,required=True);a=p.parse_args()
    release.need(bool(re.fullmatch('[a-z0-9-]+',a.candidate)) and bool(re.fullmatch('[0-9]{8}',a.date)),'Invalid artifact name')
    run=a.run_dir.resolve();snapshot=a.policy_snapshot.resolve()
    release.need(run.is_relative_to(ROOT/'build/pgo') and snapshot.is_relative_to(ROOT/'build'),'Run/policy path outside build')
    mpath=run/'manifest.json';raw=mpath.read_bytes();m=json.loads(raw)
    release.need(m['status']=='complete' and m['pgo'],'PGO build must be complete')
    release.need(hashlib.sha256(snapshot.read_bytes()).hexdigest()==m['split_policy_sha256'],'Saved build policy does not match recorded bytes')
    plan=dict(schema=1,candidate=a.candidate,source_commit=a.source_commit,run_dir=run.relative_to(ROOT).as_posix(),
              manifest_sha256=hashlib.sha256(raw).hexdigest(),binary_sha256=m['binary_sha256'],
              output_zip=f'dist/candidates/ring-{a.candidate}-{a.date}.zip',provenance_dir=f'build/release-provenance/{a.candidate}',
              extraction_dir=f'build/release-smoke/{a.candidate}',protected_zips=[
                  'dist/candidates/ring-direct-20261104.zip','dist/candidates/ring-q64-pgo-20261104.zip','dist/candidates/ring-csv-fast-20261104.zip'],
              build_policy=dict(kind='snapshot',path=snapshot.relative_to(ROOT).as_posix(),expected_sha256=m['split_policy_sha256']),
              execution_status='prepared_no_package_or_runtime',platform_time_score=None)
    _,matches,_=release.sources(plan,m)
    for name in plan['protected_zips']:release.need((ROOT/name).is_file(),'Missing protected archive: '+name)
    out=ROOT/'build/release-plan'/a.candidate/'release-plan.json';out.parent.mkdir(parents=True,exist_ok=True)
    release.save(out,plan)
    print(json.dumps(dict(status='release_plan_prepared',path=out.relative_to(ROOT).as_posix(),dependencies_count=len(matches),binary_sha256=m['binary_sha256'])))

if __name__=='__main__':main()
