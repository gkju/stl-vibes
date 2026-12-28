"""Runs inside the sandbox: starts the commands of one run, and prints their time and memory as JSON."""
import json, os, sys, time

job = json.load(sys.stdin)
out = os.open('/study/output', os.O_WRONLY | os.O_CREAT | os.O_TRUNC)
null = os.open('/dev/null', os.O_RDWR)
actions = [(os.POSIX_SPAWN_DUP2, null, 0), (os.POSIX_SPAWN_DUP2, out, 1), (os.POSIX_SPAWN_DUP2, null, 2)]
env = dict(os.environ, PADDING='x' * job['padding'])
os.chdir(job.get('folder', '/study/build'))
peak, cpu, kernel, failed = 0, 0.0, 0.0, 0
start = time.perf_counter()
for _ in range(job.get('repeat', 1)):
    for argv in job['commands']:
        pid = os.posix_spawnp(argv[0], argv, env, file_actions=actions)
        _, status, usage = os.wait4(pid, 0)
        peak, cpu = max(peak, usage.ru_maxrss), cpu + usage.ru_utime + usage.ru_stime
        kernel += usage.ru_stime
        failed += status != job.get('status', 0)
print(json.dumps({'wall': time.perf_counter() - start, 'cpu': cpu, 'kernel': kernel, 'peak_kb': peak, 'failed': failed}))
