#!/usr/bin/env python3
"""Builds, switches and tests several projects of FIELDS.md at once, under one turn of the build lock.

    pool.py DIR HH:MM

Each project gets its next step as soon as it can: build the original, build as C++20 and test, switch and test. The step between the first two,
the profile, is made by study.py beside this. Four projects at a time share 12 compilers through a jobserver. When others wait for the lock,
everything here stands still until the next turn. At HH:MM everything stops. A build that was not finished goes on from there the next time.
"""
import csv, os, pathlib, signal, subprocess, sys, time
import study

AT_ONCE, JOBS = 4, 12


def next_step(work, package, commit):
    """What a project needs now: a step, 'profile', or None if it is done."""
    known = work.state(package)
    builds, switched = known.get('builds', {}), known.get('switched', {})
    if 'outcome' in known:
        return None
    if builds.get('original-v3', {}).get('result') != 'ok' or 'dropped' not in known:
        return 'candidate'
    if 'profile' not in known:
        return 'profile'
    if known['profile']['fails']:
        return None
    if 'tests' not in builds['original-v3'] or any(f'cxx20-{target}' not in builds for target in study.TARGETS):
        return 'baseline'
    if builds['cxx20-v3']['result'] != 'ok' or known.get('switched_with') == commit:
        return None
    return 'switch'


def main():
    work, until = study.Study(pathlib.Path(sys.argv[1]).resolve()), sys.argv[2]
    commit = (work.work / 'tool' / 'commit').read_text().strip()
    packages = [row['package'] for row in csv.DictReader((study.HERE / 'fields.csv').open()) if row['verdict'] == 'yes']
    packages.sort(key=lambda p: int(next(row['cxx_lines'] for row in csv.DictReader((study.HERE / 'fields.csv').open()) if row['package'] == p)))
    end = time.mktime(time.strptime(time.strftime('%Y-%m-%d ') + until, '%Y-%m-%d %H:%M'))
    pipe = work.work / f'jobs-{os.getpid()}'
    os.mkfifo(pipe)
    tokens = os.open(pipe, os.O_RDWR | os.O_NONBLOCK)
    os.write(tokens, b'+' * (JOBS - AT_ONCE)) # Each ninja may always run one job.
    environment = os.environ | {'STUDY_JOBSERVER': str(pipe), 'STUDY_JOBS': '4'}
    running, done, cpus = {}, set(), None
    (work.work / 'pool-runs').touch() # batch.py leaves it a turn between its own.
    signal.signal(signal.SIGTERM, lambda *_: sys.exit('stopped'))
    os.nice(19)
    try:
        while time.time() < end:
            for process in [p for p in running if p.poll() is not None]:
                step, package = running.pop(process)
                done.add((step, package)) # Whatever became of it, it is not tried twice.
                if step == 'switch' and process.returncode == 0:
                    work.record(package, switched_with=commit)
                print(time.strftime('%H:%M:%S'), package, step, 'ends', process.returncode, flush=True)
            busy = {package for _, package in running.values()}
            steps = {p: next_step(work, p, commit) for p in packages if p not in busy}
            ready = [(step, p) for step in ('switch', 'baseline', 'candidate') for p in packages if steps.get(p) == step and (step, p) not in done]
            if not running and not ready:
                study.turn.give()
                if 'profile' not in steps.values():
                    return
                time.sleep(5)
                continue
            if study.turn.due():
                for _ in range(3): # Until nobody is left who can start another.
                    for process in running:
                        study.each(study.family(process.pid), lambda pid: os.kill(pid, signal.SIGSTOP))
                study.turn.pass_on()
                for process in running:
                    study.each(study.family(process.pid), lambda pid: os.kill(pid, signal.SIGCONT))
            study.turn.take()
            while ready and len(running) < AT_ONCE and (len(running) < 2 or study.memory()[0]['available_mb'] > 20480):
                step, package = ready.pop(0)
                print(time.strftime('%H:%M:%S'), package, step, flush=True)
                running[subprocess.Popen([sys.executable, study.HERE / 'study.py', step, '--until', until, work.work, package], env=environment)] = step, package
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
        (work.work / 'pool-runs').unlink(missing_ok=True)
        print('left:', *(f'{package} ({step})' for step, package in running.values()), flush=True)


if __name__ == '__main__':
    main()
