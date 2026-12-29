#!/usr/bin/env python3
"""Times the projects of FIELDS.md, several programs at once, each on a physical core of its own.

    batch.py DIR HH:MM LANES PACKAGE...

A block is one round of one program: all builds of the project back to back, in random order, on the same core. So the runs that are compared
share the core, and what the other cores do at the time. A block counts only if it stayed on the same group of cores (96 or 32 MB of L3), nothing was
swapped, and the processors without a lane, the other thread of each lane's core among them, were quiet. If not, it is repeated, up to three times.
Both locks are given up between blocks after at most five minutes. Results of finished blocks are kept in times/PACKAGE.jsonl, so this can be stopped and started again.
"""
import csv, fcntl, json, os, pathlib, random, sys, tempfile, threading, time
import study

ROUNDS, TURN, FIRST_CPU, TRIES = 10, 200, 2, 4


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
            binds = study.inputs_folder(self.work, package) + ['--bind', place, '/study/build', '--bind', output, '/study/output']
            (memory, swapped), before, start = study.memory(), used(), time.monotonic()
            done = study.sandbox(self.work, package, build, 'python3 -I /study/timer.py', binds=binds, input=json.dumps(job | {'padding': rng.randrange(4096)}), limit=900, discard=True)
            now, took = used(), time.monotonic() - start
            others = sum(now[cpu] - before[cpu] for cpu in self.free)
            if done.returncode:
                return {'error': done.stderr[-500:]}, True
            facts = json.loads(done.stdout.splitlines()[-1])
            value = None if facts['failed'] else study.measured(job, facts, output.read_text(errors='replace'))
            return facts | memory | {'value': value, 'other_cores': round(others / took, 2)}, others <= 1.5 * took + .3 and study.memory()[1] == swapped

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
            if good and study.cache_group(self.work) == group:
                return rows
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
                    with (self.work.folder('times') / f'{package}.jsonl').open('a') as file:
                        file.write(json.dumps(rows) + '\n')
                else:
                    print(package, job['name'], number, 'disturbed', flush=True)


class stop:
    at, lanes = 0, 0


def known(work, package):
    path = work.folder('times') / f'{package}.jsonl'
    return [json.loads(line) for line in path.open()] if path.exists() else []


def main():
    work, until, lanes, packages = study.Study(pathlib.Path(sys.argv[1]).resolve()), sys.argv[2], int(sys.argv[3]), sys.argv[4:]
    end = time.mktime(time.strptime(time.strftime('%Y-%m-%d ') + until, '%Y-%m-%d %H:%M'))
    stop.lanes, blocks = lanes, []
    for package in packages:
        state = work.state(package)
        builds = [(b, '') for b in study.BUILDS if state['builds'].get(b, {}).get('result') == 'ok'] + [('cxx20-v3', '-again'), ('cxx20-zn5', '-again')]
        have = {(rows[0]['program'], rows[0]['round']) for rows in known(work, package)}
        blocks += [(package, job, number, builds) for job in study.workload(package) for number in range(ROUNDS) if (job['name'], number) not in have]
    random.Random(29).shuffle(blocks)
    lock = threading.Lock()
    os.sched_setaffinity(0, {0, 1})
    while blocks and time.time() < end:
        if study.quiet_time():
            time.sleep(10)
            continue
        with open(study.BENCH_LOCK, 'a') as bench, open(study.BUILD_LOCK, 'a') as build:
            fcntl.flock(bench, fcntl.LOCK_EX) # In this order, as everyone does.
            fcntl.flock(build, fcntl.LOCK_EX)
            try:
                study.wait_until_quiet()
            except SystemExit as error:
                print(time.strftime('%H:%M:%S'), error, flush=True)
                continue
            stop.at = min(time.monotonic() + TURN, time.monotonic() + end - time.time())
            threads = [Lane(work, n, lanes, blocks, lock, stop) for n in range(lanes)]
            for thread in threads:
                thread.start()
            for thread in threads:
                thread.join()
        print(time.strftime('%H:%M:%S'), len(blocks), 'blocks left', flush=True)
        time.sleep(3)
    fields = ['package', 'program', 'build', 'round', 'value', 'wall', 'cpu', 'peak_kb', 'failed', 'output', 'l3_mb', 'lanes', 'other_cores', 'available_mb', 'swap_used_mb', 'error']
    for package in packages:
        with (work.folder('times') / f'{package}.csv').open('w', newline='') as file:
            writer = csv.DictWriter(file, fields, lineterminator='\n', extrasaction='ignore')
            writer.writeheader()
            writer.writerows(row for rows in known(work, package) for row in rows)
        study.shutil.rmtree(work.work / 'fresh' / package, ignore_errors=True)


if __name__ == '__main__':
    main()
