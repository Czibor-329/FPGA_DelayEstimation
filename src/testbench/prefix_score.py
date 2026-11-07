"""Score a manifest-bound prefix of the same full estimator output."""
import hashlib
import json
import subprocess
from pathlib import Path

def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()

def extract(source, destination, rows):
    with source.open('rb', buffering=8<<20) as inp, destination.open('wb', buffering=8<<20) as out:
        header = inp.readline()
        if header.rstrip(b'\r\n') != b'From,To,delay':
            raise ValueError('Invalid prediction header')
        out.write(header)
        for _ in range(rows):
            line = inp.readline()
            if not line.endswith(b'\n'):
                raise ValueError('Incomplete prediction prefix')
            out.write(line)

def run(home, cache, area, prediction, folder, job, manifest):
    import host_io
    config = manifest['score_prefix']
    rows = int(config['rows'])
    gold = cache/'gold-prefix.csv'
    if not 0 < rows <= job['rows'] or sha(gold) != config['sha256']:
        raise ValueError('Invalid prefix gold binding')
    prefix = area/'prediction-prefix.csv'
    try:
        subprocess.run(['py.exe', '-3', host_io.windows_path(Path(__file__).resolve()),
            host_io.windows_path(prediction), host_io.windows_path(prefix), str(rows)], check=True)
        scorer = host_io.scorer(home)
        if not scorer:
            raise ValueError('Native scorer unavailable')
        result = json.loads(subprocess.check_output([scorer, host_io.windows_path(gold),
            host_io.windows_path(prefix)]))
        if result['rows'] != rows or not result['all_query_fields_match'] or sha(gold) != config['sha256']:
            raise ValueError('Prefix score validation failed')
        (folder/'score-prefix.json').write_text(json.dumps(result, indent=2)+'\n', encoding='utf8')
        from score_policy import conditional_scores
        scores = conditional_scores(result['accuracy'], job['cpu'])
        job.update(accuracy=result['accuracy'], accuracy_rows=rows, accuracy_evaluated=True,
            accuracy_scope='first-rows-of-full-output', prefix_gold_sha256=config['sha256'],
            prefix_scorer_sha256=sha(scorer), scoring_executed=True,
            time_score=scores['time_score'], weighted_time_points=.15*scores['time_score'],
            prefix_conditional_total=scores['conditional_total'],
            timing_purpose='full-input-performance-prefix-accuracy',
            input_storage=manifest.get('input_storage', 'ordinary-file'))
    finally:
        prefix.unlink(missing_ok=True)
        job['prefix_output_deleted'] = not prefix.exists()

if __name__ == '__main__':
    import sys
    extract(Path(sys.argv[1]), Path(sys.argv[2]), int(sys.argv[3]))
