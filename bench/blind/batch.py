#!/usr/bin/env python3
"""Times the projects of FIELDS.md, several programs at once, each on a physical core of its own, but only where that does not change the times.

    batch.py DIR HH:MM LANES [PACKAGE...]      without packages: all that are ready, also those that get ready meanwhile, after the profiles that are due

A block is one round of one program: all builds of the project back to back, in random order, on the same core. So the runs that are compared
share the core, and what the other cores do at the time. A block counts only if it stayed on the same group of cores (96 or 32 MB of L3), at most 1 MB was
swapped, and the processors without a lane, the other thread of each lane's core among them, were quiet. If not, it is repeated, up to three times.

std also runs once alone for each program, target and group of cores. If the median of std beside other programs is not within 5% of that, all blocks of the
program made beside others are left out, and it is timed again with nothing beside it. That looks at the times of std only, never at a speedup.

While pool.py runs, about two minutes of a turn are lent to it for its builds. Both locks are given up between blocks after about seven minutes. Results of finished blocks are kept in times/PACKAGE.jsonl, so this can be stopped and started again.
"""
import collections, contextlib, csv, fcntl, json, os, pathlib, random, statistics, sys, tempfile, threading, time
import pool, study

ROUNDS, TURN, FIRST_CPU, TRIES = 10, 420, 2, 4
PAGES = 256 # Of 4 KB, that may be swapped during a run. Idle programs that wake up need a few.
TIME, BUILD = 480, 85 # Seconds of a turn for everything, and for pool.py, before its compilers have to end.
CLOSE, EARLY = .05, 3 # How far std may be from its time alone, and after how many blocks that is looked at first.
STD = [('cxx20-v3', ''), ('cxx20-zn5', '')]


def used():
    rows = [line.split() for line in open('/proc/stat') if line.startswith('cpu') and line[3] != ' ']
    return {int(r[0][3:]): (sum(map(int, r[1:9])) - int(r[4]) - int(r[5])) / os.sysconf('SC_CLK_TCK') for r in rows}


class Lane(threading.Thread):
    def __init__(self, work, number, lanes, blocks, lock, stop):
        super().__init__(daemon=True)
        self.work, self.number, self.cpu, self.blocks, self.lock, self.stop = work, number, FIRST_CPU + 2 * number, blocks, lock, stop
        self.free = set(range(os.cpu_count())) - {FIRST_CPU + 2 * n for n in range(lanes)} - {0, 1} # This program itself runs on 0 and 1.

    def once(self, package, job, build, copy, rng):
        place = study.fresh_copy(self.work, package, build, f'{copy}-{self.number}')
        with tempfile.TemporaryDirectory(dir='/dev/shm') as scratch:
            output = pathlib.Path(scratch) / 'output'
            output.touch()
            inputs = study.inputs_folder(self.work, package)[1] # With a layer of its own in memory, because BamTools writes beside its input.
            binds = ['--overlay-src', inputs, '--tmp-overlay', '/study/inputs', '--dir', '/study/scratch', '--bind', place, '/study/build', '--bind', output, '/study/output']
            (memory, swapped), before, start = study.memory(), used(), time.monotonic()
            done = study.sandbox(self.work, package, build, 'python3 -I /study/timer.py', binds=binds, input=json.dumps(job | {'padding': rng.randrange(4096)}), limit=900, discard=True)
            now, took = used(), time.monotonic() - start
            others = sum(now[cpu] - before[cpu] for cpu in self.free)
            if done.returncode:
                return {'error': done.stderr[-500:]}, True
            facts = json.loads(done.stdout.splitlines()[-1])
            value = None if facts['failed'] else study.measured(job, facts, output.read_text(errors='replace'))
            pages = study.memory()[1] - swapped
            self.why = f'{others / took:.1f} other cores, {pages} pages swapped' if others > .5 * took + .3 or pages > PAGES else ''
            return facts | memory | {'value': value, 'other_cores': round(others / took, 2)}, not self.why

    def block(self, package, job, number, builds):
        rng = random.Random(f"{package} {job['name']} {number}")
        for attempt in range(TRIES):
            group, rows, good = study.cache_group(self.work), [], True
            for build, copy in rng.sample(builds, len(builds)):
                facts, quiet = self.once(package, job, build, copy, rng)
                rows.append({'package': package, 'program': job['name'], 'build': build + copy, 'round': number, 'l3_mb': group, 'lanes': self.stop.lanes} | facts)
                good &= quiet
                if not good:
                    break
            if good:
                if (now := study.cache_group(self.work)) == group:
                    return rows
                self.why = f'from {group} to {now} MB of L3'
            if time.monotonic() > self.stop.at:
                break
            time.sleep(2)
        return []

    def run(self):
        os.sched_setaffinity(0, {self.cpu})
        while True:
            with self.lock:
                if time.monotonic() > self.stop.at or not self.blocks:
                    return
                package, job, number, builds = self.blocks.pop()
            try:
                rows = self.block(package, job, number, builds)
            except Exception as error:
                print(package, job['name'], number, repr(error)[:300], flush=True)
                continue
            with self.lock:
                if rows:
                    with (self.work.folder('times') / f'{table(package, builds)}.jsonl').open('a') as file:
                        file.write(json.dumps(rows) + '\n')
                else:
                    print(package, job['name'], number, 'disturbed:', self.why, flush=True)


