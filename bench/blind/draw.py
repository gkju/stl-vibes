#!/usr/bin/env python3
"""Draws the candidates of the blind study. README.md has the rule.

    draw.py lists DIR            download the package lists, check Ubuntu's signature, write frame.csv
    draw.py next DIR             visit packages in the drawn order up to at least the next ten that need a decision
    draw.py uses DIR             how often each candidate names the STL in its source, next to its profile, in uses.csv
    draw.py decide DIR PACKAGE yes|no A|B|- REASON
"""
import argparse, collections, concurrent.futures, csv, functools, gzip, hashlib, json, lzma, os, pathlib, re, shutil, subprocess, sys, tarfile, urllib.parse, urllib.request

ARCHIVE = 'https://archive.ubuntu.com/ubuntu'
SUITE = f'{ARCHIVE}/dists/resolute'
LISTS = {'InRelease': f'{SUITE}/InRelease', 'Contents-amd64.gz': f'{SUITE}/Contents-amd64.gz',
         'popcon-source-by-inst.gz': 'https://popcon.debian.org/source/by_inst.gz'} | {
    f'{kind}-{part}.xz': f'{SUITE}/{part}/{folder}/{kind}.xz'
    for part in ('main', 'universe') for kind, folder in (('Sources', 'source'), ('Packages', 'binary-amd64'))}
KEYRING = '/usr/share/keyrings/ubuntu-archive-keyring.gpg'
BEACON = 'https://api.drand.sh/v2/beacons/quicknet/rounds/35225212'
AMD64 = {'any', 'amd64', 'linux-any', 'any-amd64', 'linux-amd64'}
CODE_HOSTS = {'github.com', 'gitlab.com', 'codeberg.org', 'bitbucket.org', 'salsa.debian.org', 'gitlab.freedesktop.org', 'sourceforge.net'}
SHARED_DOMAINS = {'sourceforge.net', 'sourceforge.io', 'github.io', 'gitlab.io', 'readthedocs.io', 'freedesktop.org'}
RANKED, WANTED, PER_UPSTREAM, BATCH = 5000, 200, 5, 10
FRAME = pathlib.Path(__file__).with_name('frame.csv')
# Drawn from only if too few candidates of the frame pass the filter.
EXTENSION, EXTENSION_RANKED, PILOT = pathlib.Path(__file__).with_name('extension.csv'), 12000, {'librime', 'rocs', 'qt6-grpc'}
FIELDS = ['visited', 'package', 'version', 'section', 'upstream', 'cxx_lines', 'cxx_share', 'verdict', 'workload', 'reason']

BUNDLED = {'third_party', 'thirdparty', '3rdparty', '3rd_party', 'third-party', '3rd-party', 'external', 'externals', 'extern', 'ext',
           'vendor', 'vendored', 'bundled', 'deps', 'contrib', 'subprojects', 'node_modules', 'debian', '.pc', '.git'}
CXX = {'.cpp', '.cc', '.cxx', '.c++', '.C', '.hpp', '.hh', '.hxx', '.ipp', '.tpp', '.inl'}
OTHER = {'.c', '.py', '.java', '.js', '.ts', '.rs', '.go', '.vala', '.m', '.mm', '.cs', '.pl', '.rb', '.f90', '.f', '.qml', '.S', '.swift', '.kt', '.lua', '.php'}
TESTS = {'cmake': re.compile(r'\b(add_test|gtest_discover_tests|gtest_add_tests|catch_discover_tests|doctest_discover_tests|ecm_add_tests?|qt_add_test|qt_internal_add_test)\s*\(', re.I),
         'meson': re.compile(r'(?<![\w.])test\s*\(')}
BENCH_NAME = re.compile(r'bench|(?<![a-z])(perf|perftests?|performance|speedtests?)(?![a-z])', re.I)
BENCH_CODE = re.compile(r'\bmain\s*\(|\bBENCHMARK|\bQBENCHMARK|\bQTEST')
GRAPHICAL = re.compile(r'^(libqt\d*(gui|widgets|quick|qml)|qt\d-.*|libgtk|libx11|libxcb|libsdl|libwayland|libgl1|libopengl|libegl|libwx|libfltk|libkf\d*(widgets|xmlgui|windowsystem))')


