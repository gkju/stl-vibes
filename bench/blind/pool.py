#!/usr/bin/env python3
"""Builds, switches and tests the projects of FIELDS.md, many at once, under one turn of the build lock.

    pool.py DIR HH:MM

Each part of a project starts as soon as it can: the original, both C++20 builds, both switches, and then the switched builds for the other target, each
with its tests. All share 32 compilers through a jobserver. The profile is made by study.py beside this. Until it is there, a project goes on after those
that are known to reach 10%, and it stops if the profile says that it does not.

After nine minutes, if others wait for the lock, no compiler starts any more. When the last one has ended, everything else is halted, and the lock is
given up until the next turn. At HH:MM everything stops. A build that was not finished goes on from there the next time.
"""
import csv, os, pathlib, signal, subprocess, sys, time
import study

AT_ONCE, JOBS, TURN = 12, 32, 540
STARTERS = {'ninja', 'make', 'gmake', 'cmake', 'ctest', 'meson'}
COMPILERS = {'cc1plus', 'cc1', 'as', 'ld', 'ld.bfd', 'ld.gold', 'collect2', 'lto1', 'lto-wrapper', 'g++', 'gcc', 'c++', 'cc', 'ldc2', 'ldmd2', 'ar', 'ranlib'}


def name(pid):
    """The program of a process that still runs."""
    try:
        before, after = open(f'/proc/{pid}/stat').read().rsplit(')', 1)
        return '' if after.split()[0] in 'ZX' else before.split('(', 1)[1]
    except OSError:
        return ''


def steps(work, package, commit):
    """What can be done for a project now, as the arguments of study.py, 'profile' among them. Nothing if it is done, or stuck."""
    known = work.state(package)
    builds, switched = known.get('builds', {}), known.get('switched', {}) if known.get('switched_with') == commit else {}
    if 'outcome' in known or known.get('profile', {}).get('fails'):
        return []
    if builds.get('original-v3', {}).get('result') != 'ok':
        return [('candidate', package)]
    if 'dropped' not in known:
        return [('calibrate', package)]
    found = [('profile', package)] if 'profile' not in known else [] if 'tests' in builds['original-v3'] else [('build', package, 'original-v3')]
    found += [('build', package, f'cxx20-{target}') for target in study.TARGETS if f'cxx20-{target}' not in builds]
    if builds.get('cxx20-v3', {}).get('result') == 'ok':
        for kind in study.SWITCHES:
            if not switched.get(kind, {}).get('finished'):
                found.append(('switch', package, kind))
            elif builds.get(f'{kind}-v3', {}).get('result') == 'ok' and f'{kind}-zn5' not in builds:
                found.append(('build', package, f'{kind}-zn5'))
    return found


def finish_switch(state, kind):
    state['switched'][kind]['finished'] = True


