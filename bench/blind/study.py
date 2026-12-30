#!/usr/bin/env python3
"""Builds, switches, tests and times the drawn projects. README.md has the rules.

    study.py root DIR                       make the root folder that everything runs in
    study.py tool DIR REPOSITORY COMMIT     build the switching tool and take the library from one commit
    study.py candidate DIR PACKAGE...       install build dependencies in a layer, build the original
    study.py dependencies DIR PACKAGE...    unpack the packages that the build needs. Part of candidate, but can run ahead of it
    study.py calibrate DIR PACKAGE...       find the programs of workloads.json in the original build, and fix inputs and repetitions
    study.py profile DIR PACKAGE...         apply the filter
    study.py baseline DIR PACKAGE...        build as C++20, and run the tests of this and the original
    study.py switch DIR PACKAGE...          switch, build and test
    study.py time DIR PACKAGE...            time all builds of the projects
    study.py shell DIR PACKAGE BUILD CMD    run a command in a build, to find out how a workload is started

Third-party code runs only in the sandbox: no network, no home folder, no access outside DIR.
"""
import argparse, concurrent.futures, fcntl, json, math, os, pathlib, queue, random, re, shlex, shutil, signal, statistics, subprocess, sys, tempfile, threading, time
import csv, datetime, xml.etree.ElementTree

HERE = pathlib.Path(__file__).resolve().parent
BASE = 'https://cdimage.ubuntu.com/ubuntu-base/releases/26.04/release/ubuntu-base-26.04-base-amd64.tar.gz'
KEYRING = '/usr/share/keyrings/ubuntu-archive-keyring.gpg'
# What a candidate has to meet, see README.md.
FILTER = {'busy': lambda x: x >= .9, 'kernel': lambda x: x <= .25, 'bandwidth': lambda x: x < .5, 'stl_share': lambda x: x >= .1}
# Beside other work, the first two are measured again alone unless they are clearly met.
FILTER_AGAIN = {'busy': .9, 'bandwidth': .25}
LINES = 'r100000865:u' # l2_fill_rsp_src.dram_io_near, by its number because the sandbox has no list of names.
TARGETS = {'v3': '-march=x86-64-v3', 'zn5': '-march=znver5'}
SWITCHES = {'compliant': ['--stable-only'], 'relaxed': []}
EXTRA = {'mold'} # Outside the study, see FIELDS.md: also switched by a later version, which knows std::ranges, as the builds algorithms-*.
BUILDS = ['original-v3'] + [f'{source}-{target}' for source in ('cxx20', *SWITCHES) for target in TARGETS]
BUILD_LIMIT, TOOL_LIMIT, TEST_LIMIT = 2 * 3600, 3600, 1800
FEATURE = re.compile(r'(BUILD|ENABLE|WITH|RUN).*((?<!LA)TEST|BENCH)|(TEST|BENCH)\w*(BUILD|ENABLE)|(^|_)(TESTS?|TESTING|UNIT_?TESTS|BENCHMARKS?|BENCH)$', re.I)
NOT_FEATURE = re.compile(r'COVERAGE|FUZZ|INSTALL|PYTHON|VALGRIND|SANITI|DISABLE|(^|_)NO_|SKIP|GPU|CUDA|EXTERNAL|SYSTEM|MANUAL|NETWORK|ONLINE|MINIMAL|ONLY|BATCHED|ANDROID|WASM', re.I)


