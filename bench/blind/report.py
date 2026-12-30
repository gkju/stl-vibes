#!/usr/bin/env python3
"""Turns the records of study.py into tables. README.md defines the outcomes.

    report.py DIR      writes candidates.csv and outcomes.csv next to this file, and prints the shares
    report.py DIR fields   the same for the second study, FIELDS.md: fields-profiles.csv, fields-outcomes.csv and, once every project has an outcome, fields-results.json
    report.py DIR 10   also writes the interim report on the first 10 projects to blind.json, once all of them have an outcome
"""
import collections, csv, json, math, pathlib, random, statistics, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
STUDY_SIZE, PER_UPSTREAM, CHECK = 40, 2, {'limited elsewhere': 2, 'little STL': 4}
KINDS, TARGETS = ('compliant', 'relaxed'), ('zn5', 'v3')
FASTER, SLOWER, RESAMPLES = 1.02, .98, 4000


def rows_of(path):
    return list(csv.DictReader(path.open())) if path.exists() else []


def state_of(work, package):
    path = work / 'state' / f'{package}.json'
    return json.loads(path.read_text()) if path.exists() else {}


def choose(work):
    """Every candidate with its role: study, check, or why it is out. A candidate without a result ends the list, so that the order counts."""
    roles, upstream, checks = {}, collections.Counter(), collections.Counter()
    for row in rows_of(HERE / 'drawn.csv'):
        if row['verdict'] != 'yes':
            continue
        package, state = row['package'], state_of(work, row['package'])
        profile = state.get('profile')
        if sum(role == 'study' for role in roles.values()) == STUDY_SIZE or not (profile or 'outcome' in state):
            break
        if not profile:
            roles[package] = state['outcome']
        elif not profile['fails'] and upstream[row['upstream']] < PER_UPSTREAM:
            upstream[row['upstream']] += 1
            roles[package] = 'study'
        elif not profile['fails']:
            roles[package] = 'passes, but two projects of this upstream are in'
        elif profile['fails'] == ['workload']:
            roles[package] = 'no workload runs'
        else:
            group = 'little STL' if profile['fails'] == ['stl_share'] else 'limited elsewhere'
            checks[group] += 1
            roles[package] = f'check: {group}' if checks[group] <= CHECK[group] else group
    return roles


def choose_fields(work):
    """The projects of FIELDS.md: in the study if they spend a tenth of their cycles in the STL."""
    roles = {}
    for row in rows_of(HERE / 'fields.csv'):
        if row['verdict'] == 'yes':
            state = state_of(work, row['package'])
            share = state.get('profile', {}).get('average', {}).get('stl_share')
            roles[row['package']] = state.get('outcome', 'to do') if share is None else 'study' if share >= .1 else 'little STL'
    return roles


def paired_ratios(runs, baseline, build):
    """For each program, how many times as fast the build was in each round, where both ran on the same group of cores."""
    by = {(r['program'], r['round'], r['build']): r for r in runs if r['value']}
    ratios = collections.defaultdict(list)
    for (program, number, name), run in by.items():
        other = by.get((program, number, baseline))
        if name == build and other and other['l3_mb'] == run['l3_mb']:
            ratios[program].append(float(other['value']) / float(run['value']))
    return ratios


def speedup(ratios, seed):
    """The geometric mean over the programs of their median ratios, with a 95% bootstrap interval over the rounds."""
    centre = lambda sets: math.exp(statistics.fmean(math.log(statistics.median(s)) for s in sets))
    rng, sets = random.Random(seed), list(ratios.values())
    draws = sorted(centre([rng.choices(s, k=len(s)) for s in sets]) for _ in range(RESAMPLES))
    return centre(sets), draws[int(.025 * RESAMPLES)], draws[int(.975 * RESAMPLES) - 1]


def verdict(low, high):
    return 'faster' if low > FASTER else 'slower' if high < SLOWER else 'no clear change'


def broken_tests(builds, build, target):
    """Tests that always pass in the C++20 build, and not always in this one."""
    now = builds[build].get('tests', {})
    always = lambda runs: len(runs) == 3 and all(runs)
    return [name for name, runs in builds[f'cxx20-{target}'].get('tests', {}).items() if always(runs) and not always(now.get(name, []))]


def changed_output(runs, target, build):
    """Programs whose output is the same in every run of the C++20 build, and another one in this build."""
    seen = collections.defaultdict(set)
    for run in runs:
        seen[run['program'], run['build']].add(run['output'])
    return sorted({p for p, name in seen if name == build and len(seen[p, f'cxx20-{target}']) == 1 and seen[p, build] != seen[p, f'cxx20-{target}']})


