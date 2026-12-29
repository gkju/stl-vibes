"""Runs inside the sandbox: starts the commands of one run, and prints their time and memory as JSON."""
import glob, hashlib, json, os, shutil, sys, time

job = json.load(sys.stdin)
out = os.open('/study/output', os.O_WRONLY | os.O_CREAT | os.O_TRUNC)
null = os.open('/dev/null', os.O_RDWR)
actions = [(os.POSIX_SPAWN_DUP2, null, 0), (os.POSIX_SPAWN_DUP2, out, 1), (os.POSIX_SPAWN_DUP2, null, 2)]
env = os.environ | job.get('environment', {}) | {'PADDING': 'x' * job['padding']}
os.chdir(job.get('folder', '/study/build'))
peak, cpu, kernel, wall, failed = 0, 0.0, 0.0, 0.0, 0
digest = hashlib.sha256()
for turn in range(job.get('repeat', 1)):
    for argv in job['commands']:
        for path in glob.glob('/study/scratch/*'): # Each command starts without the files of the one before.
            shutil.rmtree(path) if os.path.isdir(path) else os.remove(path)
        start = time.perf_counter()
        pid = os.posix_spawnp(argv[0], argv, env, file_actions=actions)
        _, status, usage = os.wait4(pid, 0)
        wall += time.perf_counter() - start
        peak, cpu = max(peak, usage.ru_maxrss), cpu + usage.ru_utime + usage.ru_stime
        kernel += usage.ru_stime
        failed += status != job.get('status', 0)
        if not turn:
            for path in sorted(x for pattern in job.get('writes', []) for x in glob.glob(pattern, recursive=True) if os.path.isfile(x)):
                digest.update(open(path, 'rb').read())
digest.update(open('/study/output', 'rb').read())
print(json.dumps({'wall': wall, 'cpu': cpu, 'kernel': kernel, 'peak_kb': peak, 'failed': failed, 'status': status, 'output': digest.hexdigest()[:16]}))
