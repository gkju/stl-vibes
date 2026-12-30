#!/usr/bin/env python3
"""Builds, switches and tests the projects of FIELDS.md, many at once, under one turn of the build lock.

    pool.py DIR HH:MM

Each part of a project starts as soon as it can: the original, both C++20 builds, both switches, and then the switched builds for the other target, each
with its tests. All share 32 compilers through a jobserver. The profile is made by batch.py. A project waits for it after the original, and stops there if it does
not reach 10%.

It builds while batch.py or builder.py, which have both locks then, lend it a turn, for about two minutes so that nobody's timings wait long, or while nobody holds or wants the bench lock. When that ends, everything but the
running compilers is halted. When the last one has ended, or after 40 seconds, when those that still run are stopped, the lock is given up. At HH:MM everything stops. A build that was not finished goes on from there the next time.
"""
import array, csv, fcntl, os, pathlib, signal, subprocess, sys, termios, time
import study

SWITCHES = 2 # At once, because each takes up to 7 GB, also while it stands still.
AT_ONCE, JOBS, TURN, LATE = 12, 32, 85, 40
COMPILERS = {'cc1plus', 'cc1', 'as', 'ld', 'ld.bfd', 'ld.gold', 'collect2', 'lto1', 'lto-wrapper', 'g++', 'gcc', 'c++', 'cc', 'ldc2', 'ldmd2', 'ar', 'ranlib', 'sleep'} # The last because cxx.sh waits for memory with it.


def name(pid):
    """The program of a process that still runs."""
    try:
        before, after = open(f'/proc/{pid}/stat').read().rsplit(')', 1)
        return '' if after.split()[0] in 'ZX' else before.split('(', 1)[1]
    except OSError:
        return ''


AGAIN = {'bamtools', 'ceres-solver', 'binaryen'} # Switched first by a tool that read them as an older standard than C++20.


def steps(work, package, commit):
    """What can be done for a project now, as the arguments of study.py, 'profile' among them. Nothing if it is done, or stuck."""
    known = work.state(package)
    builds, switched = known.get('builds', {}), known.get('switched', {}) if known.get('switched_with') == commit else {}
    if 'outcome' in known or known.get('profile', {}).get('fails'):
        return []
    if builds.get('original-v3', {}).get('result') != 'ok':
        return [] if (work.work / 'no-new').exists() else [('candidate', package)]
    if 'dropped' not in known:
        return [('calibrate', package)]
    if 'profile' not in known:
        return [('profile', package)]
    found = [] if 'tests' in builds['original-v3'] else [('build', package, 'original-v3')]
    found += [('build', package, f'cxx20-{target}') for target in study.TARGETS if f'cxx20-{target}' not in builds]
    if study.specification(package).get('test_script'):
        found += [('test', package, build) for build, facts in builds.items() if facts['result'] == 'ok' and not facts.get('tests')
                  and (build.split('-')[0] not in study.SWITCHES or package not in AGAIN or switched.get(build.split('-')[0], {}).get('tool'))] # The later tool still writes its source.
    if (work.work / 'tool-next').exists() and not (work.work / 'tool' / 'pointers').exists():
        return found + ([('tool', 'tool-next')] if package == 'bamtools' else [])
    if builds.get('cxx20-v3', {}).get('result') == 'ok':
        for kind in study.SWITCHES:
            if package in AGAIN and switched.get(kind, {}).get('finished') and not switched[kind].get('tool'):
                found.append(('recheck', package, kind))
            elif not switched.get(kind, {}).get('finished'):
                found.append(('switch', package, kind))
            elif builds.get(f'{kind}-v3', {}).get('result') == 'ok' and f'{kind}-zn5' not in builds:
                found.append(('build', package, f'{kind}-zn5'))
    if package in study.EXTRA and not found and 'algorithms-zn5' not in builds and (work.work / 'tool-later' / 'include').exists():
        found = [('extra', package) if (work.work / 'tool-later' / 'ready').exists() else ('tool', 'tool-later')]
    return found


def finish_switch(state, kind):
    state['switched'][kind]['finished'] = True


