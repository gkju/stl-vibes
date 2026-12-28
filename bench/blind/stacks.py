"""Runs inside the sandbox: what share of a recording's samples is inside the STL parts that README.md names.

    stacks.py perf.data

A sample counts for the outermost such function on its stack, inlined functions included, so the
comparisons, hashes and allocations that a container calls are part of it.
"""
import collections, json, re, subprocess, sys

PARTS = [(part, re.compile(pattern)) for part, pattern in [
    ('sort', r'std::(ranges::)?(__(stable_)?sort_fn::|_?_?(sort|stable_sort|inplace_stable_sort|partial_sort|nth_element)$|__introsort_loop|__final_insertion_sort|__insertion_sort|__unguarded_\w+|__introselect$|__merge_sort\w*|__merge_adaptive\w*|__chunk_insertion_sort|__(nth_element|partial_sort)_fn::)'),
    ('heap', r'std::(priority_queue::|(ranges::__)?(push|pop|make|sort)_heap(_fn::|$)|__(push|pop|make|adjust|sort)_heap$)'),
    ('ordered', r'std::(__cxx1998::)?(map|set|multimap|multiset|_Rb_tree\w*)\b'),
    ('unordered', r'std::(__cxx1998::)?(unordered_\w+|_Hashtable\w*|__detail::(_Map_base|_Insert\w*|_Hashtable\w*|_Hash_node\w*|_Node_\w*|_Local_\w*|_AllocNode|_ReuseOrAllocNode))\b'),
    ('range', r'std::(ranges::__)?(find|count|min_element|max_element|lower_bound|upper_bound|binary_search|accumulate|unique|reverse)(_fn::|$)'),
]]
# The debug information can give an inlined member function without its class. The header it is from tells whose it is.
HEADERS = [(re.compile(pattern), owner) for pattern, owner in [
    (r'/bits/(stl_tree|stl_map|stl_set|stl_multimap|stl_multiset)\.h$', 'std::_Rb_tree::'),
    (r'/bits/(hashtable(_policy)?|unordered_map|unordered_set)\.h$', 'std::_Hashtable::'),
    (r'/bits/(stl_algo|stl_algobase|stl_heap|stl_numeric|ranges_algo)\.h$', 'std::')]]


def bare(name):
    """std::map<int, X<Y>>::operator[](int const&) becomes std::map::operator[]"""
    name = re.sub(r'operator(<<|>>|<=>|<=|>=|<|>|->\*?)', 'operatorX', name)
    out, depth = [], 0
    for c in name:
        depth += (c == '<') - (c == '>')
        if depth == 0 and c != '>':
            out.append(c)
    name = ''.join(out).replace('(anonymous namespace)', 'anon').replace('operator()', 'operatorcall').split('(')[0].strip()
    return name[name.find(' std::') + 1:] if 'operator' in name else name.split(' ')[-1]


def qualified(name, file):
    return name if '::' in bare(name) else next((owner + name for pattern, owner in HEADERS if pattern.search(file or '')), name)


def part(name, known={}):
    if name not in known:
        known[name] = next((p for p, pattern in PARTS if pattern.match(bare(name))), None)
    return known[name]


def stacks(recording):
    """Each sample as function names, outermost first."""
    text = subprocess.run(['perf', 'script', '-i', recording, '-F', 'ip,sym,dso', '--no-inline', '--show-mmap-events'], capture_output=True, text=True, errors='replace').stdout
    loaded, samples, stack = {}, [], []
    for line in text.splitlines() + ['']:
        if 'PERF_RECORD_MMAP' in line:
            if m := re.search(r'\[(0x[0-9a-f]+)\((0x[0-9a-f]+)\) @ (0x[0-9a-f]+|0) .*?\]: \S+ (\S+)', line):
                loaded.setdefault(m[4], int(m[1], 16) - int(m[3], 16))
        elif m := re.match(r'^\s+([0-9a-f]+) (.*) \((.*)\)$', line):
            # A return address may already belong to the next line, so callers are looked up one byte before.
            stack.append((int(m[1], 16) - bool(stack), m[2], m[3]))
        elif stack:
            samples.append(stack)
            stack = []
    wanted = collections.defaultdict(set)
    for stack in samples:
        for address, _, file in stack:
            if file.startswith('/study/'):
                wanted[file].add(address)
    names = {}
    for file, addresses in wanted.items():
        header = subprocess.run(['readelf', '-lW', file], capture_output=True, text=True).stdout
        segments = [tuple(int(x, 16) for x in m) for m in re.findall(r'LOAD\s+(0x\w+)\s+(0x\w+)\s+0x\w+\s+(0x\w+)', header)]
        def in_file(address):
            offset = address - loaded.get(file, 0)
            return next((offset - o + v for o, v, size in segments if o <= offset < o + size), offset)
        addresses = sorted(addresses)
        found = subprocess.run(['llvm-symbolizer-21', '--obj=' + file, '--output-style=JSON'], input='\n'.join(hex(in_file(a)) for a in addresses) + '\n', capture_output=True, text=True).stdout
        for address, line in zip(addresses, found.splitlines()):
            names[file, address] = [qualified(s['FunctionName'], s.get('StartFileName') or s.get('FileName')) for s in json.loads(line).get('Symbol', [])]
    for stack in samples:
        yield [name for address, symbol, file in reversed(stack) for name in reversed(names.get((file, address)) or [symbol])]


def main():
    parts, users, leaves, total = collections.Counter(), collections.Counter(), collections.Counter(), 0
    for frames in stacks(sys.argv[1]):
        total += 1
        leaves[bare(frames[-1])[:80]] += 1
        for caller, name in zip(['?', *frames], frames):
            if p := part(name):
                parts[p] += 1
                users[f'{bare(name)[:80]} from {bare(caller)[:80]}'] += 1
                break
    share = lambda counter, n: {k: round(v / max(1, total), 4) for k, v in counter.most_common(n)}
    print(json.dumps({'samples': total, 'stl_share': round(parts.total() / max(1, total), 4), 'parts': share(parts, 9), 'users': share(users, 5), 'hottest': share(leaves, 5)}))


main()
