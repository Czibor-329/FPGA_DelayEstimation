import sys
import time
import traceback
from datetime import datetime
from bench import RUNS, execute, read, save

def main(job_id):
    started = time.monotonic()
    path=RUNS/job_id/"status.json"
    job=read(path)
    try:
        execute(job)
        job.update(state="done",phase="完成",fraction=1)
    except Exception as e:
        traceback.print_exc()
        job.update(state="failed",phase="失败",error=str(e),fraction=None)
    finally:
        if job.get('kind') == 'test':
            job['output_deleted'] = not any((RUNS/job_id).rglob('prediction.csv'))
        job.setdefault("total_seconds", time.monotonic() - started)
        job["ended"]=datetime.now().astimezone().isoformat(timespec="seconds")
        save(path,job)

if __name__=="__main__":
    main(sys.argv[1])