def outcome(work, package, kind, target):
    state, build = state_of(work, package), f'{kind}-{target}'
    builds, switched = state.get('builds', {}), state.get('switched', {}).get(kind)
    row = {'package': package, 'kind': kind, 'target': target}
    if f'cxx20-{target}' not in builds:
        return row | {'outcome': 'to do'}
    if builds.get(f'cxx20-{target}', {}).get('result') != 'ok':
        return row | {'outcome': 'not C++20'}
    if not switched:
        return row | {'outcome': 'to do'}
    row |= {'tries': 1 + len(switched.get('tries', [])), 'switched': ' '.join(f"{n}x{name.removeprefix('vibes::')}" for name, n in switched['becomes'].items()), 'lines': switched['lines']}
    if switched['exit'] in (124, 134, 139) or switched['exit'] < 0:
        return row | {'outcome': 'tool failed'}
    if not switched['lines']:
        return row | {'outcome': 'nothing switched'}
    if build not in builds and builds.get(f'{kind}-v3', {}).get('result', 'ok') == 'ok':
        return row | {'outcome': 'to do'}
    if builds.get(build, {}).get('result') != 'ok':
        return row | {'outcome': 'does not build'}
    base, runs = builds[f'cxx20-{target}'], rows_of(work / 'times' / f'{package}.csv')
    if base.get('tests') and not builds[build].get('tests'): # Not tested yet.
        return row | {'outcome': 'to do'}
    broken = broken_tests(builds, build, target)
    row |= {'tests': len(base.get('tests', {})), 'broken_tests': len(broken), 'size': round(builds[build]['size'] / base['size'], 3) if base['size'] else '',
            'build_time': round(builds[build]['build_cpu_s'] / base['build_cpu_s'], 2), 'other_output': ' '.join(changed_output(runs, target, build))}
    ratios = paired_ratios(runs, f'cxx20-{target}', build)
    if ratios:
        centre, low, high = speedup(ratios, f'{package} {build}')
        peak = lambda name: statistics.median(float(r['peak_kb']) for r in runs if r['build'] == name and r['value'])
        row |= {'speedup': round(centre, 3), 'low': round(low, 3), 'high': round(high, 3), 'peak_memory': round(peak(build) / peak(f'cxx20-{target}'), 3)}
    return row | {'outcome': 'tests fail' if broken else verdict(low, high) if ratios else 'to do'}


def wilson(hits, n, z=1.96):
    middle, spread = (hits / n + z * z / 2 / n) / (1 + z * z / n), z / (1 + z * z / n) * math.sqrt(hits / n * (1 - hits / n) / n + z * z / 4 / n / n)
    return middle - spread, middle + spread


REASONS = {'not C++20': 'does not compile as C++20, even unswitched', 'tool failed': 'our tool failed', 'does not build': 'does not build after the switch', 'tests fail': 'tests fail after the switch'}


MARCH = {'zn5': 'znver5', 'v3': 'x86-64-v3'}


def results_for(rows, target, chosen):
    """The chosen projects on one target, with the share that is faster and the mean of those that have a number."""
    by, projects = {r['package']: r for r in rows if (r['kind'], r['target'], r['role']) == ('compliant', target, 'study')}, []
    for p in chosen:
        row = by[p]
        number = None if row['outcome'] in REASONS else 1. if row['outcome'] == 'nothing switched' else row.get('speedup')
        projects.append({'name': p, 'speedup': number, 'outcome': row['outcome']} | ({'low': row['low'], 'high': row['high']} if 'low' in row and number else {}) | ({'why': REASONS[row['outcome']]} if row['outcome'] in REASONS else {}))
    numbers, faster = [p['speedup'] for p in projects if p['speedup']], sum(p['outcome'] == 'faster' for p in projects)
    return {'march': MARCH[target], 'faster': faster, 'faster_interval': [round(x, 3) for x in wilson(faster, len(projects))],
            'average': round(math.exp(statistics.fmean(map(math.log, numbers))), 3) if numbers else None, 'averaged': len(numbers), 'projects': projects}