class stop:
    at, lanes = 0, 0


def table(package, builds):
    """The extra build of a project, which is not part of the study, has a table of its own."""
    names = {build for build, _ in builds}
    return f'{package}-algorithms' if 'algorithms-zn5' in names else f'{package}-relaxed' if 'relaxed-zn5' in names and 'compliant-zn5' not in names else package


def known(work, package):
    path = work.folder('times') / f'{package}.jsonl'
    return [json.loads(line) for line in path.open()] if path.exists() else []


class Program:
    """One program of a project with the blocks it has so far."""
    def __init__(self, package, job, builds, blocks, lanes):
        self.package, self.job, self.builds = package, job, builds
        blocks = [rows for rows in blocks if rows[0]['program'] == job['name']]
        self.alone = {rows[0]['l3_mb']: {row['build']: row.get('value') for row in rows} for rows in blocks if rows[0]['round'] == 'alone'}
        self.beside = {rows[0]['round']: rows for rows in blocks if rows[0]['round'] != 'alone' and rows[0]['lanes'] > 1}
        self.single = {rows[0]['round']: rows for rows in blocks if rows[0]['round'] != 'alone' and rows[0]['lanes'] == 1}
        self.off = lanes == 1 or self.disturbs()
        self.unchecked = [n for n, rows in self.beside.items() if rows[0]['l3_mb'] not in self.alone]
        self.missing = [n for n in range(ROUNDS) if n not in (self.single if self.off else self.beside)]
        self.done = not self.missing and (self.off or not self.unchecked)

    def disturbs(self):
        """Whether std takes another time beside other programs than alone."""
        times = collections.defaultdict(list)
        for rows in self.beside.values():
            for row in rows:
                if row['build'].startswith('cxx20') and row.get('value'):
                    times[row['l3_mb'], row['build'].removesuffix('-again')].append(row['value'])
        for (group, build), values in times.items():
            if group in self.alone and (len(values) >= 2 * EARLY or len(self.beside) == ROUNDS):
                alone = self.alone[group].get(build)
                if not alone or abs(statistics.median(values) / alone - 1) > CLOSE:
                    return True
        return False

    def counted(self):
        return [row for rows in (self.single if self.off else self.beside).values() for row in rows]


def blocking(steps):
    """The study ends early, at 16:00 on 30 December 2026. In its last hour a project is timed with the builds that it has, if only relaxed ones are missing."""
    return [step for step in steps if time.strftime('%H') < '15' or 'relaxed' not in step[-1]]


def ready(work):
    """The projects with enough STL that are switched and built, without timings, in the order of pool.py."""
    commit = (work.work / 'tool' / 'commit').read_text().strip()
    rows = sorted((r for r in csv.DictReader((study.HERE / 'fields.csv').open()) if r['verdict'] == 'yes'), key=lambda r: int(r['cxx_lines']))
    states = {r['package']: work.state(r['package']) for r in rows}
    return [p for p, s in states.items() if 'profile' in s and not s['profile']['fails'] and not blocking(pool.steps(work, p, commit)) and not (work.work / 'times' / f'{p}.csv').exists()
            and any(s['builds'].get(f'{kind}-{target}', {}).get('result') == 'ok' for kind in study.SWITCHES for target in study.TARGETS)]


