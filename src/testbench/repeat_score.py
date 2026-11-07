"""Reuse only a previously verified identical full prediction for timing repeats."""
import hashlib
import json
import re

import host_io
from compact_gold import checksum


def reuse(job, runs, folder, cache, gold, prediction, hash_output):
    def decline(reason):
        job['repeat_verification'] = reason
        return False

    source_id = job.get('repeat_of')
    if not isinstance(source_id, str) or not re.fullmatch(r'[a-zA-Z0-9_-]+', source_id):
        return decline('invalid-reference')
    original = runs / source_id
    try:
        first = json.loads((original/'status.json').read_text(encoding='utf-8'))
        content = (original/'score.json').read_bytes()
        score = json.loads(content)
    except (OSError, ValueError):
        return decline('missing-reference')
    keys = ('dataset', 'rows', 'package_sha256', 'request_sha256', 'gold_ntfs', 'scorer_sha256')
    if (first.get('state') != 'done' or first.get('kind') != 'test' or first.get('score_reused_from')
            or not all(job.get(k) and job[k] == first.get(k) for k in keys)):
        return decline('reference-identity-differs')
    score_hash = hashlib.sha256(content).hexdigest()
    if (score_hash != first.get('score_sha256') or score.get('rows') != job['rows']
            or score.get('all_query_fields_match') is not True
            or score.get('accuracy') != first.get('accuracy')):
        return decline('reference-score-differs')
    if prediction.stat().st_size != first.get('output_bytes'):
        return decline('prediction-size-differs')
    actual = hash_output(prediction)
    if (actual != first.get('output_sha256') or
            ('output_sha256' in score and actual != score['output_sha256'])):
        return decline('prediction-hash-differs')
    # The reference holds the original file identity throughout scoring. Hash
    # that same immutable generation once and bind it to the repeat proof.
    with host_io.hold('--hold', host_io.windows_path(gold)) as token:
        if token != job['gold_ntfs']:
            return decline('gold-identity-differs')
        record = cache/'gold-verification.json'
        try:
            proof = json.loads(record.read_text(encoding='utf-8'))
        except (OSError, ValueError):
            proof = {}
        signature = proof.pop('receipt_sha256', None) if isinstance(proof, dict) else None
        if (not signature or checksum(proof) != signature or proof.get('token') != token or
                not re.fullmatch('[0-9a-f]{64}', str(proof.get('sha256', '')))):
            proof = dict(token=token, sha256=host_io.digest(gold), hashed_in=job['id'])
            proof['receipt_sha256'] = checksum(proof)
            tmp = record.with_suffix('.new')
            tmp.write_text(json.dumps(proof, indent=2), encoding='utf-8')
            tmp.replace(record)
        if first.get('gold_sha256', proof['sha256']) != proof['sha256']:
            return decline('gold-hash-differs')
    (folder/'score.json').write_bytes(content)
    job.update(scoring_executed=False, scorer_backend=first.get('scorer_backend'),
               repeat_verification='identical-full-prediction', score_reused_from=source_id,
               source_score_sha256=score_hash, output_sha256=actual, gold_sha256=proof['sha256'],
               gold_hashed_in=proof['hashed_in'])
    return True
