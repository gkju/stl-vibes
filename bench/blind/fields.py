#!/usr/bin/env python3
"""Lists the candidates of the second study, established software in fields that lean on containers. FIELDS.md has the rule.

    fields.py next DIR                        visit packages, the most installed first, until every field has its number
    fields.py decide DIR PACKAGE yes|no REASON
"""
import collections, concurrent.futures, csv, gzip, pathlib, re, sys
import draw

TABLE = pathlib.Path(__file__).with_name('fields.csv')
COLUMNS = ['field', 'rank', 'package', 'version', 'upstream', 'cxx_lines', 'cxx_share', 'uses_in_1000_lines', 'verdict', 'reason']
MATH = {'math', 'science'}
# Name, how many (the first 4, 4, 3 and 4 on 29 December 2026, two more of each on the 30th), sections of the binary packages, and what one of their short descriptions has to contain. A package is in the first field that fits.
FIELDS = [
    ('solvers', 6, MATH | {'devel', 'libs', 'libdevel', 'misc', 'python'},
     r'\b(solver|(linear|integer|quadratic|constraint|mathematical) programming|satisfiab\w*|SAT|SMT|theorem prover|(numerical|nonlinear|combinatorial|convex) optimi[sz]ation|MILP|ILP)\b'),
    ('graphics and geometry', 6, MATH | {'graphics', 'libs', 'libdevel'},
     r'\b(3D|CAD|mesh(es|ing)?|geometr\w*|triangulat\w*|render(er|ing)?|ray.?trac\w*|computer graphics|point clouds?|polygons?|scene graph)\b'),
    ('build tools', 5, {'devel'}, r'\b(build (system|tool)|linker|compiler|compil\w+ (cache|database)|assembler|static analy\w+|code generator)\b'),
    ('numeric and scientific', 6, MATH, ''),
]
# Timed elsewhere in this repository, or being timed there now.
ELSEWHERE = re.compile(r'cmake|ninja-build|doxygen|protobuf|poppler|tesseract|ledger|cura-engine|llvm-toolchain-.*|hunspell|ccache|generate-ninja|vcpkg')


def frame(lists):
    sections, about, rank, fields = collections.defaultdict(set), collections.defaultdict(list), {}, {name: [] for name, *_ in FIELDS}
    for part in ('main', 'universe'):
        for binary in draw.stanzas(lists / f'Packages-{part}.xz'):
            source = binary.get('Source', binary['Package']).split()[0]
            sections[source].add(binary['Section'].split('/')[-1])
            about[source].append(binary['Description'].split('\n')[0])
    for line in gzip.open(lists / 'popcon-source-by-inst.gz', 'rt', errors='replace'):
        if m := re.match(r'(\d+)\s+(\S+)\s+\d+', line):
            rank.setdefault(m[2], int(m[1]))
    for source in draw.frame(lists, 10**9):
        package = source['Package']
        for name, _, where, words in FIELDS:
            if sections[package] & where and any(re.search(words, text, re.I) for text in about[package]):
                fields[name].append((rank[package], source))
                break
    return {name: sorted(some, key=lambda x: x[0]) for name, some in fields.items()}


def examine(field, rank, source, work, excluded, profiled):
    package = source['Package']
    row = {'field': field, 'rank': rank, 'package': package, 'version': source['Version'], 'upstream': draw.upstream(source), 'verdict': 'no'}
    if excluded.fullmatch(package) or ELSEWHERE.fullmatch(package):
        return row | {'reason': 'excluded'}
    if package in profiled:
        return row | {'reason': 'profiled in the first study'}
    root = draw.fetch(source, work / 'projects' / package)
    lines = draw.code_lines(root)
    share = lines['c++'] / max(1, lines.total())
    row |= {'cxx_lines': lines['c++'], 'cxx_share': f'{share:.2f}'}
    if not 5000 <= lines['c++'] <= 500000 or share < .5:
        return row | {'reason': 'size or share of C++'}
    row['uses_in_1000_lines'] = f"{draw.stl_uses(root, lines['c++']):.2f}"
    if draw.stl_uses(root, lines['c++']) < draw.USES_NEEDED:
        return row | {'reason': 'hardly uses the STL'}
    return row | {'verdict': '', 'reason': f"benchmarks {draw.benchmarks(root)[:12]}, programs {draw.programs(work / 'lists').get(package, [])[:12]}"}


def main():
    work, rows = pathlib.Path(sys.argv[2]).resolve(), list(csv.DictReader(TABLE.open())) if TABLE.exists() else []
    if sys.argv[1] == 'decide':
        row = next(r for r in rows if r['package'] == sys.argv[3] and not r['verdict'])
        row |= {'verdict': sys.argv[4], 'reason': ' '.join(sys.argv[5:])}
    else:
        here = pathlib.Path(__file__)
        excluded = re.compile('|'.join(line for line in here.with_name('exclude.txt').read_text().split('\n') if line and line[0] != '#'))
        profiled = {row['package'] for row in csv.DictReader(here.with_name('first-65.csv').open()) if row['result'] != 'not tried'}
        lists = frame(work / 'lists')
        with concurrent.futures.ProcessPoolExecutor(8) as pool:
            jobs = {}
            while True:
                for name, wanted, *_ in FIELDS:
                    mine = [r for r in rows if r['field'] == name]
                    missing = wanted - sum(r['verdict'] != 'no' for r in mine)
                    some = lists[name][len(mine):len(mine) + missing]
                    jobs[name] = [pool.submit(examine, name, rank, source, work, excluded, profiled) for rank, source in some]
                if not any(jobs.values()):
                    break
                for name in jobs:
                    rows += [job.result() for job in jobs[name]]
                    for job in jobs[name]:
                        r = job.result(); print(r['field'], r['rank'], r['package'], r.get('cxx_lines'), r.get('uses_in_1000_lines'), r['verdict'] or '?', r['reason'][:300], flush=True)
    with TABLE.open('w', newline='') as file:
        writer = csv.DictWriter(file, COLUMNS, lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)


if __name__ == '__main__':
    main()
