"""Repository scoring policy; local totals are not official platform scores."""
import math

def conditional_scores(accuracy, cpu_seconds):
    if not math.isfinite(accuracy) or not 0<=accuracy<=100:
        raise ValueError('Invalid accuracy')
    if not math.isfinite(cpu_seconds) or not 0<=cpu_seconds<=3600:
        raise ValueError('Invalid CPU time or one-hour limit exceeded')
    time_score=max(0.,100-cpu_seconds/18)
    return dict(time_score=time_score,
                conditional_total=.8*accuracy+.15*time_score+5,
                consistency_assumption=100)