def programs(work, package, lanes):
    state = work.state(package)
    builds = [(b, '') for b in study.BUILDS if state['builds'].get(b, {}).get('result') == 'ok'] + [('cxx20-v3', '-again'), ('cxx20-zn5', '-again')]
    blocks = known(work, package)
    return [Program(package, job, builds, blocks, lanes) for job in study.workload(package)]


def later_programs(work, lanes):
    """The relaxed builds of a project that was timed without them, beside std once more."""
    found = []
    for package in pool.AGAIN:
        path, builds = work.work / 'times' / f'{package}.csv', [(f'{kind}-{target}', again) for target in study.TARGETS for kind, again in (('cxx20', ''), ('relaxed', ''), ('cxx20', '-again'))]
        if path.exists() and 'relaxed' not in path.read_text() and not (work.work / 'times' / f'{package}-relaxed.csv').exists() and all(
                work.state(package)['builds'].get(f'relaxed-{target}', {}).get('tests') for target in study.TARGETS):
            programs = [Program(package, job, builds, known(work, f'{package}-relaxed'), lanes) for job in study.workload(package)]
            if all(p.done for p in programs):
                write(work, package, programs)
            else:
                found += programs
    return [p for p in found if not p.done]


def extra_programs(work):
    """Always alone, and after the others."""
    found = []
    for package in study.EXTRA:
        builds = [(f'{kind}-{target}', again) for target in study.TARGETS for kind, again in (('cxx20', ''), ('algorithms', ''), ('cxx20', '-again'))]
        if all(work.state(package).get('builds', {}).get(f'algorithms-{target}', {}).get('result') == 'ok' for target in study.TARGETS) and (work.work / 'times' / f'{package}.csv').exists():
            found += [Program(package, job, builds, known(work, table(package, builds)), 1) for job in study.workload(package)]
    return found


def write(work, package, found):
    fields = ['package', 'program', 'build', 'round', 'value', 'wall', 'cpu', 'peak_kb', 'failed', 'output', 'l3_mb', 'lanes', 'other_cores', 'available_mb', 'swap_used_mb', 'error']
    with (work.folder('times') / f'{table(package, found[0].builds)}.csv').open('w', newline='') as file:
        writer = csv.DictWriter(file, fields, lineterminator='\n', extrasaction='ignore')
        writer.writeheader()
        writer.writerows(row for program in found for row in program.counted())
    study.shutil.rmtree(work.work / 'fresh' / package, ignore_errors=True)
    print(time.strftime('%H:%M:%S'), package, 'done, alone:', *([p.job['name'] for p in found if p.off] or ['none']), flush=True)


def run_lanes(work, lanes, blocks):
    stop.lanes, lock = lanes, threading.Lock()
    threads = [Lane(work, n, lanes, blocks, lock, stop) for n in range(min(lanes, len(blocks)))]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()


def one_turn(work, lanes, todo, rng):
    first = todo[0]
    if first.off: # Alone, with the others of its project that need it.
        blocks = [(p.package, p.job, n, p.builds) for p in todo if p.off and p.package == first.package for n in p.missing]
        rng.shuffle(blocks)
        return run_lanes(work, 1, blocks)
    os.sched_setaffinity(0, {FIRST_CPU})
    group = study.cache_group(work)
    os.sched_setaffinity(0, {0, 1})
    window = [p for p in todo if not p.off and p.missing][:2 * lanes]
    run_lanes(work, 1, [(p.package, p.job, 'alone', STD) for p in reversed(todo) if not p.off and group not in p.alone and
                        (p in window or any(p.beside[n][0]['l3_mb'] == group for n in p.unchecked))])
    blocks = [(p.package, p.job, n, p.builds) for p in window for n in p.missing]
    if not blocks: # Only blocks are left whose group of cores did not come back. They are made again.
        blocks = [(p.package, p.job, n, p.builds) for p in todo if not p.off for n in p.unchecked]
    rng.shuffle(blocks)
    run_lanes(work, lanes, blocks)


def to_time(work, named, lanes):
    """The programs that need more timings. Writes the table of each project that has all."""
    todo = []
    for package in named or ready(work):
        found = programs(work, package, lanes)
        if all(p.done for p in found) and not (work.work / 'times' / f'{package}.csv').exists():
            write(work, package, found)
        todo += [p for p in found if not p.done]
    more = [] if named else extra_programs(work)
    if more and all(p.done for p in more) and not (work.work / 'times' / f'{table(more[0].package, more[0].builds)}.csv').exists():
        write(work, more[0].package, more)
    return todo + ([] if named else later_programs(work, lanes)) + [p for p in more if not p.done]


