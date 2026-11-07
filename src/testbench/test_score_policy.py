import unittest
from score_policy import conditional_scores

class ScorePolicy(unittest.TestCase):
    def test_thirty_minutes_clamps_time_only(self):
        self.assertEqual(conditional_scores(90,1800)['time_score'],0)
        self.assertEqual(conditional_scores(90,1801)['conditional_total'],77)
        self.assertEqual(conditional_scores(90,3600)['conditional_total'],77)
    def test_current_runs_keep_the_same_formula(self):
        for cpu in (0,37.995086,41.68948,44.032929,1799):
            self.assertAlmostEqual(conditional_scores(99.41488542197297,cpu)['conditional_total'],
                                   .8*99.41488542197297+20-cpu/120,places=12)
    def test_invalid_runs_have_no_score(self):
        for cpu in (-1,3600.001,float('inf'),float('nan')):
            with self.subTest(cpu=cpu),self.assertRaises(ValueError):conditional_scores(90,cpu)

if __name__=='__main__':unittest.main()