class Study:
    def __init__(self, work):
        self.work = work

    def folder(self, *parts):
        path = self.work.joinpath(*parts)
        path.mkdir(parents=True, exist_ok=True)
        return path

    def state(self, package):
        path = self.folder('state') / f'{package}.json'
        return json.loads(path.read_text()) if path.exists() else {}

    def change(self, package, act):
        """Several steps of a project can run at once, so nobody reads between another's reading and writing."""
        path = self.folder('state') / f'{package}.json'
        with open(self.folder('state') / f'.{package}.lock', 'a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            state = self.state(package)
            act(state)
            new = path.with_suffix(f'.{os.getpid()}')
            new.write_text(json.dumps(state, indent=1))
            new.replace(path)
        return state

    def record(self, package, **facts):
        return self.change(package, lambda state: state.update(facts))

    def record_in(self, package, group, name, facts):
        return self.change(package, lambda state: state.setdefault(group, {}).update({name: facts}))

    def forget(self, package, name):
        self.change(package, lambda state: state.pop(name, None))


deadline = None


def time_left():
    """Seconds until --until, when everything has to be quiet."""
    return max(1, deadline - time.time()) if deadline else math.inf


# The sandbox

def install(study, layer, below, command):
    """Runs a package manager command as a pretended root. Only the layer changes."""
    argv = ['bwrap', '--unshare-all', '--share-net', '--die-with-parent', '--uid', '0', '--gid', '0']
    for lower in below:
        argv += ['--overlay-src', study.work / 'layers' / lower]
    argv += ['--overlay', study.folder('layers', layer), study.folder('layers', '.work', layer), '/', '--dev', '/dev', '--proc', '/proc',
             '--tmpfs', '/tmp', '--ro-bind', os.path.realpath('/etc/resolv.conf'), '/etc/resolv.conf', '--clearenv', '--setenv', 'PATH', '/usr/sbin:/usr/bin',
             '--bind', study.folder('dl', 'debs'), '/var/cache/apt/archives', '--setenv', 'FAKEROOTDONTTRYCHOWN', '1', # The sandbox has no users but one.
             '--setenv', 'HOME', '/root', '--setenv', 'DEBIAN_FRONTEND', 'noninteractive', '--setenv', 'LC_ALL', 'C.UTF-8', 'bash', '-c', command]
    with open(study.folder('dl') / 'lock', 'a') as one: # They share the folder of downloaded packages.
        fcntl.flock(one, fcntl.LOCK_EX)
        return subprocess.run(argv, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=time_left() if deadline else None)


BENCH_LOCK, BUILD_LOCK = '/tmp/stl-vibes-bench.lock', '/tmp/stl-vibes-build.lock'
SLICE, LONGEST, FEW, ALL = 285, 270, {27, 29, 31}, set(range(os.cpu_count()))
PROFILE_CPUS = [2, 4, 6, 8] # One of the two threads of a core each.


def lock_users(path):
    """The processes that hold a lock, and those that wait for it. /proc/locks leaves out a lock if the process that took it has ended, as after flock 9 in a script."""
    hold, wait = set(), set()
    for entry in os.listdir('/proc'):
        try:
            for fd in os.listdir(f'/proc/{entry}/fd') if entry.isdigit() else ():
                if os.readlink(f'/proc/{entry}/fd/{fd}') == path:
                    if 'lock:' in open(f'/proc/{entry}/fdinfo/{fd}').read():
                        hold.add(int(entry))
                    elif any('locks_lock' in open(f'/proc/{entry}/task/{thread}/wchan').read() for thread in os.listdir(f'/proc/{entry}/task')):
                        wait.add(int(entry))
        except OSError: # It has ended, or belongs to somebody else.
            pass
    return hold, wait


def measuring():
    """Whether somebody may be measuring: holds the bench lock, and does not still wait for the build lock, itself or in a process that it started."""
    if 'STUDY_JOBSERVER' in os.environ: # Started by pool.py, which only runs while nobody measures.
        return False
    holders = lock_users(BENCH_LOCK)[0]
    return bool(holders) and not lock_users(BUILD_LOCK)[1] & {pid for holder in holders for pid in family(holder)}


def quiet_time():
    """Whether now is in one of the times, such as 13:00-13:20, in the file that STUDY_QUIET names. No lock is taken or kept then. The file can change at any time."""
    path = pathlib.Path(os.environ.get('STUDY_QUIET', '/nonexistent'))
    return path.exists() and any(a <= time.strftime('%H:%M') < b for a, b in re.findall(r'(\d\d:\d\d)-(\d\d:\d\d)', path.read_text()))


def until_quiet():
    """Seconds until the next of those times today."""
    path, now = pathlib.Path(os.environ.get('STUDY_QUIET', '/nonexistent')), time.localtime()
    starts = [60 * int(h) + int(m) for h, m in re.findall(r'(\d\d):(\d\d)-', path.read_text())] if path.exists() else []
    return 0 if quiet_time() else min([60 * s - 3600 * now.tm_hour - 60 * now.tm_min - now.tm_sec for s in starts if s > 60 * now.tm_hour + now.tm_min], default=math.inf)


class Turn:
    """The build lock. Others that wait for it get it after SLICE seconds, also in the middle of a build, which stands still meanwhile.

    With STUDY_YIELD=1 this never stands in line: it takes the lock only when it is free, and leaves it for a while after LONGEST seconds."""
    file, yields = None, os.environ.get('STUDY_YIELD') == '1'

    def take(self):
        if not self.file:
            file = open(BUILD_LOCK, 'a')
            while True:
                while quiet_time():
                    time.sleep(10)
                try:
                    fcntl.flock(file, fcntl.LOCK_EX | (fcntl.LOCK_NB if self.yields else 0))
                    if not quiet_time(): # It may have begun while this waited.
                        break
                    fcntl.flock(file, fcntl.LOCK_UN)
                except BlockingIOError:
                    time.sleep(random.uniform(5, 10))
            self.file, self.since = file, time.monotonic()

    def give(self):
        if self.file:
            self.file.close()
            self.file = None

    def due(self):
        held = time.monotonic() - self.since if self.file else 0
        return held and (held > SLICE and lock_users(BUILD_LOCK)[1] or self.yields and held > LONGEST or quiet_time())

    def pass_on(self):
        self.give()
        time.sleep(20 if self.yields else 1)
        let_others(BUILD_LOCK, also='batch.py\0' + str(HERE.parents[2]))
        self.take()


turn, taking_turns = Turn(), False


def let_others(path, longest=2400, also='', everybody=False):
    """After a turn: returns when somebody else had a turn at this lock, or nobody wants one. Also waits for a program of that name that already waits."""
    start, seen, idle = time.monotonic(), None, 0
    if everybody: # All that wait now have their turn, for an hour and a half at most.
        asked, had = lock_users(path)[1] - {os.getpid()}, set()
        while time.monotonic() - start < 5400 and asked:
            hold, wait = lock_users(path)
            had |= asked & hold
            asked = (asked & (hold | wait)) - (had - hold)
            time.sleep(1)
        return
    first = HERE.parents[2] / 'first' # Names a folder. If a process of that folder waits at the start, it has to have its turn.
    folder = first.read_text().strip() if path == BENCH_LOCK and first.exists() else ''

    def there(pids):
        found = set()
        for pid in pids if folder else ():
            try:
                found |= {pid} if os.readlink(f'/proc/{pid}/cwd').startswith(folder) else set()
            except OSError:
                pass
        return found

    asked = there(lock_users(path)[1])
    while time.monotonic() - start < longest and idle < 3:
        hold, wait = lock_users(path)
        ahead = also and any(also in open(f'/proc/{pid}/cmdline').read() for pid in wait if os.path.exists(f'/proc/{pid}'))
        if seen and not seen & hold and not ahead and (not asked or asked - wait and not there(hold)):
            return
        seen = seen or hold or None
        idle = 0 if hold or wait else idle + 1
        time.sleep(1)


def family(pid):
    """A process and all that it started."""
    children = {}
    for entry in os.listdir('/proc'):
        if entry.isdigit():
            try:
                children.setdefault(int(open(f'/proc/{entry}/stat').read().rsplit(')', 1)[1].split()[1]), []).append(int(entry))
            except OSError:
                pass
    found = [pid]
    for one in found:
        found += children.get(one, [])
    return found


def each(pids, act):
    for pid in pids:
        try:
            act(pid)
        except OSError:
            pass


def run(argv, limit, input=None, pause=False, **more):
    """Like subprocess.run with a limit, but takes turns with others, and stays on few processors while somebody measures."""
    if not taking_turns:
        return subprocess.run(argv, timeout=limit, **({'input': input} if input is not None else {'stdin': subprocess.DEVNULL}), **more)
    if turn.due():
        turn.pass_on()
    turn.take()
    cpus, used, last = None, 0, time.monotonic()
    process = subprocess.Popen(argv, stdin=subprocess.DEVNULL if input is None else subprocess.PIPE, **more)
    try:
        while True:
            try:
                out, err = process.communicate(input, timeout=1 if used < 5 else 3)
                return subprocess.CompletedProcess(argv, process.returncode, out, err)
            except subprocess.TimeoutExpired:
                input = None
            used, last = used + time.monotonic() - last, time.monotonic()
            if used > (limit or math.inf):
                raise subprocess.TimeoutExpired(argv, limit)
            wanted = FEW if measuring() else ALL
            if wanted != cpus:
                each(family(process.pid), lambda pid: os.sched_setaffinity(pid, wanted))
                cpus = wanted
            if pause and turn.due():
                for _ in range(3): # Until nobody is left who can start another.
                    each(family(process.pid)[1:], lambda pid: os.kill(pid, signal.SIGSTOP))
                turn.pass_on()
                each(family(process.pid)[1:], lambda pid: os.kill(pid, signal.SIGCONT))
                last = time.monotonic()
    finally:
        if process.poll() is None:
            process.kill()
            process.communicate()


def sandbox(study, package, build, command, *, layers=(), binds=(), env={}, limit=None, log=None, input=None, pause=False, discard=False):
    """Runs a command in the folders of a build, as /study/src and /study/build whatever the build, so that no path differs."""
    place, source = ('builds', package, build), source_of(study, package, build)
    argv = ['bwrap', '--unshare-all', '--die-with-parent', '--uid', '1000', '--gid', '1000']
    for layer in ('base', 'packages', *layers, f'deps/{package}'):
        argv += ['--overlay-src', study.work / 'layers' / layer]
    argv += ['--tmp-overlay', '/', '--dev', '/dev', '--proc', '/proc', '--tmpfs', '/tmp', '--dir', '/study/home',
             '--overlay-src', source, *(['--overlay-src', study.folder(*place, 'written'), '--tmp-overlay'] if discard else ['--overlay', study.folder(*place, 'written'), study.folder(*place, '.work')]), '/study/src',
             '--bind', study.folder(*place, 'out'), '/study/build', '--ro-bind', HERE / 'timer.py', '/study/timer.py']
    if 'STUDY_JOBSERVER' in os.environ: # Made by pool.py, for the builds that run at once.
        argv += ['--bind', os.environ['STUDY_JOBSERVER'], '/study/jobs']
        env = env | {'MAKEFLAGS': '-j32 --jobserver-auth=fifo:/study/jobs'}
    for name in ('gcc', 'g++', 'cc', 'c++'):
        argv += ['--ro-bind', HERE / 'cxx.sh', f'/study/cc/{name}']
    if build.split('-')[0] in (*SWITCHES, 'algorithms'):
        argv += ['--ro-bind', study.work / ('tool-later' if build.startswith('algorithms') else 'tool') / 'include', '/study/vibes']
    spent = study.folder(*place) / 'spent'
    spent.write_text('')
    settings = {'PATH': '/study/cc:/usr/bin:/usr/sbin', 'HOME': '/study/home', 'LC_ALL': 'C.UTF-8', 'QT_QPA_PLATFORM': 'offscreen',
                'CC': 'gcc', 'CXX': 'g++', 'STUDY_FLAGS': TARGETS[build.split('-')[1]] + (' -g' if build.startswith('original') else ''), 'STUDY_CXX20': '' if build.startswith('original') else '1'} | env
    argv += ['--clearenv', *(x for item in settings.items() for x in ('--setenv', *item)), *map(str, binds), '--bind', spent, '/study/spent', '--chdir', '/study/build',
             'bash', '-c', f"trap 'times > /study/spent' EXIT\n{command}"] # bwrap does not pass on the time of what it ran.
    if 'STUDY_JOBSERVER' in os.environ and limit: # Also counts the time that pool.py lets it stand still.
        limit *= 8
    left = time_left()
    limited = left < (limit or math.inf)
    if limited:
        limit = left
    try:
        if log:
            with open(log, 'a') as file:
                done = run(argv, limit, input, pause, stdout=file, stderr=file)
        else:
            done = run(argv, limit, input, pause, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    except subprocess.TimeoutExpired:
        if limited:
            sys.exit(f'{package} {build}: stopped at the end of the time slot, to be repeated')
        done = subprocess.CompletedProcess(argv, 124, '', 'time limit')
    done.cpu = sum(60 * int(m) + float(x) for m, x in re.findall(r'(\d+)m([\d.]+)s', spent.read_text()))
    return done


def specification(package):
    known = json.loads((HERE / 'workloads.json').read_text()) | json.loads((HERE / 'fields.json').read_text())
    return known.get(package, {})


def workload(package):
    return json.loads((HERE / 'calibrated.json').read_text())[package]


def source_of(study, package, build):
    kind = build.split('-')[0]
    return study.work / 'trees' / package / kind if kind in (*SWITCHES, 'algorithms') else study.work / 'projects' / package / 'source'


# Setting up

def make_root(study):
    base, downloads = study.folder('layers', 'base'), study.folder('dl')
    if not (base / 'usr').exists():
        site = BASE.rsplit('/', 1)[0]
        for name in ('SHA256SUMS', 'SHA256SUMS.gpg', BASE.rsplit('/', 1)[1]):
            subprocess.run(['curl', '-sfL', '-o', downloads / name, f'{site}/{name}'], check=True)
        subprocess.run(['gpgv', '--keyring', KEYRING, 'SHA256SUMS.gpg', 'SHA256SUMS'], cwd=downloads, check=True)
        subprocess.run(['sha256sum', '--ignore-missing', '-c', 'SHA256SUMS'], cwd=downloads, check=True)
        subprocess.run(['tar', '-xzf', downloads / BASE.rsplit('/', 1)[1], '--exclude=dev/*', '-C', base], check=True)
    # Only the release itself, without later updates, so that the versions stay the same.
    for old in (base / 'etc/apt/sources.list.d').glob('*'):
        old.unlink()
    (base / 'etc/apt/sources.list.d/release.sources').write_text(
        'Types: deb deb-src\nURIs: http://archive.ubuntu.com/ubuntu/\nSuites: resolute\nComponents: main universe\n'
        'Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg\n')
    (base / 'etc/apt/apt.conf.d/90study').write_text('APT::Sandbox::User "root";\nAPT::Install-Recommends "false";\nAcquire::Retries "5";\n')
    # fakeroot comes first and unpacked by hand: without it, dpkg cannot pretend to give files to other users.
    steps = ['apt-get update', 'cd /tmp && apt-get download fakeroot libfakeroot && for f in *.deb; do dpkg-deb -x $f /; done && ldconfig',
             'fakeroot-sysv apt-get install -y build-essential cmake ninja-build meson pkgconf python3 fakeroot dpkg-dev file']
    done = install(study, 'packages', ['base'], ' && '.join(steps))
    print(done.stdout[-600:], done.stderr[-1500:])
    done = install(study, 'llvm', ['base', 'packages'], 'fakeroot-sysv apt-get install -y clang-21 libclang-21-dev llvm-21-dev linux-perf')
    print(done.stdout[-300:], done.stderr[-1500:])


def make_tool(study, repository, commit):
    source = study.folder('tool', 'source')
    archive = subprocess.run(['git', '-C', repository, 'archive', commit, 'include', 'tools'], check=True, capture_output=True).stdout
    subprocess.run(['tar', '-x', '-C', source], input=archive, check=True)
    shutil.copytree(source / 'include', study.work / 'tool' / 'include', dirs_exist_ok=True)
    argv = ['bwrap', '--unshare-all', '--die-with-parent', *(x for layer in ('base', 'packages', 'llvm') for x in ('--overlay-src', study.work / 'layers' / layer)),
            '--tmp-overlay', '/', '--dev', '/dev', '--proc', '/proc', '--tmpfs', '/tmp', '--bind', study.work / 'tool', '/study/tool', 'bash', '-c',
            f'cmake -G Ninja -S /study/tool/source/tools/pointers -B /study/tool/build -DCMAKE_BUILD_TYPE=Release && cmake --build /study/tool/build -j{jobs()} --target element-pointers']
    subprocess.run(argv, check=True)
    (study.work / 'tool' / 'commit').write_text(subprocess.run(['git', '-C', repository, 'rev-parse', commit], check=True, capture_output=True, text=True).stdout)


def later_tool(study, place):
    """Builds the tools/pointers of tool-next, which takes the place of the first one while the library stays, or that of tool-later, only for extra()."""
    place = study.work / place
    argv = ['bwrap', '--unshare-all', '--die-with-parent', *(x for layer in ('base', 'packages', 'llvm') for x in ('--overlay-src', study.work / 'layers' / layer)),
            '--tmp-overlay', '/', '--dev', '/dev', '--proc', '/proc', '--tmpfs', '/tmp', '--bind', place, '/study/tool', 'bash', '-c',
            f'cmake -G Ninja -S /study/tool/source/tools/pointers -B /study/tool/build -DCMAKE_BUILD_TYPE=Release && cmake --build /study/tool/build -j{jobs()} --target element-pointers']
    subprocess.run(argv, check=True)
    if place.name == 'tool-next':
        tool = study.work / 'tool'
        shutil.copy2(tool / 'build' / 'element-pointers', tool / 'build' / 'element-pointers.first')
        shutil.copy2(place / 'build' / 'element-pointers', tool / 'build' / 'element-pointers.new')
        (tool / 'build' / 'element-pointers.new').rename(tool / 'build' / 'element-pointers')
        (tool / 'pointers').write_text((place / 'pointers').read_text())
    (place / 'ready').touch()
    print(f'the tool of {place.name} is ready', flush=True)


def uncover(study, package):
    """A folder that a layer creates hides the same folder in layers below. Where both llvm and the project's packages have it, both have to show."""
    layers, count = study.work / 'layers', 0
    for folder, names, _ in os.walk(layers / 'llvm'):
        for name in names:
            path = (pathlib.Path(folder) / name).relative_to(layers / 'llvm')
            mine = layers / 'deps' / package / path
            if mine.is_dir() and not mine.is_symlink() and not any((layers / below / path).exists() for below in ('base', 'packages')):
                if 'user.overlay.opaque' in os.listxattr(mine):
                    os.removexattr(mine, 'user.overlay.opaque')
                    count += 1
    return count


def dependencies(study, package, version):
    if 'dependencies' not in study.state(package):
        done = install(study, f'deps/{package}', ['base', 'packages'], f'fakeroot-sysv apt-get -y -P nodoc --arch-only build-dep {package}={version}' + ''.join(f' && fakeroot-sysv apt-get -y install {p}' for p in specification(package).get('packages', [])))
        uncover(study, package)
        study.record(package, version=version, dependencies='ok' if done.returncode == 0 else done.stderr[-2000:])
    return study.state(package)['dependencies'] == 'ok'


def all_dependencies(study, package, version):
    """Also what the package needs for its documentation, because its options may ask for that."""
    if 'all_dependencies' not in study.state(package):
        turn.give() # Mostly downloads.
        done = install(study, f'deps/{package}', ['base', 'packages'], f'fakeroot-sysv apt-get -y build-dep {package}={version}')
        uncover(study, package)
        study.record(package, all_dependencies='ok' if done.returncode == 0 else done.stderr[-2000:])


# Building

def jobs():
    """More than three only while nobody measures and there is memory for them. cxx.sh waits if it runs short later."""
    return 3 if measuring() or memory()[0]['available_mb'] < 20480 else int(os.environ.get('STUDY_JOBS', 12))


def build_system(study, package, build):
    """The one that the package used, if its options are used."""
    if known := study.state(package).get('system'):
        return known
    source = source_of(study, package, build) / specification(package).get('source', '')
    return 'cmake' if (source / 'CMakeLists.txt').exists() else 'meson' if (source / 'meson.build').exists() else None


def configure(study, package, build, options, log):
    system = build_system(study, package, build)
    words, folder = shlex.join(options), f"/study/src/{specification(package).get('source', '')}"
    if system == 'cmake':
        command = f'cmake -G Ninja -S {folder} -B /study/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON -DBUILD_TESTING=ON {words}'
    else:
        command = f'meson setup /study/build {folder} --buildtype=release -Db_pch=false {words}'
    return sandbox(study, package, build, command, log=log, limit=1800, env=study.state(package).get('environment', {})).returncode == 0


def features(study, package, build):
    """Options that turn on tests and benchmarks, from what the build system lists."""
    out = study.work / 'builds' / package / build / 'out'
    if (cache := out / 'CMakeCache.txt').exists():
        off = re.findall(r'^([^#/:\s]+):BOOL=(?:OFF|FALSE|0|NO)$', cache.read_text(errors='replace'), re.M | re.I)
        return [f'-D{name}=ON' for name in off if FEATURE.search(name) and not NOT_FEATURE.search(name) and not name.startswith('CMAKE_')]
    listed = json.loads(sandbox(study, package, build, 'meson introspect --buildoptions /study/build').stdout or '[]')
    return [f"-D{o['name']}={'true' if o['type'] == 'boolean' else 'enabled'}" for o in listed
            if o['section'] == 'user' and FEATURE.search(o['name']) and not NOT_FEATURE.search(o['name'])
            and (o['type'], o['value']) in (('boolean', False), ('feature', 'auto'), ('feature', 'disabled'))]


def packaged_options(study, package, build):
    """What the Ubuntu package builds with: its rules run with spy.sh in place of cmake and meson."""
    command = ('mkdir /tmp/spy; cp /study/spy /tmp/spy/cmake; cp /study/spy /tmp/spy/meson; cp -r /study/src /tmp/package; cd /tmp/package; rm -f /study/build/options; '
               'PATH=/tmp/spy:$PATH debian/rules build >&2; cat /study/build/options; rm -f /study/build/options')
    listed = sandbox(study, package, build, command, limit=900, binds=['--ro-bind', HERE / 'spy.sh', '/study/spy']).stdout.split('\n')
    if '=' not in listed:
        return {}, []
    arguments, variables = listed[1:listed.index('=')], listed[listed.index('=') + 1:]
    ours = re.compile(r'-DCMAKE_(BUILD_TYPE|INSTALL|EXPORT_COMPILE|VERBOSE|FIND_USE|SKIP|AUTOGEN|C(XX)?_FLAGS|EXE_LINKER|SHARED_LINKER)|-DFETCHCONTENT')
    theirs = re.compile(r'DEB_(VERSION|DISTRIBUTION|SOURCE)\w*=|SOURCE_DATE_EPOCH=')
    return ({'system': listed[0], 'environment': dict(x.split('=', 1) for x in variables if theirs.match(x))},
            [x for x in arguments if re.match(r'-D[\w.:-]+=', x) and not ours.match(x)])


def compile_build(study, package, build, options):
    place = study.work / 'builds' / package / build
    log, begun = place / 'log', place / 'begun'
    if not (begun.exists() and json.loads(begun.read_text()) == options): # A build that was stopped at the end of a time slot goes on where it was.
        shutil.rmtree(place, ignore_errors=True)
        study.folder('builds', package, build)
        if not configure(study, package, build, options, log):
            return {'result': 'does not configure'}
        begun.write_text(json.dumps(options))
    targets = ' '.join(['all', *specification(package).get('targets', [])])
    done = sandbox(study, package, build, f"ninja {'' if 'STUDY_JOBSERVER' in os.environ else f'-j{jobs()}'} {targets}", log=log, limit=BUILD_LIMIT, pause=True, env=study.state(package).get('environment', {}))
    begun.unlink()
    result = 'too large' if done.returncode == 124 or done.cpu > BUILD_LIMIT else 'ok' if done.returncode == 0 else 'does not compile'
    return {'result': result, 'build_cpu_s': round(done.cpu, 1)} | ({'size': installed_size(study, package, build)} if result == 'ok' else {})


def installed_size(study, package, build):
    """Bytes of the programs and libraries that the project installs, without symbols. All it builds, if it installs none."""
    command = ('DESTDIR=/tmp/i cmake --install . >/dev/null 2>&1 || DESTDIR=/tmp/i meson install --no-rebuild >/dev/null 2>&1; '
               'list(){ find "$1" -type f \\( -perm /111 -o -name "*.so*" \\) -exec file -F "|" {} + 2>/dev/null | grep "ELF.*\\(executable\\|shared object\\)" | cut -d"|" -f1; }; '
               'mkdir -p /tmp/i; files=$(list /tmp/i); [ -n "$files" ] || { mkdir /tmp/all; files=$(list .); }; '
               'echo "$files" | while read -r f; do strip -o /tmp/stripped "$f" && stat -c %s /tmp/stripped; done')
    return sum(map(int, sandbox(study, package, build, command, limit=600).stdout.split()))


def test(study, package, build):
    """Three runs of the project's tests, as {test: [passed, passed, passed]}."""
    results = {}
    system, out = build_system(study, package, build), study.work / 'builds' / package / build / 'out'
    script = specification(package).get('test_script')
    for _ in range(3):
        if script:
            command, report = 'bash /study/tests.sh', out / 'study-tests.xml'
        elif system == 'cmake':
            command, report = f"ctest -j4 --timeout {2400 if 'STUDY_JOBSERVER' in os.environ else 300} --output-junit /study/build/study-tests.xml {shlex.join(specification(package).get('tests', []))}", out / 'study-tests.xml'
        else:
            command, report = f'meson test --no-rebuild --num-processes 4', out / 'meson-logs' / 'testlog.junit.xml'
        report.unlink(missing_ok=True)
        sandbox(study, package, build, command, log=out.parent / 'tests.log', limit=TEST_LIMIT, **({'layers': ['llvm'], 'binds': ['--ro-bind', HERE / script, '/study/tests.sh']} if script else {}))
        if script:
            for line in (out / 'study-tests.txt').read_text().splitlines():
                results.setdefault(line.split()[0], []).append(line.split()[1] == '0')
        if report.exists():
            for case in xml.etree.ElementTree.parse(report).iter('testcase'):
                name = f"{case.get('classname', '')}/{case.get('name')}"
                bad = case.find('failure') is not None or case.find('error') is not None or case.get('status') in ('fail', 'disabled', 'notrun')
                if case.find('skipped') is None:
                    results.setdefault(name, []).append(not bad)
    return results


def candidate(study, package, version):
    if not dependencies(study, package, version):
        return study.record(package, outcome='needs packages')
    build = 'original-v3'
    if (steps := specification(package).get('prepare')) and 'prepared' not in study.state(package): # Sources that the package generates before it configures.
        done = sandbox(study, package, build, f'cd /study/source && {steps}', binds=['--bind', study.work / 'projects' / package / 'source', '/study/source'], limit=600)
        study.record(package, prepared='ok' if done.returncode == 0 else done.stderr[-1500:])
        shutil.rmtree(study.work / 'builds' / package / build, ignore_errors=True)
    study.record(package, system=None, environment={})
    for attempt in ('defaults', 'package'):
        if attempt == 'package':
            all_dependencies(study, package, version)
            facts, options = packaged_options(study, package, build)
            if specification(package).get('kind') == 'C':
                shutil.copy(study.work / 'builds' / package / build / 'log', study.work / 'state' / f'{package}-defaults.log')
                options = options + [o for o in specification(package).get('options', []) if o.split('=')[0] not in [x.split('=')[0] for x in options]]
            study.record(package, **facts)
        else:
            options = specification(package).get('options', [])
            place = study.work / 'builds' / package / build
            if (begun := place / 'begun').exists():
                options = json.loads(begun.read_text())
            elif shutil.rmtree(place, ignore_errors=True) or study.folder('builds', package, build) and configure(study, package, build, options, place / 'log'):
                options = options + [o for o in features(study, package, build) if o.split('=')[0] not in [x.split('=')[0] for x in options]]
        outcome = compile_build(study, package, build, options)
        study.record(package, attempt=attempt, options=options, builds={build: outcome})
        if outcome['result'] in ('ok', 'too large'):
            break
    if outcome['result'] == 'ok':
        study.forget(package, 'outcome')
    else:
        study.record(package, outcome='original ' + outcome['result'])
    print(package, study.state(package)['attempt'], options, outcome, flush=True)


def baseline(study, package):
    done = study.state(package)['builds']
    if 'tests' not in done['original-v3']:
        add_build(study, package, 'original-v3', compiled=done['original-v3'])
    for target in TARGETS:
        if f'cxx20-{target}' not in done:
            add_build(study, package, f'cxx20-{target}')


def add_build(study, package, build, compiled=None):
    state = study.state(package)
    outcome = compiled or compile_build(study, package, build, state['options'])
    if outcome['result'] == 'ok':
        outcome['tests'] = test(study, package, build)
    study.record_in(package, 'builds', build, outcome)
    trim(study, package, build)
    print(package, build, {k: v for k, v in outcome.items() if k != 'tests'}, tests_summary(outcome.get('tests', {})), flush=True)
    return outcome['result'] == 'ok'


def trim(study, package, build):
    """Deletes what the timings of a tested build do not need. The libraries of LDC belong to what it does."""
    if 'tests' in study.state(package).get('builds', {}).get(build, {}):
        for path in (study.work / 'builds' / package / build / 'out').rglob('*'):
            if path.suffix in ('.o', '.a') and path.is_file() and not path.is_symlink() and (package != 'ldc' or path.suffix == '.o' and 'CMakeFiles' in path.parts):
                path.unlink()


def tests_summary(tests):
    return f"{sum(all(runs) for runs in tests.values())} of {len(tests)} tests pass"


# Switching

def others(source):
    """Folders that belong to other projects, which tools/switch.py leaves alone: git submodules and copies of test frameworks."""
    modules, found = source / '.gitmodules', []
    if modules.exists():
        found = re.findall(r'^\s*path\s*=\s*(.+?)\s*$', modules.read_text(errors='replace'), flags=re.M)
    for folder, names, _ in os.walk(source):
        for name in [n for n in names if re.fullmatch(r'(googletest|googlemock|gtest|gmock|catch2|doctest)([-_.\d].*)?', n, re.I)]:
            names.remove(name)
            found.append(str((pathlib.Path(folder) / name).relative_to(source)))
    return found


def apply_tool(study, package, kind, options, leave, place='tool'):
    """Switches a new copy of the source. Returns what happened, and the files that changed."""
    source, tree = study.work / 'projects' / package / 'source', study.work / 'trees' / package / kind
    shutil.rmtree(tree, ignore_errors=True)
    shutil.copytree(source, tree, symlinks=True)
    commands = study.work / 'builds' / package / 'cxx20-v3' / 'out'
    logs = study.folder('switched', package, kind)
    (logs / 'log').unlink(missing_ok=True)
    # The build folder is there for generated headers and compile_commands.json, and is not to be changed.
    done = sandbox(study, package, f'{kind}-v3', shlex.join(
        ['/study/tool/build/element-pointers', '--apply', '-p', '/study/ready', '--root=/study/src', '--vibes=/study/vibes', f'-j={jobs()}', *options,
         *(f'--leave={path}' for path in others(source) + leave)]),
        layers=['llvm'], binds=['--ro-bind', study.work / place, '/study/tool', '--ro-bind', commands, '/study/ready',
                                '--ro-bind', commands, '/study/build', '--bind', tree, '/study/src'],
        env={'PATH': '/usr/bin:/usr/sbin'}, log=logs / 'log', limit=TOOL_LIMIT, pause=True)
    difference = subprocess.run(['diff', '-ru', '--no-dereference', source, tree], capture_output=True, text=True, errors='replace').stdout
    (logs / 'patch').write_text(difference)
    text = (logs / 'log').read_text(errors='replace')
    unread = re.search(r'^(\d+ of \d+) files had errors', text, re.M)
    tool = study.work / place / ('pointers' if place == 'tool' else 'commit')
    facts = {'exit': done.returncode, 'tool': tool.read_text().strip() if tool.exists() else '', 'cpu_s': round(done.cpu, 1), 'files_with_errors': unread[1] if unread else '', 'lines': len(re.findall(r'^\+(?!\+\+)', difference, re.M)),
             'becomes': {name: text.count(f'becomes {name}') for name in sorted(set(re.findall(r'becomes (vibes::\w+)', text)))}}
    return facts, [str(pathlib.Path(name).relative_to(tree)) for name in re.findall(rf'^\+\+\+ ({re.escape(str(tree))}/[^\t\n]+)', difference, re.M)]


def extra(study, package):
    """Switches the source with the tool and the library in tool-later, to types that follow the standard."""
    facts, _ = apply_tool(study, package, 'algorithms', SWITCHES['compliant'], [], 'tool-later')
    study.record_in(package, 'switched', 'algorithms', facts)
    print(package, 'algorithms', facts, flush=True)
    if facts['exit'] == 0:
        for target in TARGETS:
            add_build(study, package, f'algorithms-{target}')


def recheck(study, package, kind):
    """Switches a project once more with the later tool. If the changes are the same, its builds and timings stay, otherwise all of that begins again."""
    changes = lambda: re.sub(r'^((---|\+\+\+) [^\t\n]*)\t.*', r'\1', (study.work / 'switched' / package / kind / 'patch').read_text(), flags=re.M) # Without the dates.
    before, old = changes(), study.state(package)['switched'][kind]
    facts, _ = apply_tool(study, package, kind, old['options'], old['leave'])
    same = changes() == before
    print(package, kind, 'again:', 'the same changes' if same else 'other changes', facts, flush=True)
    if same:
        study.record_in(package, 'switched', kind, facts | {name: old[name] for name in ('tries', 'leave', 'options', 'finished')})
        return
    def drop(state):
        state['switched'].pop(kind)
        for target in TARGETS:
            state['builds'].pop(f'{kind}-{target}', None)
    study.change(package, drop)
    for path in (study.work / 'times').glob(f'{package}.*'):
        path.rename(study.folder('times', 'first tool') / path.name)


def switch(study, package, only=None):
    """With only, a kind, the build for the other target is left to a step of its own."""
    if study.state(package).get('builds', {}).get('cxx20-v3', {}).get('result') != 'ok':
        return print(package, 'has no C++20 build to start from')
    for kind, options in SWITCHES.items():
        if only not in (None, kind):
            continue
        # If the result does not build, tools/switch.py tries again without the files that have errors, and at last with stable types only.
        leave, tries = [], []
        for attempt in range(5):
            before = study.state(package).get('switched', {}).get(kind)
            if attempt == 0 and before and before['exit'] == 0 and (study.work / 'builds' / package / f'{kind}-v3' / 'begun').exists(): # Its build was stopped, and goes on.
                facts, tries, leave, options = {k: v for k, v in before.items() if k not in ('tries', 'leave', 'options')}, before['tries'], before['leave'], before['options']
                tree = study.work / 'trees' / package / kind
                changed = [str(pathlib.Path(name).relative_to(tree)) for name in re.findall(rf'^\+\+\+ ({re.escape(str(tree))}/[^\t\n]+)', (study.work / 'switched' / package / kind / 'patch').read_text(), re.M)]
            else:
                facts, changed = apply_tool(study, package, kind, options, leave)
            study.record_in(package, 'switched', kind, facts | {'tries': tries, 'leave': leave, 'options': options})
            print(package, kind, facts, 'without', leave, flush=True)
            if facts['exit'] in (124, 139, 134) or facts['exit'] < 0 or not facts['lines'] or add_build(study, package, f'{kind}-v3'):
                break
            log = (study.work / 'builds' / package / f'{kind}-v3' / 'log').read_text(errors='replace')
            broken = sorted(name for name in changed if re.search(re.escape(name) + r':\d+', log))
            tries.append(broken)
            study.record_in(package, 'switched', kind, facts | {'tries': tries, 'leave': leave, 'options': options})
            if attempt == 4 or attempt and not leave: # The last attempt was the one with stable types.
                break
            if broken and attempt < 3:
                leave = leave + broken
            else:
                leave, options = [], ['--stable-only']
        if not only and study.state(package)['builds'].get(f'{kind}-v3', {}).get('result') == 'ok':
            for target in [t for t in TARGETS if t != 'v3']:
                add_build(study, package, f'{kind}-{target}')


# The workload

INPUT_LIMIT, LONG, SHORT, WANTED = 100 << 20, 120, 1, 2
FIELD_LONG, FIELD_TRIES = 10, 12


def inputs_folder(study, package):
    return ['--bind', study.folder('inputs', package), '/study/inputs', '--dir', '/study/scratch']


def try_job(study, package, job, limit=None):
    """Runs a job once in the original build."""
    output = study.folder('profiles') / f'calibrate-{package}.out'
    output.write_text('')
    done = sandbox(study, package, 'original-v3', 'python3 -I /study/timer.py', input=json.dumps(job | {'padding': 0}), limit=limit or LONG + 30,
                   binds=inputs_folder(study, package) + ['--bind', output, '/study/output'])
    if done.returncode:
        return None
    facts, text = json.loads(done.stdout.splitlines()[-1]), output.read_text(errors='replace')
    try:
        facts['value'] = measured(job, facts, text)
    except (ValueError, KeyError, statistics.StatisticsError):
        return None
    return facts


def jobs_of(study, package, spec):
    """The jobs that a specification stands for, with the reasons for those that fall away."""
    out, source = study.work / 'builds' / package / 'original-v3' / 'out', study.work / 'projects' / package / 'source'

    def program(names):
        found = [path for name in names.split('|') for path in sorted(out.rglob(name)) if path.is_file() and os.access(path, os.X_OK)]
        return f'/study/build/{found[0].relative_to(out)}' if found else None

    for command in spec.get('setup', []):
        done = sandbox(study, package, 'original-v3', re.sub(r'@([\w-]+)', lambda m: program(m[1]) or m[1], command), binds=inputs_folder(study, package) + ['--ro-bind', HERE / 'fields-link.py', '/study/link.py'], limit=LONG)
        if done.returncode:
            return [], [f'setup: {done.stderr[-300:]}']
    if spec['kind'] == 'C':
        return jobs_of_fields(study, package, spec, program)
    jobs, dropped = [], []
    for part in spec['programs'] if spec['kind'] == 'A' else [spec]:
        path = program(part['program'])
        if not path:
            dropped.append(f"{part['program']}: not built")
            continue
        job = {'name': path.rsplit('/', 1)[1], 'folder': path.rsplit('/', 1)[0], 'measure': part.get('measure', 'wall'), 'threads': part.get('threads', 1)} | ({'environment': spec['environment']} if 'environment' in spec else {})
        if any('/study/scratch/' in x for x in part.get('args', [])):
            job['writes'] = ['/study/scratch/**']
        extra = {'google-benchmark': ['--benchmark_format=json'], 'qtest': ['-csv']}.get(job['measure'], [])
        if spec['kind'] == 'A' or not spec.get('inputs'):
            job['commands'] = [[path, *part.get('args', []), *extra]]
            facts = try_job(study, package, job)
            if facts and facts['failed'] and facts['status'] & 127 == 0 and job['measure'] == 'qtest': # The status counts failed checks of the test functions next to the benchmarks.
                job['status'] = facts['status']
            elif not facts or facts['failed']:
                dropped.append(f"{job['name']}: does not run")
                continue
        else:
            made = study.work / 'inputs' / package
            files = [(f, f'/study/src/{f.relative_to(source)}') for pattern in spec['inputs'] if pattern[0] != '/' for f in source.glob(pattern)]
            files += [(f, f'/study/inputs/{f.name}') for pattern in spec['inputs'] if pattern[0] == '/' for f in made.glob(pattern.rsplit('/', 1)[1])]
            files = sorted({(f.stat().st_size, name) for f, name in files if f.is_file() and f.stat().st_size <= INPUT_LIMIT}, reverse=True)
            on = lambda size, name: [path, *(x.replace('{input}', name).replace('{doubles}', str(size // 8)) for x in part.get('args', []))]
            facts = None
            for size, name in files:
                facts = try_job(study, package, job | {'commands': [on(size, name)]})
                if facts and not facts['failed'] and facts['wall'] <= LONG:
                    break
            else:
                dropped.append(f"{job['name']}: accepts none of {len(files)} inputs")
                continue
            job['commands'] = [on(size, name)]
            if facts['wall'] < SHORT:
                fine = [(name, size) for size, name in files if (one := try_job(study, package, job | {'commands': [on(size, name)]})) and not one['failed']]
                job['commands'] = [on(size, name) for name, size in sorted(fine)]
                facts = try_job(study, package, job)
        if facts['wall'] > LONG:
            dropped.append(f"{job['name']}: runs for {facts['wall']:.0f} s, to be limited by hand")
            continue
        if job['measure'] == 'wall' and facts['wall'] < WANTED:
            job['repeat'] = math.ceil(WANTED / facts['wall'])
        jobs.append(job)
    return jobs, dropped


def jobs_of_fields(study, package, spec, program):
    """Jobs for FIELDS.md: each has its own arguments and inputs, of which the largest that take at most FIELD_LONG seconds are used."""
    jobs, dropped = [], []
    source, made = study.work / 'projects' / package / 'source', study.work / 'inputs' / package
    for part in spec['jobs']:
        if not (path := program(part['program'])):
            dropped.append(f"{part['program']}: not built")
            continue
        job = {'folder': part.get('folder', path.rsplit('/', 1)[0]), 'measure': part.get('measure', 'wall'), 'threads': 1, 'environment': part.get('environment', {})}
        if any('/study/scratch/' in x for x in part['args']):
            job['writes'] = ['/study/scratch/**']
        extra = {'google-benchmark': ['--benchmark_format=json']}.get(job['measure'], [])
        files = [None]
        if 'inputs' in part:
            found = [(f, f'/study/src/{f.relative_to(source)}') for pattern in part['inputs'] if pattern[0] != '/' for f in source.glob(pattern)]
            found += [(f, f'/study/inputs/{f.name}') for pattern in part['inputs'] if pattern[0] == '/' for f in made.glob(pattern.rsplit('/', 1)[1])]
            files = [name for _, name in sorted({(f.stat().st_size, name) for f, name in found if f.is_file()}, reverse=True)[:FIELD_TRIES]]
        taken = 0
        for name in files:
            one = job | {'name': path.rsplit('/', 1)[1] + (f" {name.rsplit('/', 1)[1]}" if name else ''),
                         'commands': [[path, *(x.replace('{input}', name or '') for x in part['args']), *extra]]}
            facts = try_job(study, package, one, limit=LONG if not name else FIELD_LONG + 5)
            if facts and facts['failed'] and facts['status'] in [code << 8 for code in part.get('statuses', [])]: # SAT solvers answer with their exit status.
                one['status'], facts['failed'] = facts['status'], 0
            if not facts or facts['failed'] or name and facts['cpu'] > FIELD_LONG: # Not the wall time, which goes on while pool.py waits for its turn.
                dropped.append(f"{one['name']}: {'takes too long' if not facts or not facts['failed'] else 'does not run'}")
                continue
            if job['measure'] == 'wall' and facts['cpu'] < WANTED:
                one['repeat'] = math.ceil(WANTED / max(facts['cpu'], .001))
            if same := sum(job['name'].split(' #')[0] == one['name'] for job in jobs):
                one['name'] += f' #{same + 1}'
            jobs.append(one)
            taken += 1
            if taken == part.get('count', 1):
                break
    return jobs, dropped


def calibrate(study, package):
    if study.state(package).get('builds', {}).get('original-v3', {}).get('result') != 'ok':
        return print(package, 'has no original build')
    spec = specification(package)
    found, dropped = jobs_of(study, package, spec)
    if not found and 'fallback' in spec:
        found, more = jobs_of(study, package, spec['fallback'])
        dropped += more
    path = HERE / 'calibrated.json'
    with open(study.work / 'calibrated.lock', 'a') as file: # Several projects may be at this point at once.
        fcntl.flock(file, fcntl.LOCK_EX)
        known = json.loads(path.read_text()) if path.exists() else {}
        path.write_text(json.dumps(known | {package: found}, indent=1) + '\n')
    study.record(package, dropped=dropped)
    print(package, [(job['name'], len(job['commands']), job.get('repeat', 1)) for job in found], dropped, flush=True)


# The filter

def bandwidth_of_loop(study, cpu):
    """Cache lines a second that the loop in bandwidth.cpp loads from memory."""
    start = time.perf_counter()
    done = subprocess.run(['taskset', '-c', str(cpu), 'perf', 'stat', '-x,', '-e', LINES, study.work / 'bandwidth'], capture_output=True, text=True, check=True)
    return int(done.stderr.split(',')[0]) / (time.perf_counter() - start)


class Beside:
    """The bench lock, shared by the profiles that run at once. Nobody starts after LONGEST seconds, so that others get their turn."""
    def __init__(self):
        self.change, self.file, self.users, self.since = threading.Condition(), None, 0, 0

    def __enter__(self):
        with self.change:
            while self.file and time.monotonic() - self.since > LONGEST or quiet_time():
                self.change.wait(5)
            if not self.file:
                file = open(BENCH_LOCK, 'a')
                fcntl.flock(file, fcntl.LOCK_EX)
                while quiet_time():
                    fcntl.flock(file, fcntl.LOCK_UN)
                    time.sleep(10)
                    fcntl.flock(file, fcntl.LOCK_EX)
                self.file, self.since = file, time.monotonic()
            self.users += 1

    def __exit__(self, *_):
        with self.change:
            self.users -= 1
            if not self.users:
                self.file.close()
                self.file = None
                self.change.notify_all()


class Alone:
    """Both locks, on a machine that does nothing else."""
    def __enter__(self):
        while True: # The bench lock is not kept from others while a build goes on.
            while quiet_time():
                time.sleep(10)
            self.files = open(BENCH_LOCK, 'a'), open(BUILD_LOCK, 'a')
            fcntl.flock(self.files[0], fcntl.LOCK_EX)
            try:
                fcntl.flock(self.files[1], fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                self.__exit__()
                time.sleep(random.uniform(5, 10))
        wait_until_quiet()

    def __exit__(self, *_):
        for file in self.files:
            file.close()


beside = Beside()


def profile(study, package, cpu, turn):
    """Runs each program of the workload three times: to load its files, to count, and to sample."""
    build, rows = 'original-v3', []
    for job in workload(package):
        request = json.dumps(job | {'padding': 0})
        command = ('cat > /tmp/job; python3 -I /study/timer.py < /tmp/job > /dev/null; '
                   f'perf stat -x, -o /tmp/counts -e cycles:u,{LINES} python3 -I /study/timer.py < /tmp/job && cat /tmp/counts; '
                   'cycles=$(grep -o "^[0-9]*,,cycles" /tmp/counts | cut -d, -f1); '
                   'perf record -q -e cycles:u -c $((cycles / 4000 + 1)) -m 128 --call-graph dwarf,16384 --user-callchains -o /study/recording/perf.data python3 -I /study/timer.py < /tmp/job > /dev/null 2>/tmp/perf.err; '
                   'tail -c 300 /tmp/perf.err >&2')
        output = study.folder('profiles') / f"{package}-{job['name'].replace('/', '_')}.out"
        output.touch()
        with tempfile.TemporaryDirectory(dir=study.folder('profiles')) as recording:
            binds = inputs_folder(study, package) + ['--ro-bind', HERE / 'stacks.py', '/study/stacks.py', '--bind', output, '/study/output', '--bind', recording, '/study/recording']
            with turn:
                os.sched_setaffinity(0, {cpu})
                before = bandwidth_of_loop(study, cpu)
                done = sandbox(study, package, build, command, layers=['llvm'], input=request, limit=300 if specification(package).get('kind') == 'C' else 1800, binds=binds)
                loop = (before + bandwidth_of_loop(study, cpu)) / 2
                os.sched_setaffinity(0, range(os.cpu_count()))
            os.sched_setaffinity(0, FEW)
            read = sandbox(study, package, build, 'python3 -I /study/stacks.py /study/recording/perf.data', layers=['llvm'], limit=1800, binds=binds)
            os.sched_setaffinity(0, range(os.cpu_count()))
        lines = done.stdout.splitlines()
        try:
            facts, stacks = json.loads(lines[0]), json.loads(read.stdout.splitlines()[-1])
            counts = {line.split(',')[2]: int(line.split(',')[0]) for line in lines[1:] if re.match(r'\d+,', line)}
        except (IndexError, ValueError):
            rows.append({'program': job['name'], 'error': (done.stdout + done.stderr + read.stdout + read.stderr)[-1500:]})
            continue
        rows.append({'program': job['name'], 'failed': facts['failed'], 'wall': round(facts['wall'], 3), 'busy': round(facts['cpu'] / facts['wall'], 3),
                     'kernel': round(facts['kernel'] / facts['cpu'], 3), 'bandwidth': round(counts[LINES] / facts['wall'] / loop, 3), **stacks})
    good = [row for row in rows if 'error' not in row and not row['failed']]
    average = {name: round(statistics.fmean(row[name] for row in good), 3) for name in FILTER} if good else {}
    failed = [name for name, enough in FILTER.items() if good and not enough(average[name])] if good else ['workload']
    # Other work on the machine can only make these two look worse, so a candidate is never kept because of it, and is not dropped because of it either.
    fields = specification(package).get('kind') == 'C' # Of the second study, where only the STL share counts.
    if fields and good:
        failed = [name for name in failed if name == 'stl_share']
    again = turn is beside and good and not fields and (average['busy'] < FILTER_AGAIN['busy'] or average['bandwidth'] > FILTER_AGAIN['bandwidth'])
    study.record(package, **{'profile_beside' if again else 'profile': {'programs': rows, 'average': average, 'fails': failed, 'alone': turn is not beside}})
    if again:
        print(package, average, 'again, alone', flush=True)
        return package
    print(package, average, 'fails ' + ', '.join(failed) if failed else 'passes', [row['error'] for row in rows if 'error' in row], flush=True)


def profile_all(study, packages, turn):
    """Several at once, on a core each. Returns those that have to be repeated alone."""
    free = queue.SimpleQueue()
    for cpu in PROFILE_CPUS:
        free.put(cpu)
    def one(package):
        cpu = free.get()
        try:
            return profile(study, package, cpu, turn)
        finally:
            free.put(cpu)
    with concurrent.futures.ThreadPoolExecutor(len(PROFILE_CPUS)) as pool:
        return [p for p in pool.map(one, packages) if p]


# Timing

def cpu_seconds():
    fields = [int(x) for x in open('/proc/stat').readline().split()[1:9]]
    return (sum(fields) - fields[3] - fields[4]) / os.sysconf('SC_CLK_TCK')


def memory():
    kb = {line.split(':')[0]: int(line.split()[1]) for line in open('/proc/meminfo')}
    pages = {line.split()[0]: int(line.split()[1]) for line in open('/proc/vmstat')}
    return {'available_mb': kb['MemAvailable'] // 1024, 'swap_used_mb': (kb['SwapTotal'] - kb['SwapFree']) // 1024}, pages['pswpin'] + pages['pswpout']


def cache_group(study):
    """96 or 32: the megabytes of L3 of the core that this process is on, from the latency of 56 MB."""
    return 96 if float(subprocess.run([study.work / 'probe'], capture_output=True, text=True, check=True).stdout) < 55 else 32


def wait_until_quiet(limit=.5):
    for _ in range(40):
        start, busy = time.monotonic(), cpu_seconds()
        time.sleep(.5)
        if (cpu_seconds() - busy) / (time.monotonic() - start) <= limit:
            return
        time.sleep(2)
    sys.exit('the machine did not become quiet')


def measured(job, facts, output):
    """The number that a run stands for: its wall time, or the geometric mean of what the program reports."""
    if job['measure'] == 'wall':
        return facts['wall']
    if job['measure'] == 'google-benchmark':
        units = {'ns': 1e-9, 'us': 1e-6, 'ms': 1e-3, 's': 1}
        numbers = [b['real_time'] * units[b['time_unit']] for b in json.loads(output)['benchmarks'] if b.get('run_type', 'iteration') == 'iteration' and 'real_time' in b]
    else:
        # A line of QTest: "function","row","WalltimeMilliseconds",total,per iteration,iterations
        numbers = [float(x) for x in re.findall(r'^"[^"]*","[^"]*","\w+",[\d.e+-]+,([\d.e+-]+),\d+', output, re.M) if float(x)]
    return math.exp(statistics.fmean(map(math.log, numbers)))


def fresh_copy(study, package, build, copy):
    """The build with its programs and libraries in new pages of memory. All other files are links."""
    out, place = study.work / 'builds' / package / build / 'out', study.folder('fresh', package) / f'{build}{copy}'
    if not place.exists():
        subprocess.run(['cp', '-al', out, place], check=True)
    for path in out.rglob('*'):
        if path.is_file() and not path.is_symlink() and path.suffix not in ('.o', '.a') and open(path, 'rb').read(4) == b'\x7fELF':
            target = place / path.relative_to(out)
            target.unlink(missing_ok=True)
            shutil.copy2(path, target)
    return place


def run_once(study, package, build, copy, job, rng):
    place = fresh_copy(study, package, build, copy)
    with tempfile.TemporaryDirectory(dir='/dev/shm') as scratch:
        output = pathlib.Path(scratch) / 'output'
        output.touch()
        binds = inputs_folder(study, package) + ['--bind', place, '/study/build', '--bind', output, '/study/output']
        request = json.dumps(job | {'padding': rng.randrange(4096)})
        while True:
            before, swapped = memory()
            group = cache_group(study)
            start, busy, own = time.monotonic(), cpu_seconds(), sum(os.times()[:4])
            done = sandbox(study, package, build, 'python3 -I /study/timer.py', binds=binds, input=request, limit=1800)
            others = cpu_seconds() - busy - (sum(os.times()[:4]) - own)
            quiet = others <= .5 * (time.monotonic() - start) + .1
            if done.returncode:
                return {'error': done.stderr[-500:]}
            if quiet and memory()[1] == swapped and cache_group(study) == group:
                facts = json.loads(done.stdout.splitlines()[-1])
                text = output.read_text(errors='replace')
                return facts | before | {'l3_mb': group, 'value': None if facts['failed'] else measured(job, facts, text)}
            wait_until_quiet()


def time_package(study, package, rounds):
    state, jobs_ = study.state(package), workload(package)
    builds = [(build, '') for build in BUILDS if state['builds'].get(build, {}).get('result') == 'ok'] + [('cxx20-v3', '-again'), ('cxx20-zn5', '-again')]
    rng, rows = random.Random(package), []
    with open(BENCH_LOCK, 'a') as lock, open(BUILD_LOCK, 'a') as builds_lock:
        fcntl.flock(lock, fcntl.LOCK_EX) # In this order, as everyone does.
        fcntl.flock(builds_lock, fcntl.LOCK_EX)
        wait_until_quiet()
        for job in jobs_:
            if job.get('threads', 1) == 1:
                os.sched_setaffinity(0, {12})
            for number in range(rounds):
                for build, copy in rng.sample(builds, len(builds)):
                    facts = run_once(study, package, build, copy, job, rng)
                    if 'error' in facts:
                        print(package, build, job['name'], facts['error'], flush=True)
                    rows.append({'package': package, 'program': job['name'], 'build': build + copy, 'round': number} | facts)
            os.sched_setaffinity(0, range(os.cpu_count()))
    shutil.rmtree(study.work / 'fresh' / package, ignore_errors=True)
    fields = ['package', 'program', 'build', 'round', 'value', 'wall', 'cpu', 'peak_kb', 'failed', 'output', 'l3_mb', 'available_mb', 'swap_used_mb', 'error']
    with (study.folder('times') / f'{package}.csv').open('w', newline='') as file:
        writer = csv.DictWriter(file, fields, lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)
    print(package, len(rows), 'runs', flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('step', choices=['root', 'tool', 'dependencies', 'candidate', 'calibrate', 'profile', 'baseline', 'switch', 'recheck', 'extra', 'build', 'test', 'time', 'shell'])
    parser.add_argument('work', type=lambda x: pathlib.Path(x).resolve())
    parser.add_argument('rest', nargs='*')
    parser.add_argument('--rounds', type=int, default=10)
    parser.add_argument('--until', help='time of day, HH:MM, at which everything stops')
    args = parser.parse_args()
    if args.until:
        global deadline
        hour, minute = map(int, args.until.split(':'))
        deadline = datetime.datetime.now().replace(hour=hour, minute=minute, second=0).timestamp()
    study = Study(args.work)
    os.environ.setdefault('STUDY_QUIET', str(args.work / 'quiet')) # The times when nothing may run.
    if args.step == 'shell':
        package, build, command = args.rest
        done = sandbox(study, package, build, command)
        print(done.stdout + done.stderr, end='')
        return done.returncode
    if args.step in ('profile', 'time'):
        for name in ('probe', 'bandwidth'):
            subprocess.run(['g++', '-O3', '-march=x86-64-v3', HERE / f'{name}.cpp', '-o', study.work / name], check=True)
        if args.step == 'profile':
            again = profile_all(study, args.rest, beside)
            for package in again:
                profile(study, package, PROFILE_CPUS[0], Alone())
            return
        for package in args.rest:
            time_package(study, package, args.rounds)
        return
    os.nice(19)
    versions = {row['package']: row['version'] for name in ('drawn.csv', 'pilot.csv', 'fields.csv') if (HERE / name).exists() for row in csv.DictReader((HERE / name).open())}
    if args.step == 'dependencies': # Almost only downloads, so without the lock.
        for package in args.rest:
            print(package, dependencies(study, package, versions[package]), flush=True)
        return
    if args.step == 'tool' and args.rest:
        return later_tool(study, *args.rest)
    if args.step in ('root', 'tool'):
        turn.take()
        return make_root(study) if args.step == 'root' else make_tool(study, *args.rest)
    global taking_turns
    taking_turns = 'STUDY_JOBSERVER' not in os.environ # pool.py has the lock for its children.
    if args.step == 'extra':
        return extra(study, *args.rest)
    if args.step == 'recheck':
        return recheck(study, *args.rest)
    if args.step == 'test':
        package, part = args.rest
        results = test(study, package, part)
        study.change(package, lambda state: state['builds'][part].update(tests=results))
        return print(package, part, tests_summary(results), flush=True)
    if args.step == 'build' or args.step == 'switch' and args.rest[1:] and args.rest[1] in SWITCHES: # One part of a project, for pool.py.
        package, part = args.rest
        if args.step == 'switch':
            switch(study, package, part)
        else:
            add_build(study, package, part, compiled=study.state(package)['builds'][part] if part == 'original-v3' else None)
        return turn.give()
    for package in args.rest:
        if time_left() < 60:
            return print('stopped before', package)
        if args.step == 'candidate':
            candidate(study, package, versions[package])
            if specification(package).get('kind') == 'C':
                calibrate(study, package)
            turn.give()
            continue
        {'calibrate': calibrate, 'baseline': baseline, 'switch': switch}[args.step](study, package)
        turn.give()


if __name__ == '__main__':
    sys.exit(main())