def to_profile(work):
    commit = (work.work / 'tool' / 'commit').read_text().strip()
    return [row['package'] for row in csv.DictReader((study.HERE / 'fields.csv').open()) if row['verdict'] == 'yes' and ('profile', row['package']) in pool.steps(work, row['package'], commit)]


def pool_runs(work):
    try:
        return os.path.exists(f"/proc/{int((work.work / 'pool-runs').read_text())}")
    except (OSError, ValueError):
        return False


def lend(work, seconds):
    """Lets pool.py build in this turn, and waits until it stands still again."""
    lent, wants, stands = (work.work / name for name in ('lent', 'wants', 'stands'))
    stands.unlink(missing_ok=True)
    lent.touch()
    end = time.monotonic() + seconds
    try:
        while time.monotonic() < end and wants.exists() and pool_runs(work):
            time.sleep(1)
    finally:
        lent.unlink()
    while not stands.exists() and pool_runs(work) and time.monotonic() < end + 150:
        time.sleep(.5)


def turns(work):
    """How many turns to take in a row. After more than one, everybody who waited has a turn before the next."""
    path = work.work / 'turns'
    return int(path.read_text()) if path.exists() else 1


def main():
    work, until, lanes, named = study.Study(pathlib.Path(sys.argv[1]).resolve()), sys.argv[2], int(sys.argv[3]), sys.argv[4:]
    end = time.mktime(time.strptime(time.strftime('%Y-%m-%d ') + until, '%Y-%m-%d %H:%M'))
    os.environ.setdefault('STUDY_QUIET', str(work.work / 'quiet')) # The times when nothing may run.
    rng = random.Random()
    os.sched_setaffinity(0, {0, 1})
    built = True # Turns for builds and for timings alternate, if there is something for both.
    while time.time() < end:
        todo, profiles = to_time(work, named, lanes), [] if named else to_profile(work)
        if not todo and not profiles and not pool_runs(work):
            break
        if study.quiet_time() or not todo and not profiles and not (work.work / 'wants').exists():
            time.sleep(10)
            continue
        with open(study.BENCH_LOCK, 'a') as bench, open(study.BUILD_LOCK, 'a') as build:
            fcntl.flock(bench, fcntl.LOCK_EX) # In this order, as everyone does.
            fcntl.flock(build, fcntl.LOCK_EX)
            if study.quiet_time():
                continue
            try:
                study.wait_until_quiet()
            except SystemExit as error:
                print(time.strftime('%H:%M:%S'), error, flush=True)
            else:
                for _ in range(turns(work)):
                    began = time.monotonic()
                    stop.at = min(began + TURN, time.monotonic() + end - time.time(), time.monotonic() + study.until_quiet())
                    if profiles := [] if named else to_profile(work): # Also those that got ready while this waited.
                        os.sched_setaffinity(0, range(os.cpu_count()))
                        study.profile_all(work, profiles, contextlib.nullcontext())
                        os.sched_setaffinity(0, {0, 1})
                    before, timed = time.monotonic(), bool(profiles)
                    if time.time() > end - 120 or study.until_quiet() < 120:
                        break
                    todo, room = to_time(work, named, lanes), min(TIME - (time.monotonic() - began), end - time.time() - 110, study.until_quiet() - 110)
                    if todo and (built or not (work.work / 'wants').exists() or not pool_runs(work)) and time.monotonic() < stop.at:
                        built = False
                        one_turn(work, lanes, todo, rng)
                        todo = to_time(work, named, lanes)
                        room -= time.monotonic() - before
                        timed = True
                    if (work.work / 'wants').exists() and pool_runs(work) and room > 60:
                        built = True
                        lend(work, min(room, BUILD))
                    if not timed:
                        break
        print(time.strftime('%H:%M:%S'), 'left:', *(f"{p.package}/{p.job['name']}:{len(p.missing)}{'a' if p.off else ''}" for p in todo), flush=True)
        time.sleep(1)
        study.let_others(study.BENCH_LOCK, everybody=turns(work) > 1)


if __name__ == '__main__':
    main()