# Packages of the extension are skipped below this many uses of the STL parts of the filter in 1,000 lines of C++.
USES_NEEDED = .5
CONTAINERS = 'map|set|multimap|multiset|unordered_map|unordered_set|unordered_multimap|unordered_multiset|priority_queue'
FUNCTIONS = ('sort|stable_sort|inplace_stable_sort|partial_sort|nth_element|push_heap|pop_heap|make_heap|sort_heap|find|count|min_element|max_element|'
             'lower_bound|upper_bound|binary_search|accumulate|unique|reverse')
USE = re.compile(rf'\bstd::(?:(?:{CONTAINERS})\s*<|(?:ranges::)?(?:{FUNCTIONS})\s*\()'.encode())
BARE_USE = re.compile(rf'(?<![\w:.>])(?:{CONTAINERS})\s*<'.encode()) # In projects that import names of std.
IMPORT = re.compile(rf'\busing\s+(?:namespace\s+std\b|std::(?:{CONTAINERS})\b)'.encode())
NOT_PRODUCT = re.compile(r'(unit)?_?(auto)?tests?|testing|examples?|benchmarks?', re.I)


def stanzas(path):
    """The entries of a Debian control file, with continued lines joined."""
    for text in lzma.open(path, 'rt').read().split('\n\n'):
        entry, key = {}, None
        for line in text.splitlines():
            if line[:1] in ' \t':
                entry[key] += '\n' + line.strip()
            else:
                key, value = line.split(':', 1)
                entry[key] = value.strip()
        if entry:
            yield entry


def names(relations):
    return {re.split(r'[\s(\[<:]', item.strip())[0] for item in re.split(r'[,|]', relations)} - {''}


def upstream(source):
    """Who makes it: the account on a code host, else the registered domain."""
    if re.match(r'qt\d?-|qt.*-opensource-src', source['Package']): # Most of these name no home page.
        return 'qt.io'
    url = urllib.parse.urlparse(source.get('Homepage', ''))
    host, path = (url.hostname or source['Package']).removeprefix('www.'), url.path.lower().strip('/').split('/')
    if host in CODE_HOSTS:
        owner = path[1] if path[0] in ('projects', 'p') and len(path) > 1 else path[0]
        return 'kde.org' if owner == 'kde' else f'{host}/{owner}'
    labels = host.split('.')
    shared = '.'.join(labels[-2:]) in SHARED_DOMAINS or len(labels) > 2 and labels[-2] in ('co', 'com', 'org', 'ac', 'edu')
    return '.'.join(labels[-3 if shared else -2:])


def frame(lists, last=RANKED):
    """What can be drawn, by the first three conditions of README.md."""
    rank = {}
    for line in gzip.open(lists / 'popcon-source-by-inst.gz', 'rt', errors='replace'):
        if m := re.match(r'(\d+)\s+(\S+)\s+\d+', line):
            rank.setdefault(m[2], int(m[1]))
    for part in ('main', 'universe'):
        for source in stanzas(lists / f'Sources-{part}.xz'):
            needs = names(','.join(source.get(k, '') for k in ('Build-Depends', 'Build-Depends-Arch', 'Build-Depends-Indep')))
            if rank.get(source['Package'], last + 1) <= last and needs & {'cmake', 'meson'} and AMD64 & set(source['Architecture'].split()):
                yield source


def code_lines(root):
    """Lines that are not blank, by language. A .h file counts as C or C++ like most of the project's other files."""
    count = collections.Counter()
    for path in own_files(root):
        kind = 'c++' if path.suffix in CXX else 'header' if path.suffix == '.h' else path.suffix if path.suffix in OTHER else None
        if kind:
            count[kind] += sum(1 for line in path.open('rb') if line.strip())
    count['c++' if count['c++'] >= count['.c'] else '.c'] += count.pop('header', 0)
    return count


def stl_uses(root, lines):
    """How often the project's C++ code, without tests, examples and benchmarks, names the STL parts of the filter, in 1,000 lines."""
    texts = [path.read_bytes() for path in own_files(root) if path.suffix in CXX | {'.h'} and not any(NOT_PRODUCT.fullmatch(part) for part in path.relative_to(root).parts[:-1])]
    found = sum(len(USE.findall(text)) for text in texts)
    if any(IMPORT.search(text) for text in texts):
        found += sum(len(BARE_USE.findall(text)) for text in texts)
    return 1000 * found / max(1, lines)


