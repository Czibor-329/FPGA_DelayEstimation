"""Small metadata-only rejection tests. No estimator, scorer, CSV or payload IO."""
import copy
import json
import unittest
from pathlib import Path
from unittest.mock import patch
import report_local_candidate as r


class ReportChecks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.c = json.loads((r.ROOT/'build/eval/w-mmap-U100M-v1/summary.json').read_text())
        cls.b = json.loads((r.ROOT/'build/eval/l120-fit-winner-U100M/summary.json').read_text())
        cls.receipt = json.loads((r.ROOT/'build/campaign/w-mmap-U100M-canonical-retention-preflight-v1.json').read_text())

    def test_real_closed_metadata(self):
        a, b = r.single_run(self.c, 100_000_000), r.single_run(self.b, 100_000_000)
        r.exact_comparison(a, b, 100_000_000)
        self.assertAlmostEqual(r.estimate(a)['local_1b_equivalent_cpu_s'], 102.264123672)

    def test_reject_identity_and_comparison_mutations(self):
        mutations = [
            lambda x: x['output_identity'].update(sha256='0'*64),
            lambda x: x['scoring_identity']['golden'].update(sha256='0'*64),
            lambda x: x['scoring_identity']['reference_output'].update(sha256='0'*64),
            lambda x: x['score'].pop('comparison'),
            lambda x: x['score']['comparison'].update(harmed_absolute_error=1),
            lambda x: x['score']['comparison'].update(prediction_raised=1),
            lambda x: x['score']['comparison'].update(equal_absolute_error=99_999_999),
        ]
        for mutate in mutations:
            with self.subTest(mutation=mutate):
                candidate = copy.deepcopy(self.c['runs'][0]); mutate(candidate)
                with self.assertRaises(ValueError):
                    r.exact_comparison(candidate, self.b['runs'][0], 100_000_000)

    def test_reject_run_gate_mutations(self):
        mutations = [
            lambda x: x.update(artifacts_unchanged=False),
            lambda x: x['runs'].append(copy.deepcopy(x['runs'][0])),
            lambda x: x['runs'][0].update(peak_rss_bytes=2_000_000_001),
            lambda x: x['runs'][0].update(sampled_max_threads=2),
            lambda x: x['runs'][0]['command'].extend(['--graph', 'other']),
        ]
        for mutate in mutations:
            with self.subTest(mutation=mutate):
                candidate = copy.deepcopy(self.c); mutate(candidate)
                with self.assertRaises(ValueError):
                    r.single_run(candidate, 100_000_000)

    def test_absent_requires_completed_matching_receipt(self):
        a, b = self.c['runs'][0], self.b['runs'][0]
        receipt = copy.deepcopy(self.receipt)
        receipt.update(status='completed', new_output_retained=False)
        spec = dict(candidate_summary=receipt['candidate_summary'], retention_receipt={'path': 'mock'})

        class Meta:
            def check_stat(self, identity, expected):
                return expected
            def read(self, identity):
                return receipt

        with patch.object(Path, 'exists', return_value=False):
            with self.assertRaises(ValueError):
                r.retained_output(Meta(), {}, a, b)
            result = r.retained_output(Meta(), spec, a, b)
            self.assertFalse(result['candidate_path_retained'])
            self.assertTrue(result['canonical_retained'])
            receipt['canonical_output']['sha256'] = '0'*64
            with self.assertRaises(ValueError):
                r.retained_output(Meta(), spec, a, b)

    def test_sha_identity_derived_counts_are_not_scorer_results(self):
        # Frozen W has an actual strict gold-only scoring record. Reuse only
        # this tiny metadata structure to exercise the new pure proof function.
        result = r.derived_equal_comparison(self.b, self.b, 100_000_000)
        self.assertFalse(result['scorer_reference_comparison_executed'])
        self.assertEqual(result['derived_counts']['prediction_unchanged'], 100_000_000)
        self.assertEqual(result['derived_counts']['harmed_absolute_error'], 0)
        self.assertNotIn('comparison', self.b['runs'][0]['score'])

    def test_sha_identity_rejects_mismatch_or_fake_reference_status(self):
        mutations = [
            lambda x: x['runs'][0]['output_identity'].update(sha256='0'*64),
            lambda x: x['runs'][0]['output_identity'].update(bytes=1),
            lambda x: x['runs'][0]['scoring_identity']['input'].update(sha256='0'*64),
            lambda x: x['runs'][0]['scoring_identity']['golden'].update(sha256='0'*64),
            lambda x: x['scorer'].update(sha256='0'*64),
            lambda x: x['runs'][0]['scoring_identity']['scorer'].update(sha256='0'*64),
            lambda x: x['runs'][0]['score'].update(comparison={}),
            lambda x: x['argv'].extend(['--reference-output', 'some.csv']),
            lambda x: x['runs'][0]['scoring']['command'].append('some.csv'),
            lambda x: x['runs'][0]['score'].update(checksum=1),
            lambda x: x['inputs'][0].update(input_format='golden_three_columns'),
        ]
        for mutate in mutations:
            with self.subTest(mutation=mutate):
                candidate = copy.deepcopy(self.b); mutate(candidate)
                with self.assertRaises(ValueError):
                    r.derived_equal_comparison(candidate, self.b, 100_000_000)


if __name__ == '__main__':
    unittest.main()