def main():
    work, until = study.Study(pathlib.Path(sys.argv[1]).resolve()), sys.argv[2]
    commit = (work.work / 'tool' / 'commit').read_text().strip()
    rows = sorted((row for row in csv.DictReader((study.HERE / 'fields.csv').open()) if row['verdict'] == 'yes'), key=lambda row: int(row['cxx_lines']))
    packages = [row['package'] for row in rows]
    for package in packages: # What another version of the tool switched is made again.
        if work.state(package) and work.state(package).get('switched_with') != commit:
            work.change(package, lambda state: (state.pop('switched', None), state.update(switched_with=commit),
                                                [state.get('builds', {}).pop(f'{kind}-{target}', None) for kind in study.SWITCHES for target in study.TARGETS]))
    end = time.mktime(time.strptime(time.strftime('%Y-%m-%d ') + until, '%Y-%m-%d %H:%M'))
    pipe = work.work / f'jobs-{os.getpid()}'
    os.mkfifo(pipe)
    tokens, held = os.open(pipe, os.O_RDWR | os.O_NONBLOCK), JOBS - AT_ONCE # Each ninja may always run one job.
    environment = os.environ | {'STUDY_JOBSERVER': str(pipe), 'STUDY_JOBS': '6'}
    running, done, cpus = {}, set(), None
    (work.work / 'pool-runs').touch() # batch.py leaves it a turn between its own.
    for number in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(number, lambda *_: sys.exit('stopped'))
    os.nice(19)

    def take_back(): # Tokens that nobody uses.
        try:
            return len(os.read(tokens, JOBS))
        except BlockingIOError:
            return 0

    def stand_still():
        """Nothing starts a compiler any more. When the last one has ended, tests and the switching tool are halted too."""
        while True:
            everyone = [pid for process in running for pid in study.family(process.pid)]
            study.each([pid for pid in everyone if name(pid) in STARTERS], lambda pid: os.kill(pid, signal.SIGSTOP))
            if any(name(pid) in COMPILERS for pid in everyone):
                time.sleep(.5)
                continue
            study.each(everyone, lambda pid: os.kill(pid, signal.SIGSTOP))
            compilers = [pid for process in running for pid in study.family(process.pid) if name(pid) in COMPILERS]
            if not compilers and set(everyone) == {pid for process in running for pid in study.family(process.pid)}:
                return
            go_on() # One was started in between.

    def go_on():
        for process in running:
            study.each(study.family(process.pid), lambda pid: os.kill(pid, signal.SIGCONT))

    try:
        while time.time() < end:
            for process in [p for p in running if p.poll() is not None]:
                step = running.pop(process)
                done.add(step) # Whatever became of it, it is not tried twice.
                if step[0] == 'candidate':
                    work.record(step[1], switched_with=commit)
                if step[0] == 'switch' and process.returncode == 0 and step[2] in work.state(step[1]).get('switched', {}):
                    work.change(step[1], lambda state: finish_switch(state, step[2]))
                print(time.strftime('%H:%M:%S'), *step, 'ends', process.returncode, flush=True)
            if (work.work / 'retry').exists(): # Somebody made this file after a repair.
                (work.work / 'retry').unlink()
                done.clear()
            found = [step for package in packages for step in steps(work, package, commit)]
            known = {package for package in packages if 'profile' in work.state(package)}
            ready = [step for step in found if step[0] != 'profile' and step not in done and step not in running.values()]
            ready.sort(key=lambda step: 0 if step[1] in known or step[0] == 'calibrate' else 1 if step[0] == 'candidate' else 2) # Otherwise in the order of the packages.
            if not running and not ready:
                study.turn.give()
                if all(step in done for step in found):
                    return
                time.sleep(5)
                continue
            if study.turn.file and (study.quiet_time() or time.monotonic() - study.turn.since > TURN and study.lock_users(study.BUILD_LOCK)[1]):
                stand_still()
                study.turn.pass_on()
                go_on()
            study.turn.take()
            while ready and len(running) < AT_ONCE and (len(running) < 2 or study.memory()[0]['available_mb'] > 20480):
                step = ready.pop(0)
                print(time.strftime('%H:%M:%S'), *step, flush=True)
                running[subprocess.Popen([sys.executable, study.HERE / 'study.py', step[0], '--until', until, work.work, *step[1:]], env=environment)] = step
                cpus = None
            wanted = study.FEW if study.measuring() else study.ALL
            if wanted == study.FEW:
                held += take_back()
            elif held:
                held -= os.write(tokens, b'+' * held)
            if wanted != cpus or wanted == study.FEW:
                for process in running:
                    study.each(study.family(process.pid), lambda pid: os.sched_setaffinity(pid, wanted))
                cpus = wanted
            time.sleep(1)
    finally:
        for process in running:
            for pid in reversed(study.family(process.pid)):
                study.each([pid], lambda pid: os.kill(pid, signal.SIGTERM))
                study.each([pid], lambda pid: os.kill(pid, signal.SIGCONT))
        study.turn.give()
        pipe.unlink()
        (work.work / 'pool-runs').unlink(missing_ok=True)
        print('left:', *(' '.join(step) for step in running.values()), sep='\n  ', flush=True)


if __name__ == '__main__':
    main()