def own_files(root):
    for path in sorted(root.rglob('*')):
        inner = path.relative_to(root)
        if path.is_file() and not path.is_symlink() and not BUNDLED & {part.lower() for part in inner.parts[:-1]}:
            yield path


def has_tests(root):
    return any(TESTS[kind].search(path.read_text(errors='replace'))
               for path in own_files(root)
               for kind in [{'CMakeLists.txt': 'cmake', 'meson.build': 'meson'}.get(path.name, 'cmake' if path.suffix == '.cmake' else None)] if kind)


def benchmarks(root):
    return [str(inner) for path in own_files(root) for inner in [path.relative_to(root)]
            if path.suffix in CXX | {'.c'} and BENCH_NAME.search(str(inner)) and BENCH_CODE.search(path.read_text(errors='replace'))]


@functools.cache
def programs(lists):
    """Programs in /usr/bin by source package, without packages that depend on a graphical toolkit."""
    source_of = {}
    for part in ('main', 'universe'):
        for binary in stanzas(lists / f'Packages-{part}.xz'):
            if not any(GRAPHICAL.match(name) for name in names(binary.get('Depends', ''))):
                source_of[binary['Package']] = binary.get('Source', binary['Package']).split()[0]
    found = collections.defaultdict(list)
    for line in gzip.open(lists / 'Contents-amd64.gz', 'rt', errors='replace'):
        if line.startswith('usr/bin/'):
            path, owners = line.rsplit(None, 1)
            for owner in owners.split(','):
                if source := source_of.get(owner.rsplit('/', 1)[-1]):
                    found[source].append(path.strip().removeprefix('usr/bin/'))
    return found


