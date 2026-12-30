#!/usr/bin/env python3
"""Turns of two minutes for the builds of pool.py, between those of batch.py.

    builder.py DIR HH:MM
"""
import fcntl, os, pathlib, sys, time
import batch, study


def main():
    work, until = study.Study(pathlib.Path(sys.argv[1]).resolve()), sys.argv[2]
    end = time.mktime(time.strptime(time.strftime('%Y-%m-%d ') + until, '%Y-%m-%d %H:%M'))
    os.environ.setdefault('STUDY_QUIET', str(work.work / 'quiet'))
    os.sched_setaffinity(0, {0, 1})
    while time.time() < end - 240:
        if study.quiet_time() or not (work.work / 'wants').exists() or not batch.pool_runs(work):
            time.sleep(10)
            continue
        with open(study.BENCH_LOCK, 'a') as bench, open(study.BUILD_LOCK, 'a') as build:
            fcntl.flock(bench, fcntl.LOCK_EX) # In this order, as everyone does.
            fcntl.flock(build, fcntl.LOCK_EX)
            if not study.quiet_time() and study.until_quiet() > 200 and time.time() < end - 200:
                batch.lend(work, batch.BUILD)
        time.sleep(1)
        study.let_others(study.BENCH_LOCK, everybody=True)


if __name__ == '__main__':
    main()