def interim(work, roles, rows, size):
    """The first projects of the study in drawn order, whatever became of them, on both targets. Says why if it is too early."""
    chosen = [p for p, role in roles.items() if role == 'study'][:size]
    candidates = [r['package'] for r in rows_of(HERE / 'drawn.csv') if r['verdict'] == 'yes']
    if len(chosen) < size and list(roles) != candidates:
        return f'only {len(chosen)} projects so far'
    main_result, other = (results_for(rows, target, chosen) for target in TARGETS)
    if todo := [f"{p['name']} ({part['march']})" for part in (main_result, other) for p in part['projects'] if p['outcome'] == 'to do']:
        return f"no outcome yet: {', '.join(todo)}"
    passed_over = collections.Counter(role for role in list(roles.values())[:list(roles).index(chosen[-1])] if role != 'study')
    commit = (work / 'tool' / 'commit').read_text().strip()
    gcc = subprocess.run(['bash', '-c', 'exec "$0" -dumpfullversion', work / 'layers/packages/usr/bin/x86_64-linux-gnu-gcc-15'], capture_output=True, text=True).stdout.strip() or '15'
    (HERE / 'blind.json').write_text(json.dumps({
        'population': len(rows_of(HERE / 'drawn.csv')), 'planned': STUDY_SIZE, 'candidates_looked_at': list(roles).index(chosen[-1]) + 1, 'skipped': sum(passed_over.values()), 'skipped_because': dict(passed_over),
        'commit': commit, 'method': f'Ryzen 9 9950X3D, GCC {gcc}, compliant types, commit {commit[:7]}, std and ours with the same -march'} | main_result | {'without_avx512': other}, indent=1) + '\n')
    return 'written'


def fields_results(work, roles, rows):
    chosen = [p for p, role in roles.items() if role == 'study']
    if todo := [p for p, role in roles.items() if role == 'to do']:
        return f"not profiled: {', '.join(todo)}"
    if not chosen:
        return 'no project spends a tenth of its cycles in the STL'
    main_result, other = (results_for(rows, target, chosen) for target in TARGETS)
    if todo := [f"{p['name']} ({part['march']})" for part in (main_result, other) for p in part['projects'] if p['outcome'] == 'to do']:
        return f"no outcome yet: {', '.join(todo)}"
    shares = {p: state_of(work, p).get('profile', {}).get('average', {}).get('stl_share') for p in roles}
    (HERE / 'fields-results.json').write_text(json.dumps({'chosen_because': 'fields that lean on containers', 'listed': len(roles), 'stl_shares': shares,
        'commit': (work / 'tool' / 'commit').read_text().strip()} | main_result | {'without_avx512': other}, indent=1) + '\n')
    return 'written'


def write(path, rows):
    fields = list(dict.fromkeys(name for row in rows for name in row))
    with path.open('w', newline='') as file:
        writer = csv.DictWriter(file, fields, lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)


def main():
    work, roles = pathlib.Path(sys.argv[1]), None
    fields = sys.argv[2:] == ['fields']
    roles = choose_fields(work) if fields else choose(work)
    write(HERE / ('fields-profiles.csv' if fields else 'candidates.csv'), [{'package': p, 'role': role} | state_of(work, p).get('profile', {}).get('average', {}) for p, role in roles.items()])
    study = [p for p, role in roles.items() if role == 'study']
    profiled = [p for p in roles if state_of(work, p).get('profile', {}).get('average')]
    print(f'{len(roles)} candidates, {len(profiled)} with a profile, {len(study)} in the study')
    rows = [{'role': roles[p]} | outcome(work, p, kind, target) for kind in KINDS for target in TARGETS for p in roles if roles[p] == 'study' or roles[p].startswith('check')]
    write(HERE / ('fields-outcomes.csv' if fields else 'outcomes.csv'), rows)
    for kind in KINDS:
        for target in TARGETS:
            some = [r for r in rows if (r['kind'], r['target'], r['role']) == (kind, target, 'study')]
            counts = collections.Counter(r['outcome'] for r in some)
            speedups = sorted(r['speedup'] for r in some if 'speedup' in r)
            if some:
                low, high = wilson(counts['faster'], len(some))
                print(f"{kind} {target}: faster {counts['faster']} of {len(some)} ({low:.0%} to {high:.0%}), {dict(counts)}, speedups {speedups}")
    false = collections.Counter()
    for p in study:
        for target in TARGETS:
            ratios = paired_ratios(rows_of(work / 'times' / f'{p}.csv'), f'cxx20-{target}', f'cxx20-{target}-again')
            if ratios:
                false[verdict(*speedup(ratios, f'{p} {target} again')[1:])] += 1
    print('control, the same build against itself:', dict(false))
    if fields:
        print('results:', fields_results(work, roles, rows))
    elif len(sys.argv) > 2:
        print('interim report:', interim(work, roles, rows, int(sys.argv[2])))


if __name__ == '__main__':
    main()
