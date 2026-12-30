"""table.py FILES: medians over all runs in ns; std, then each label's own library."""
import collections, statistics, sys
seen, rows, labels, sizes = collections.defaultdict(list), [], [], []
for name in sys.argv[1:]:
    for line in open(name):
        label, kind, type_, op, size, who, t = line.split()
        column = 'std' if who == 'std' else label
        seen[kind, type_, op, column, int(size)].append(float(t))
        for value, order in (((kind, type_, op), rows), (column, labels), (int(size), sizes)):
            if value not in order: order.append(value)
labels.sort(key=lambda x: x != 'std')
print(' ' * 38 + ''.join(f'{s:8}' for s in sizes))
for row in rows:
    for label in labels:
        cells = [seen.get((*row, label, s)) for s in sizes]
        print(f'{row[0]:8}{row[1]:4}{row[2]:12}{label:14}' + ''.join(f'{statistics.median(c):8.1f}' if c else ' ' * 8 for c in cells))
