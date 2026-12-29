#!/usr/bin/env python3
"""Runs a building step of study.py for several projects at once, under one turn of the build lock.

    pool.py STEP DIR HH:MM PACKAGE...

Four projects at a time share 12 compilers through a jobserver. When others wait for the lock, everything here stands still until the next turn.
At HH:MM everything stops. A build of an unchanged project goes on from there the next time.
"""
import os, pathlib, signal, subprocess, sys, time
import study

AT_ONCE, JOBS = 4, 12


def main():
    step, work, until, *packages = sys.argv[1:]
    work = pathlib.Path(work).resolve()
    end = time.mktime(time.strptime(time.strftime('%Y-%m-%d ') + until, '%Y-%m-%d %H:%M'))
    pipe = work / f'jobs-{os.getpid()}'
    os.mkfifo(pipe)
    tokens = os.open(pipe, os.O_RDWR | os.O_NONBLOCK)
    os.write(tokens, b'+' * (JOBS - AT_ONCE)) # Each ninja may always run one job.
    environment = os.environ | {'STUDY_JOBSERVER': str(pipe)}
    running, cpus = {}, None
    os.nice(19)
    try:
        while (packages or running) and time.time() < end:
            if study.turn.due():
                for _ in range(3):
                    for process in running:
                        study.each(study.family(process.pid), lambda pid: os.kill(pid, signal.SIGSTOP))
                study.turn.pass_on()
                for process in running:
                    study.each(study.family(process.pid), lambda pid: os.kill(pid, signal.SIGCONT))
            study.turn.take()
            for process in [p for p in running if p.poll() is not None]:
                print(time.strftime('%H:%M:%S'), running.pop(process), 'ends', process.returncode, flush=True)
            while packages and len(running) < AT_ONCE and (len(running) < 2 or study.memory()[0]['available_mb'] > 20480):
                package = packages.pop(0)
                running[subprocess.Popen([sys.executable, study.HERE / 'study.py', step, '--until', until, work, package], env=environment)] = package
                cpus = None
            wanted = study.FEW if study.lock_users(study.BENCH_LOCK)[0] else study.ALL
            if wanted != cpus or wanted == study.FEW:
                for process in running:
                    study.each(study.family(process.pid), lambda pid: os.sched_setaffinity(pid, wanted))
                cpus = wanted
            time.sleep(1)
    finally:
        for process in running:
            for pid in reversed(study.family(process.pid)):
                study.each([pid], lambda pid: os.kill(pid, signal.SIGTERM))
        study.turn.give()
        pipe.unlink()
        print('left:', ' '.join([*running.values(), *packages]), flush=True)


if __name__ == '__main__':
    main()