def fetch(source, folder):
    """Downloads a source package, checks it against the signed list, and unpacks it with Ubuntu's patches."""
    folder.mkdir(parents=True, exist_ok=True)
    for line in source['Checksums-Sha256'].split('\n')[1:]:
        digest, _, name = line.split()
        path = folder / name
        if not path.exists():
            part = path.with_name(f'{name}.{os.getpid()}')
            subprocess.run(['curl', '-sfL', '--retry', '5', '-o', part, f"{ARCHIVE}/{source['Directory']}/{name}"], check=True)
            part.rename(path)
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            sys.exit(f'{name}: wrong checksum')
    root = folder / 'source'
    if not root.exists():
        part = folder / f'source.{os.getpid()}'
        subprocess.run(['dpkg-source', '--no-check', '-x', next(folder.glob('*.dsc')), part], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            part.rename(root)
        except OSError: # Another process was faster.
            shutil.rmtree(part)
    return root


def examine(source, work, excluded, extension):
    """The row of one package, without condition 4. An empty verdict means that condition 5 needs a decision."""
    package = source['Package']
    row = {'package': package, 'version': source['Version'], 'section': source['Section'], 'upstream': upstream(source)}
    if excluded.fullmatch(package):
        return row | {'verdict': 'no', 'reason': 'excluded'}
    root = fetch(source, work / 'projects' / package)
    lines = code_lines(root)
    share = lines['c++'] / max(1, lines.total())
    row |= {'cxx_lines': lines['c++'], 'cxx_share': f'{share:.2f}'}
    if not 5000 <= lines['c++'] <= 500000 or share < .5:
        return row | {'verdict': 'no', 'reason': 'size or share of C++'}
    if not has_tests(root):
        return row | {'verdict': 'no', 'reason': 'no tests'}
    if extension and (uses := stl_uses(root, lines['c++'])) < USES_NEEDED:
        return row | {'verdict': 'no', 'reason': f'{uses:.2f} uses of the STL in 1,000 lines'}
    bench, tools = benchmarks(root), programs(work / 'lists').get(package, [])
    if not bench and not tools:
        return row | {'verdict': 'no', 'reason': 'no benchmark and no command-line program'}
    return row | {'verdict': '', 'reason': json.dumps({'benchmarks': bench, 'programs': tools})}


def save(table, rows):
    with table.open('w', newline='') as file:
        writer = csv.DictWriter(file, FIELDS, lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('step', choices=['lists', 'next', 'uses', 'decide'])
    parser.add_argument('work', type=pathlib.Path)
    parser.add_argument('decision', nargs='*')
    parser.add_argument('--table', type=pathlib.Path, default=pathlib.Path(__file__).with_name('drawn.csv'))
    parser.add_argument('--extend', action='store_true', help='go on with the less popular packages of extension.csv')
    args = parser.parse_args()
    lists = args.work / 'lists'

    if args.step == 'lists':
        lists.mkdir(parents=True, exist_ok=True)
        for name, url in LISTS.items():
            if not (lists / name).exists():
                subprocess.run(['curl', '-sfL', '-o', lists / name, url], check=True)
        subprocess.run(['gpgv', '--keyring', KEYRING, lists / 'InRelease'], check=True)
        signed = (lists / 'InRelease').read_text()
        for name, url in LISTS.items():
            if url.startswith(SUITE) and name != 'InRelease':
                digest = hashlib.sha256((lists / name).read_bytes()).hexdigest()
                if not re.search(rf'^ {digest} +\d+ {re.escape(url.removeprefix(SUITE + "/"))}$', signed, re.M):
                    sys.exit(f'{name} is not the signed file')
        inside = {(s['Package'], s['Version']) for s in frame(lists)}
        wider = {(s['Package'], s['Version']) for s in frame(lists, EXTENSION_RANKED) if s['Package'] not in PILOT} - inside
        for path, packages in ((FRAME, inside), (EXTENSION, wider)):
            with path.open('w', newline='') as file:
                csv.writer(file, lineterminator='\n').writerows(sorted(packages))
        return

    rows = list(csv.DictReader(args.table.open())) if args.table.exists() else []
    if args.step == 'uses':
        with pathlib.Path(__file__).with_name('uses.csv').open('w', newline='') as file:
            writer = csv.writer(file, lineterminator='\n')
            writer.writerow(['package', 'uses_in_1000_lines', 'would_be_skipped', 'stl_share', 'passes'])
            for row in rows:
                if row['verdict'] == 'yes':
                    uses, state = stl_uses(args.work / 'projects' / row['package'] / 'source', int(row['cxx_lines'])), args.work / 'state' / f"{row['package']}.json"
                    profile = json.loads(state.read_text()).get('profile') if state.exists() else None
                    writer.writerow([row['package'], f'{uses:.2f}', 'yes' if uses < USES_NEEDED else 'no', profile['average'].get('stl_share', '') if profile else '',
                                     '' if not profile else 'no' if profile['fails'] else 'yes'])
        return
    if args.step == 'decide':
        package, verdict, workload, *reason = args.decision
        row = next((row for row in rows if row['package'] == package and not row['verdict']), None)
        if verdict not in ('yes', 'no') or workload not in ('A', 'B', '-') or not row:
            sys.exit('nothing to decide, or not a decision')
        row |= {'verdict': verdict, 'workload': workload, 'reason': ' '.join(reason)}
    else:
        seed = json.load(urllib.request.urlopen(BEACON))['signature']
        # The popularity list changes every day, so the frame that was committed before the seed existed is what counts.
        known, order = {(s['Package'], s['Version']): s for s in frame(lists, EXTENSION_RANKED)}, []
        frame_ = {tuple(row) for row in csv.reader(FRAME.open())}
        for path in [FRAME, *([EXTENSION] if args.extend else [])]:
            order += sorted((known[tuple(row)] for row in csv.reader(path.open())), key=lambda s: hashlib.sha256(f"{seed}:{s['Package']}".encode()).digest())
        excluded = re.compile('|'.join(line for line in pathlib.Path(__file__).with_name('exclude.txt').read_text().split('\n') if line and line[0] != '#'))
        if any(not row['verdict'] for row in rows):
            sys.exit('decide first: ' + ' '.join(row['package'] for row in rows if not row['verdict']))
        taken = collections.Counter(row['upstream'] for row in rows if row['verdict'] == 'yes')
        with concurrent.futures.ProcessPoolExecutor(4) as pool:
            while sum(not row['verdict'] for row in rows) < BATCH and taken.total() < WANTED and len(rows) < len(order):
                some = order[len(rows):len(rows) + 16]
                for row in pool.map(examine, some, [args.work] * len(some), [excluded] * len(some), [(s['Package'], s['Version']) not in frame_ for s in some]):
                    if not row['verdict'] and taken[row['upstream']] >= PER_UPSTREAM:
                        row |= {'verdict': 'no', 'reason': 'enough candidates of this upstream'}
                    rows.append({'visited': len(rows) + 1} | row)
                save(args.table, rows)
    save(args.table, rows)


if __name__ == '__main__':
    main()