def main():
    work, until = study.Study(pathlib.Path(sys.argv[1]).resolve()), sys.argv[2]
    os.environ.setdefault('STUDY_QUIET', str(work.work / 'quiet')) # The times when nothing may run.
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
    running, done, cpus, starved = {}, set(), None, 0
    lent, wants, stands, mode = work.work / 'lent', work.work / 'wants', work.work / 'stands', None
    (work.work / 'pool-runs').write_text(str(os.getpid()))
    for number in (signal.SIGTERM, signal.SIGHUP):
        signal.signal(number, lambda *_: sys.exit('stopped'))
    os.nice(19)

    def unused():
        count = array.array('i', [0])
        fcntl.ioctl(tokens, termios.FIONREAD, count)
        return count[0]

    def take_back(): # Tokens that nobody uses.
        try:
            return len(os.read(tokens, JOBS))
        except BlockingIOError:
            return 0

    def stand_still():
        """Halts everything but the compilers that run, and those as they end. A step with one that needs more than LATE seconds is stopped, and goes on in the next turn."""
        start = time.monotonic()
        while True:
            everyone = {process: study.family(process.pid) for process in running}
            study.each([pid for pids in everyone.values() for pid in pids if name(pid) not in COMPILERS], lambda pid: os.kill(pid, signal.SIGSTOP))
            busy = [process for process, pids in everyone.items() if any(name(pid) in COMPILERS - {'sleep'} for pid in pids)]
            if not busy:
                time.sleep(.2)
                if {pid for pids in everyone.values() for pid in pids} >= {pid for process in running for pid in study.family(process.pid)}:
                    return print(time.strftime('%H:%M:%S'), 'stands still after', round(time.monotonic() - start), 's', flush=True)
            elif time.monotonic() - start > LATE:
                for process in busy:
                    print(time.strftime('%H:%M:%S'), *running.pop(process), 'is stopped until the next turn', flush=True)
                    study.each(reversed(everyone[process]), lambda pid: os.kill(pid, signal.SIGKILL))
                    process.wait()
            time.sleep(.3)

    def go_on():
        for process in running:
            study.each(study.family(process.pid), lambda pid: os.kill(pid, signal.SIGCONT))

    own, since = open(study.BUILD_LOCK, 'a'), 0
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
            ready.sort(key=lambda step: 0 if step[1] in known or step[0] in ('calibrate', 'tool') else 1 if step[0] == 'candidate' else 2) # Otherwise in the order of the packages.
            if any(step[1] in known and step[0] != 'test' for step in [*ready, *running.values()]): # Those that can be timed soon come first.
                ready = [step for step in ready if step[0] != 'candidate']
            if any(step[0] in ('switch', 'recheck', 'build') for step in [*ready, *running.values()]):
                ready = [step for step in ready if step[0] not in ('tool', 'extra')]
            if running or ready:
                wants.touch()
            else:
                wants.unlink(missing_ok=True)
                if all(step in done for step in found):
                    return
            # It works while batch.py lends it a part of its turn, or while nobody wants to measure and nobody else to build.
            bench, build = study.lock_users(study.BENCH_LOCK), study.lock_users(study.BUILD_LOCK)
            if mode == 'lent' and not lent.exists() or mode == 'own' and (bench[0] or study.quiet_time() or not (running or ready) or time.monotonic() - since > TURN and build[1]):
                stand_still()
                if mode == 'own':
                    fcntl.flock(own, fcntl.LOCK_UN)
                mode = None
                stands.touch()
                continue
            if not mode:
                if lent.exists():
                    mode = 'lent'
                elif not (bench[0] or bench[1] or build[0] or build[1] or study.quiet_time()) and (running or ready):
                    try:
                        fcntl.flock(own, fcntl.LOCK_EX | fcntl.LOCK_NB)
                        mode = 'own'
                    except BlockingIOError:
                        pass
                if not mode:
                    if not lent.exists():
                        stands.touch()
                    time.sleep(2)
                    continue
                stands.unlink(missing_ok=True)
                print(time.strftime('%H:%M:%S'), 'builds,', mode, 'turn', flush=True)
                since = time.monotonic()
                go_on()
            while ready and len(running) < AT_ONCE and (len(running) < 2 or study.memory()[0]['available_mb'] > 20480):
                step = next((step for step in ready if step[0] not in ('switch', 'recheck', 'extra') or sum(other[0] in ('switch', 'recheck', 'extra') for other in running.values()) < SWITCHES), None)
                if not step:
                    break
                ready.remove(step)
                print(time.strftime('%H:%M:%S'), *step, flush=True)
                running[subprocess.Popen([sys.executable, study.HERE / 'study.py', step[0], '--until', until, work.work, *step[1:]], env=environment | ({'STUDY_JOBS': str(JOBS // SWITCHES - 2)} if step[0] in ('switch', 'recheck', 'extra') else {}))] = step
                cpus = None
            wanted = study.ALL
            if wanted == study.FEW:
                held += take_back()
            elif held:
                held -= os.write(tokens, b'+' * held)
            # A build that was stopped takes its tokens with it. So if there are none left although few compilers run, one is added.
            few = wanted == study.ALL and not unused() and sum(name(pid) in ('g++', 'gcc', 'c++', 'cc') for process in running for pid in study.family(process.pid)) < JOBS * 2 // 3
            starved = starved + 1 if few else 0
            if starved > 10:
                os.write(tokens, b'+')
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
        own.close()
        for path in (pipe, wants, work.work / 'pool-runs'):
            path.unlink(missing_ok=True)
        stands.touch()
        print('left:', *(' '.join(step) for step in running.values()), sep='\n  ', flush=True)


if __name__ == '__main__':
    main()
