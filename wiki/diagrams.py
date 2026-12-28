"""Draws the wiki's diagrams as SVG. Run through build.py.

Colours always mean the same thing: amber is your data, blue is a pointer,
grey is bookkeeping, dashed is unused space and red marks the point being made.
"""

from html import escape

# Used when a diagram is shown as an image, as on GitHub. The HTML version
# drops this and styles the same class names from page.html.
STYLE = """
text{font:600 13px system-ui,-apple-system,"Segoe UI",sans-serif;fill:#111}
.note{font-weight:400;fill:#444}.title{font-size:15px;font-weight:700}
.data{fill:#ffb400}.ptr{fill:#0a5cff}.meta{fill:#dfe3e8}.hot{fill:#e6261f}.ink{fill:#111}
.free{fill:none;stroke:#8a919b;stroke-dasharray:4 3}
.on-ptr,.on-hot,.on-ink{fill:#fff}
.line{fill:none;stroke:#111;stroke-width:2}.link{fill:none;stroke:#0a5cff;stroke-width:2}
.warn{fill:none;stroke:#e6261f;stroke-width:2}
.head-line{fill:#111}.head-link{fill:#0a5cff}.head-warn{fill:#e6261f}
"""


class Drawing:
    def __init__(self, width, height, label):
        self.width, self.height, self.label = width, height, label
        self.parts = []

    def text(self, x, y, s, cls="", anchor="start"):
        self.parts.append(f'<text x="{x}" y="{y}" class="{cls}" text-anchor="{anchor}">{escape(s)}</text>')

    def note(self, x, y, s, anchor="start"):
        self.text(x, y, s, "note", anchor)

    def title(self, x, y, s, anchor="start"):
        self.text(x, y, s, "title", anchor)

    def box(self, x, y, w, h, kind, s="", sub=""):
        self.parts.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="4" class="{kind}"/>')
        cx, cy = x + w / 2, y + h / 2
        if sub:
            self.text(cx, cy - 3, s, f"on-{kind}", "middle")
            self.text(cx, cy + 14, sub, f"on-{kind} note", "middle")
        elif s:
            self.text(cx, cy + 5, s, f"on-{kind}", "middle")

    def row(self, x, y, w, h, cells, gap=2):
        """Boxes side by side. A cell is (kind, text) and '' means unused."""
        for i, (kind, s) in enumerate(cells):
            self.box(x + i * (w + gap), y, w, h, kind, s)

    def circle(self, x, y, r, kind, s):
        self.parts.append(f'<circle cx="{x}" cy="{y}" r="{r}" class="{kind}"/>')
        self.text(x, y + 5, s, f"on-{kind}", "middle")

    def arrow(self, points, kind="link", head=True):
        d = "M" + " L".join(f"{x} {y}" for x, y in points)
        self.parts.append(f'<path d="{d}" class="{kind}"/>')
        if head:
            (x0, y0), (x1, y1) = points[-2:]
            n = max(((x1 - x0) ** 2 + (y1 - y0) ** 2) ** 0.5, 1)
            ux, uy = (x1 - x0) / n, (y1 - y0) / n
            bx, by = x1 - 9 * ux, y1 - 9 * uy
            tri = f"{x1:.1f},{y1:.1f} {bx - 5 * uy:.1f},{by + 5 * ux:.1f} {bx + 5 * uy:.1f},{by - 5 * ux:.1f}"
            self.parts.append(f'<polygon points="{tri}" class="head-{kind}"/>')

    def svg(self, standalone):
        pad = 16 if standalone else 0
        w, h = self.width + 2 * pad, self.height + 2 * pad
        head = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{-pad} {-pad} {w} {h}" '
                f'role="img" aria-label="{escape(self.label)}"')
        if not standalone:
            return head + ">" + "".join(self.parts) + "</svg>"
        card = f'<rect x="{-pad}" y="{-pad}" width="{w}" height="{h}" rx="10" fill="#fff"/>'
        return head + f' width="{w}" height="{h}">\n<style>{STYLE}</style>\n{card}\n' + "\n".join(self.parts) + "\n</svg>\n"


def one_int():
    d = Drawing(720, 306, "Bytes used to store one int in each container with GCC, drawn to scale")
    d.title(0, 14, "Heap bytes for each int you store (GCC, drawn to scale)")
    scale, x0 = 11, 210
    rows = [
        ("vector, flat_set", [("data", 4, "4")], "nothing extra, values touch"),
        ("deque", [("data", 4, "4")], "in blocks of 128 ints"),
        ("forward_list", [("ptr", 8, "next"), ("data", 4, "4"), ("free", 4, "")], "16 bytes"),
        ("unordered_set", [("ptr", 8, "next"), ("data", 4, "4"), ("free", 4, "")], "16 bytes, plus an 8-byte bucket"),
        ("list", [("ptr", 8, "next"), ("ptr", 8, "prev"), ("data", 4, "4"), ("free", 4, "")], "24 bytes"),
        ("set", [("meta", 4, "flag"), ("free", 4, ""), ("ptr", 8, "parent"), ("ptr", 8, "left"),
                 ("ptr", 8, "right"), ("data", 4, "4"), ("free", 4, "")], "40"),
    ]
    for i, (name, cells, note) in enumerate(rows):
        y, x = 36 + i * 45, x0
        d.text(x0 - 14, y + 21, name, "", "end")
        for kind, size, s in cells:
            d.box(x + 1, y, size * scale - 2, 32, kind, s)
            x += size * scale
        d.note(x + 10, y + 21, note)
    return d


def string():
    d = Drawing(720, 408, "A short string sits inside the object. A long string sits on the heap and the object points to it.")
    d.title(0, 14, 'GCC: "hi" fits inside the 32-byte object')
    def gcc(y, tail):
        d.box(0, y, 88, 40, "ptr", "pointer", "8 bytes")
        d.box(92, y, 88, 40, "meta", "size", "8 bytes")
        tail(184, y)
    def small(x, y):
        d.row(x, y, 24, 40, [("data", "h"), ("data", "i"), ("hot", "0")] + [("free", "")] * 5)
        d.note(x + 218, y + 25, "16-byte buffer: 15 chars and a zero")
    gcc(28, small)
    d.arrow([(44, 68), (44, 86), (196, 86), (196, 71)])
    d.note(208, 92, "the pointer aims at the string's own buffer")

    d.title(0, 134, "GCC: 16 or more characters go to the heap")
    def big(x, y):
        d.box(x, y, 104, 40, "meta", "capacity", "8 bytes")
        d.box(x + 108, y, 98, 40, "free", "unused")
    gcc(148, big)
    d.arrow([(44, 188), (44, 216), (76, 216)])
    d.row(80, 200, 24, 32, [("data", c) for c in "a longer piece of text"] + [("hot", "0")])

    d.title(0, 274, "Clang: the whole 24-byte object becomes the buffer")
    d.box(0, 288, 56, 40, "meta", "size")
    d.row(60, 288, 24, 40, [("data", "h"), ("data", "i"), ("hot", "0")] + [("free", "")] * 20)
    d.note(0, 352, "1 byte")
    d.note(60, 352, "23 bytes: 22 chars and a zero")
    d.note(0, 392, "Red is the zero byte that ends every string. It is always stored, and is never counted in size().")
    return d


def vector():
    d = Drawing(720, 262, "A full vector allocates a block twice as big, moves its elements over and frees the old block")
    d.title(0, 14, "Room to spare: write into the next slot")
    d.row(0, 28, 60, 34, [("ptr", "begin"), ("ptr", "end"), ("ptr", "limit")])
    d.arrow([(30, 62), (30, 92), (246, 92)])
    d.row(250, 76, 44, 34, [("data", "1"), ("data", "2"), ("data", "3"), ("free", "")])
    d.arrow([(91, 62), (91, 126), (388, 126), (388, 114)])
    d.arrow([(186, 45), (430, 45), (430, 72)])
    d.title(0, 164, "Full: get a block twice the size, move everything, free the old one")
    d.row(0, 180, 44, 34, [("data", "1"), ("data", "2"), ("data", "3"), ("data", "4")])
    d.note(0, 236, "old block, freed")
    d.arrow([(190, 197), (246, 197)], "warn")
    d.row(250, 180, 44, 34, [("data", str(i)) for i in range(1, 6)] + [("free", "")] * 3)
    d.note(250, 236, "new block, with room for the next three")
    return d


def bits():
    d = Drawing(720, 124, "vector of bool packs eight values into a byte, while an ordinary array uses a byte for each")
    vals = "10110010"
    d.text(0, 27, "std::vector<bool>")
    d.row(190, 6, 14, 32, [("data" if v == "1" else "meta", v) for v in vals], 1)
    d.note(326, 27, "8 values in 1 byte")
    d.text(0, 85, "ours (vibes::vector)")
    d.row(190, 64, 44, 32, [("data" if v == "1" else "meta", v) for v in vals])
    d.note(190, 118, "8 values in 8 bytes, each with its own address")
    return d


def deque():
    d = Drawing(720, 232, "A deque keeps a table of pointers to fixed-size blocks, and grows at either end by adding a block")
    d.text(0, 14, "Table of block pointers")
    kinds = ["free", "free", "ptr", "ptr", "ptr", "free", "free", "free"]
    d.row(0, 26, 86, 32, [(k, "block" if k == "ptr" else "") for k in kinds], 4)
    blocks = [(0, ["free", "free", "data", "data"], ["", "", "1", "2"]),
              (250, ["data"] * 4, list("3456")), (500, ["data", "free", "free", "free"], ["7", "", "", ""])]
    for (x, ks, vs), px in zip(blocks, (223, 313, 403)):
        d.row(x, 124, 50, 36, list(zip(ks, vs)))
        d.arrow([(px, 58), (px, 84), (x + 100, 84), (x + 100, 120)])
    d.note(0, 184, "push_front fills leftwards")
    d.note(500, 184, "push_back fills rightwards")
    d.note(0, 220, "When an end block fills up, a new block is added. Elements that are already stored never move.")
    return d


def lists():
    d = Drawing(720, 250, "A list is a ring of separately allocated nodes linked both ways. A forward_list links one way only.")
    d.text(0, 14, "std::list")
    xs = [0, 210, 400, 590]
    d.box(0, 34, 110, 44, "meta", "list object", "and end()")
    for x, v in zip(xs[1:], "123"):
        d.box(x, 34, 34, 44, "ptr", "◂")
        d.box(x + 36, 34, 36, 44, "data", v)
        d.box(x + 74, 34, 34, 44, "ptr", "▸")
    for a, b in ((110, 210), (318, 400), (508, 590)):
        d.arrow([(a + 3, 48), (b - 3, 48)])
        d.arrow([(b - 3, 64), (a + 3, 64)])
    d.arrow([(681, 80), (681, 104), (40, 104), (40, 81)])
    d.arrow([(70, 80), (70, 116), (607, 116), (607, 81)])
    d.note(140, 138, "the last node links back to the list object, which closes the ring")
    d.text(0, 180, "std::forward_list")
    d.box(0, 194, 110, 44, "ptr", "first node")
    for x, v in zip(xs[1:], "123"):
        d.box(x, 194, 36, 44, "data", v)
        d.box(x + 38, 194, 34, 44, "ptr", "▸" if v != "3" else "∅")
    for a, b in ((110, 210), (282, 400), (472, 590)):
        d.arrow([(a + 3, 216), (b - 3, 216)])
    return d


def hive():
    d = Drawing(720, 176, "A hive stores elements in blocks, with a second row that says how many erased slots to jump over")
    d.text(0, 14, "Elements")
    d.text(0, 90, "Jump counts")
    for x, vals, skips in ((110, "AB...FGH", "00300000"), (450, "JK......", "00")):
        n = 8 if x == 110 else 5
        for i in range(n):
            v = vals[i]
            erased = v == "." and x == 110
            d.box(x + i * 40, 0, 38, 36, "data" if v != "." else "free", v if v != "." else ("×" if erased else ""))
            if x == 110:
                d.box(x + i * 40, 68, 38, 32, "hot" if skips[i] == "3" else "meta", skips[i] if i not in (3, 4) else "3" if i == 4 else "–")
            else:
                d.box(x + i * 40, 68, 38, 32, "meta", "0")
    d.arrow([(209, 66), (209, 50), (329, 50), (329, 39)], "warn")
    d.note(110, 126, "block 1: three slots erased")
    d.note(450, 126, "block 2: still filling")
    d.note(0, 166, "Iteration reads the 3 and jumps straight to F. Erased slots are reused by later inserts.")
    return d


def heap():
    d = Drawing(720, 214, "A priority queue is a binary tree stored in an array: the children of slot i are slots 2i+1 and 2i+2")
    pos = {0: (180, 26), 1: (90, 92), 2: (270, 92), 3: (45, 158), 4: (135, 158), 5: (225, 158)}
    vals = [9, 7, 8, 3, 5, 1]
    for c in range(1, 6):
        d.arrow([pos[(c - 1) // 2], pos[c]], "line", head=False)
    for i, (x, y) in pos.items():
        d.circle(x, y, 22, "hot" if i == 0 else "data", str(vals[i]))
    d.text(400, 42, "How you picture it: a tree")
    d.note(400, 62, "Every parent is at least as large")
    d.note(400, 80, "as its children, so 9 is on top.")
    d.text(400, 122, "How it is stored: one vector")
    d.row(400, 134, 46, 36, [("hot" if i == 0 else "data", str(v)) for i, v in enumerate(vals)])
    for i in range(6):
        d.note(400 + i * 48 + 23, 190, str(i), "middle")
    d.note(400, 212, "children of slot 1 are slots 3 and 4")
    return d


def tree():
    d = Drawing(720, 262, "A set is a red-black tree in which every element is its own heap allocation")
    pos = {5: (230, 30), 2: (110, 106), 8: (350, 106), 1: (50, 182), 3: (170, 182), 7: (290, 182), 9: (410, 182)}
    red = {2, 8}
    for a, b in ((5, 2), (5, 8), (2, 1), (2, 3), (8, 7), (8, 9)):
        d.arrow([pos[a], pos[b]], "line", head=False)
    for v, (x, y) in pos.items():
        d.circle(x, y, 24, "hot" if v in red else "ink", str(v))
    d.text(490, 20, "One node, one malloc")
    for i, (k, s) in enumerate([("meta", "red or black"), ("ptr", "parent"), ("ptr", "left"), ("ptr", "right"), ("data", "your value")]):
        d.box(490, 32 + i * 34, 170, 30, k, s)
    d.note(490, 222, "40 bytes for an int with GCC")
    d.note(490, 240, "32 bytes with Clang")
    d.note(0, 246, "Finding 7 goes 5, 8, 7. Each step can be a cache miss.")
    return d


def wide():
    d = Drawing(720, 268, "Finding 11 visits four scattered nodes in a red-black tree and two wide nodes in a B-tree")
    d.title(0, 14, "std::set: one value per node")
    pos = {8: (160, 48), 4: (80, 106), 12: (240, 106), 2: (40, 164), 6: (120, 164), 10: (200, 164), 14: (280, 164),
           9: (180, 222), 11: (220, 222)}
    path = {8, 12, 10, 11}
    for a, b in ((8, 4), (8, 12), (4, 2), (4, 6), (12, 10), (12, 14), (10, 9), (10, 11)):
        d.arrow([pos[a], pos[b]], "line", head=False)
    for v, (x, y) in pos.items():
        d.circle(x, y, 18, "hot" if v in path else "meta", str(v))
    d.note(0, 262, "Finding 11 visits four nodes.")
    d.title(360, 14, "fastset: many values per node")
    d.row(464, 40, 36, 34, [("hot", "6"), ("hot", "10")])
    for (x, vals), px in zip(((360, "2 4"), (472, "8 9"), (584, "11 12 14")), (464, 501, 538)):
        kind = "hot" if vals.startswith("11") else "meta"
        d.row(x, 134, 36, 34, [(kind, v) for v in vals.split()])
        d.arrow([(px, 74), (px, 100), (x + 37, 100), (x + 37, 130)])
    d.note(360, 200, "Finding 11 visits two nodes. Real nodes would")
    d.note(360, 218, "hold far more values, side by side in memory.")
    return d


def bm_nodes():
    d = Drawing(720, 336, "An inner node holds separators and child numbers, and a leaf holds keys")
    d.title(0, 14, "An inner node: up to 30 separators and 31 children")
    d.row(0, 28, 44, 34, [("data", "20"), ("data", "41"), ("data", "77")] + [("free", "max")] * 3 + [("free", "..."), ("meta", "3")])
    d.note(376, 50, "unused cells hold the largest number")
    d.row(0, 70, 44, 34, [("ptr", "#4"), ("ptr", "#9"), ("ptr", "#2"), ("ptr", "#7")] + [("free", "")] * 3 + [("free", "")])
    d.note(376, 92, "children are places in one big array")
    d.arrow([(68, 104), (68, 132), (22, 132), (22, 158)])
    d.note(80, 137, "child #9 holds the keys above 20, up to 41")
    d.title(0, 186, "A leaf: up to 31 keys, two cache lines for 32-bit keys")
    d.row(0, 200, 44, 34, [("data", "23"), ("data", "28"), ("data", "35"), ("data", "41")] + [("free", "max")] * 2 + [("free", "..."), ("meta", "4")])
    d.note(376, 222, "grey is the number of keys")
    d.title(0, 270, "Looking for 30: compare all cells at once, count the ones below it")
    d.row(0, 284, 44, 34, [("hot", "yes"), ("hot", "yes"), ("meta", "no"), ("meta", "no"), ("meta", "no"), ("meta", "no"), ("meta", "..."), ("free", "")])
    d.note(376, 306, "2 are smaller, so go to position 2")
    return d


def bm_pinned():
    d = Drawing(720, 250, "The tree orders pointers to elements, and each element knows its leaf")
    d.title(0, 14, "vibes::set: the leaf moves things around, the elements stay put")
    d.note(0, 52, "leaf")
    d.row(60, 32, 70, 32, [("data", "23"), ("data", "28"), ("data", "35"), ("free", "")])
    d.note(364, 53, "copies of small keys, for searching")
    d.row(60, 68, 70, 32, [("ptr", ""), ("ptr", ""), ("ptr", ""), ("free", "")])
    d.note(364, 89, "pointers to the elements")
    d.note(0, 186, "elements")
    boxes = {"35": 60, "23": 230, "28": 400}
    for i, k in enumerate(["23", "28", "35"]):
        x = boxes[k]
        y = 118 + 12 * i
        d.arrow([(95 + 72 * i, 100), (95 + 72 * i, y), (x + 95, y), (x + 95, 162)])
        d.box(x, 166, 58, 34, "ptr", "leaf")
        d.box(x + 60, 166, 70, 34, "data", k)
    d.note(60, 232, "In the order they were added. Your pointers aim here, and nothing here ever moves.")
    return d


def bm_equal():
    d = Drawing(720, 222, "Five elements with key 41 in three leaves, between separators that are also 41")
    d.title(0, 14, "Separators may be equal, so a run of equal keys can cover many leaves")
    d.row(246, 30, 50, 34, [("data", "20"), ("hot", "41"), ("hot", "41")])
    leaves = [[("data", "12"), ("data", "20")], [("data", "23"), ("hot", "41")], [("hot", "41"), ("hot", "41")], [("hot", "41"), ("data", "50")]]
    for i, cells in enumerate(leaves):
        x = 20 + 180 * i
        d.row(x, 122, 60, 34, cells)
        d.arrow([(246 + 51 * i, 66), (246 + 51 * i, 100 if i in (1, 2) else 82), (x + 61, 100 if i in (1, 2) else 82), (x + 61, 118)])
    d.arrow([(291, 198), (291, 160)], "warn")
    d.arrow([(591, 198), (591, 160)], "warn")
    d.note(291, 216, "first 41: left of every equal separator", "middle")
    d.note(591, 216, "last 41: right of all of them", "middle")
    return d


def flat():
    d = Drawing(720, 218, "A flat map keeps sorted keys in one array and values in another, and an insert shifts everything after it")
    d.text(0, 27, "keys")
    d.text(0, 73, "values")
    ks, vs = ["1", "3", "5", "8", "9"], ["a", "c", "e", "h", "i"]
    d.row(80, 6, 56, 34, [("data", k) for k in ks])
    d.row(80, 52, 56, 34, [("data", v) for v in vs])
    d.note(390, 27, "a search reads only this row")
    d.text(0, 145, "after adding 4")
    d.row(150, 124, 56, 34, [("hot" if k == "4" else "data", k) for k in ["1", "3", "4", "5", "8", "9"]])
    d.row(150, 164, 56, 34, [("hot" if v == "d" else "data", v) for v in ["a", "c", "d", "e", "h", "i"]])
    for i in (2, 3, 4):
        d.arrow([(80 + i * 58 + 28, 90), (150 + (i + 1) * 58 + 28, 120)], "warn")
    d.note(510, 145, "5, 8 and 9 each moved")
    d.note(510, 163, "along by one, twice")
    return d


def hashing():
    d = Drawing(720, 246, "Buckets point into one linked list that runs through every element")
    d.text(0, 14, "Buckets (13 of them after the first insert with GCC)")
    kinds = {1: "", 4: "", 7: ""}
    d.row(0, 26, 50, 34, [("ptr" if i in kinds else "meta", str(i)) for i in range(13)], 3)
    nodes = [(60, "14"), (190, "1"), (380, "30"), (560, "7")]
    for x, v in nodes:
        d.box(x, 140, 40, 40, "data", v)
        d.box(x + 42, 140, 40, 40, "ptr", "▸" if v != "7" else "∅")
    for a, b in zip(nodes, nodes[1:]):
        d.arrow([(a[0] + 85, 160), (b[0] - 3, 160)])
    d.arrow([(78, 60), (78, 136)])
    d.arrow([(237, 60), (237, 96), (400, 96), (400, 136)])
    d.arrow([(396, 60), (396, 80), (580, 80), (580, 136)])
    d.note(60, 204, "14 and 1 both leave remainder 1")
    d.note(380, 204, "30 ÷ 13 leaves 4")
    d.note(560, 204, "7 ÷ 13 leaves 7")
    d.note(0, 238, "Every element is its own heap node. Iterating follows the list and never looks at empty buckets.")
    return d


def hash_layouts():
    d = Drawing(720, 372, "The table of vibes::unordered_map points at elements in an arena. The fast table holds the elements itself.")
    keys = [("data", "14"), ("data", "30"), ("free", ""), ("data", "7"), ("free", ""), ("meta", "marks")]
    d.title(0, 14, "unordered: a table of pointers, and elements that never move")
    d.row(0, 28, 50, 32, keys)
    d.row(0, 62, 50, 32, [("ptr", "•"), ("ptr", "•"), ("free", ""), ("ptr", "•"), ("free", "")])
    d.box(0, 150, 90, 40, "meta", "block", "1 1 1 0")
    d.row(94, 150, 62, 40, [("data", "14"), ("data", "30"), ("data", "7"), ("free", "")])
    d.arrow([(25, 94), (25, 126), (125, 126), (125, 146)])
    d.arrow([(77, 94), (77, 116), (189, 116), (189, 146)])
    d.arrow([(181, 94), (181, 106), (253, 106), (253, 146)])
    d.note(370, 48, "Growing rebuilds only this part.")
    d.note(370, 82, "A search needs just the keys.")
    d.note(370, 166, "Blocks of up to 64 elements, with a bit for")
    d.note(370, 184, "each one. Iterating reads only the blocks.")
    d.title(0, 246, "fast and fastfast: small elements are in the table")
    d.row(0, 260, 50, 32, keys)
    d.row(0, 294, 50, 32, [("data", "a"), ("data", "b"), ("free", ""), ("data", "c"), ("free", "")])
    d.note(370, 280, "One step through memory less.")
    d.note(370, 314, "Growing moves elements.")
    d.note(0, 362, "Both are drawn with integer keys. In the second drawing, the lower row is a map's values.")
    return d


def hash_segments():
    d = Drawing(720, 300, "A directory points to segments. When one segment is full, it splits, and the others stay as they are.")
    d.title(0, 14, "The first bits of the hash pick a segment")
    d.row(0, 28, 60, 32, [("ptr", "00"), ("ptr", "01"), ("ptr", "10"), ("ptr", "11")])
    d.note(270, 48, "the directory")
    d.box(0, 100, 110, 40, "data", "segment A", "half full")
    d.box(130, 100, 110, 40, "hot", "segment B", "full")
    d.arrow([(30, 60), (30, 96)])
    d.arrow([(90, 60), (90, 80), (50, 80), (50, 96)])
    d.arrow([(150, 60), (150, 96)])
    d.arrow([(210, 60), (210, 96)])
    d.note(270, 124, "Two entries may share a segment.")
    d.title(0, 180, "B is full, so half of its elements move to a new segment")
    d.row(0, 194, 60, 32, [("ptr", "00"), ("ptr", "01"), ("ptr", "10"), ("ptr", "11")])
    d.box(0, 254, 110, 40, "data", "segment A", "not touched")
    d.box(130, 254, 110, 40, "data", "segment B", "half full")
    d.box(260, 254, 110, 40, "data", "segment C", "new")
    d.arrow([(30, 226), (30, 250)])
    d.arrow([(90, 226), (90, 238), (50, 238), (50, 250)])
    d.arrow([(150, 226), (150, 250)])
    d.arrow([(210, 226), (210, 238), (315, 238), (315, 250)])
    d.note(400, 270, "A segment is at most 1 MB, so one")
    d.note(400, 288, "insertion never waits for more.")
    return d


def hash_probe():
    d = Drawing(720, 330, "All keys of a group are compared at once. Keys that don't fit go to the next group, and the full group remembers that.")
    d.title(0, 14, "Is 30 in this group? One cache line, one comparison")
    d.row(0, 28, 84, 34, [("hot" if k == "30" else "data", k) for k in ("14", "93", "30", "8", "51", "77")] + [("free", ""), ("meta", "marks")])
    d.row(0, 66, 84, 28, [("hot" if i == 2 else "meta", str(int(i == 2))) for i in range(7)])
    d.note(0, 116, "Seven 64-bit keys or fifteen 32-bit keys. The marks say which cells are in use.")
    d.title(0, 170, "Where does 44 go if its group is full?")
    d.row(0, 186, 38, 34, [("data", k) for k in ("5", "19", "2", "61", "88", "70", "3")])
    d.box(280, 186, 60, 34, "hot", "filter")
    d.row(400, 186, 38, 34, [("data", "9"), ("data", "44")] + [("free", "")] * 5)
    d.box(680, 186, 40, 34, "meta", "")
    d.arrow([(342, 203), (396, 203)])
    d.note(0, 246, "44's own group")
    d.note(400, 246, "the next group to try")
    d.note(0, 284, "The full group notes in its filter that a key like 44 went past it. A search for some")
    d.note(0, 302, "other key finds no such note and stops there, although the group is full.")
    return d


def sorting():
    d = Drawing(720, 246, "Sort partitions like quicksort, finishes small pieces with insertion sort and falls back to heap sort")
    d.box(0, 86, 130, 56, "data", "your range")
    d.arrow([(132, 114), (196, 114)], "line")
    d.box(200, 74, 210, 80, "ptr", "split around a pivot", "small left, large right")
    d.arrow([(270, 72), (270, 40), (340, 40), (340, 70)], "line")
    d.note(305, 28, "repeat on each side", "middle")
    d.arrow([(412, 96), (496, 48)], "line")
    d.arrow([(412, 132), (496, 184)], "warn")
    d.box(500, 14, 220, 56, "data", "insertion sort", "once a piece is small")
    d.box(500, 160, 220, 56, "hot", "heap sort", "if splits keep going badly")
    d.note(0, 240, "The heap sort exit is what keeps the worst case at n log n.")
    return d


def simd():
    d = Drawing(720, 316, "Ours compares sixteen ints at once and turns the answers into bits. Filtering packs the kept values together.")
    vals = [4, 1, 9, 7, 2, 8, 7, 3, 5, 6, 0, 2, 9, 1, 7, 4]
    d.text(0, 14, "find(7): compare 16 ints with one instruction")
    d.row(0, 26, 43, 32, [("hot" if v == 7 else "data", str(v)) for v in vals])
    d.row(0, 74, 43, 28, [("hot" if v == 7 else "meta", str(int(v == 7))) for v in vals])
    d.note(0, 122, "16 answers as 16 bits. The first 1 is at position 3, so that is the result.")
    d.text(0, 174, "copy_if(x < 5): keep 8 of 16 without a branch for each value")
    keep = [v for v in vals if v < 5]
    d.row(0, 186, 43, 32, [("data" if v < 5 else "free", str(v)) for v in vals])
    d.arrow([(200, 224), (200, 254)], "line")
    d.note(214, 244, "compress: one instruction packs the kept values and writes them")
    d.row(0, 260, 43, 32, [("data", str(v)) for v in keep])
    return d


def vq_split():
    d = Drawing(720, 250, "One vector of eight keys is compared with the pivot, then packed into a small group and a large group")
    keys, pivot = [7, 2, 9, 4, 1, 8, 3, 6], 4
    d.text(0, 14, "Load 8 keys and compare them all with the pivot, 4")
    d.row(0, 26, 60, 34, [("data" if k <= pivot else "ink", str(k)) for k in keys])
    d.row(0, 66, 60, 28, [("meta", str(int(k <= pivot))) for k in keys])
    d.note(506, 48, "one vector register")
    d.note(506, 85, "1 means 4 or less")
    d.arrow([(118, 102), (118, 148)], "line")
    d.arrow([(368, 102), (368, 148)], "line")
    d.note(132, 130, "pack the 1s")
    d.note(382, 130, "pack the 0s")
    d.row(0, 154, 56, 34, [("data", str(k)) for k in keys if k <= pivot])
    d.row(250, 154, 56, 34, [("ink", str(k)) for k in keys if k > pivot])
    d.note(0, 210, "goes to the left end")
    d.note(250, 210, "goes to the right end")
    d.note(0, 244, "No branch for each key, so there is nothing for the CPU to guess wrong.")
    return d


def vq_partition():
    d = Drawing(720, 372, "Partitioning in place: lifting one vector from each end leaves gaps that the sorted-out keys are written into")
    unit = 90
    def strip(y, parts):
        x = 0
        for kind, size, s in parts:
            d.box(x + 1, y, size * unit - 2, 36, kind, s)
            x += size * unit
    d.title(0, 14, "1. Lift the first and last vector out, to make two gaps")
    strip(26, [("free", 1, "gap"), ("meta", 6, "not looked at yet"), ("free", 1, "gap")])
    d.note(0, 82, "The two lifted vectors wait in registers.")
    d.title(0, 124, "2. Read a vector, split it, write each part into its gap")
    strip(136, [("data", 1.75, "small"), ("free", 1.25, "gap"), ("meta", 3, "not looked at yet"),
                ("free", 0.75, "gap"), ("ink", 1.25, "large")])
    d.arrow([(496, 204), (496, 178)], "warn")
    d.text(0, 222, "The next read comes from here, the side with the smaller gap.")
    d.note(0, 242, "That keeps both gaps big enough for a whole vector, so no unread key is overwritten.")
    d.title(0, 288, "3. Split the two lifted vectors last, which fills the gaps")
    strip(300, [("data", 4.75, "small, or equal to the pivot"), ("ink", 3.25, "large")])
    d.note(0, 360, "No second array was needed.")
    return d


def vq_small():
    d = Drawing(720, 424, "Sorting sixteen keys as a grid: every column is sorted at once, then the columns are merged")
    grid = [[9, 3, 14, 6], [1, 12, 7, 10], [15, 5, 2, 8], [4, 11, 16, 13]]
    columns = [sorted(c) for c in zip(*grid)]
    kinds = ["data", "ink"] * 2
    d.title(0, 14, "Four vectors, seen as a grid")
    d.title(400, 14, "Every column sorted")
    for y, row in enumerate(grid):
        d.row(0, 28 + y * 38, 56, 34, [(kinds[x], str(v)) for x, v in enumerate(row)])
        d.row(400, 28 + y * 38, 56, 34, [(kinds[x], str(c[y])) for x, c in enumerate(columns)])
    d.arrow([(244, 102), (386, 102)], "line")
    d.note(315, 70, "compare and swap", "middle")
    d.note(315, 88, "whole rows", "middle")
    d.title(0, 222, "Merge neighbouring columns")
    pairs = [sorted((v, kinds[x + i]) for i in (0, 1) for v in columns[x + i]) for x in (0, 2)]
    for i, pair in enumerate(pairs):
        d.row(i * 364, 236, 42, 34, [(kind, str(v)) for v, kind in pair])
    d.title(0, 312, "Merge again")
    d.row(0, 326, 43, 34, [("data", str(v)) for v, _ in sorted(pairs[0] + pairs[1])])
    d.note(0, 388, "Shown with 4 rows of 4. The real one uses up to 16 rows of 16 ints, 256 in one go.")
    d.note(0, 410, "Amber and black show which column a key came from.")
    return d


def vq_pivot():
    d = Drawing(720, 220, "The pivot is a median of medians taken from nine random cache lines")
    d.text(0, 14, "Your range, with nine random cache lines picked out")
    d.box(0, 26, 720, 36, "meta")
    for x in (34, 118, 171, 262, 340, 402, 489, 590, 668):
        d.box(x, 26, 20, 36, "data")
    steps = [("data", 0, "9 cache lines", "144 ints"), ("data", 202, "3 cache lines", "48 ints"),
             ("data", 404, "1 cache line", "16 ints"), ("hot", 606, "pivot", "1 int")]
    d.arrow([(57, 68), (57, 106)], "line")
    for i, (kind, x, name, sub) in enumerate(steps):
        d.box(x, 112, 114, 56, kind, name, sub)
        if i:
            d.arrow([(x - 84, 140), (x - 4, 140)], "line")
            d.note(x - 44, 130, "median", "middle")
    d.note(0, 206, "Each arrow keeps the middle one of every three keys, many at a time. The last repeats until one is left.")
    return d


def shared():
    d = Drawing(720, 184, "make_shared puts the counts and the object in one allocation. Passing a new pointer makes two.")
    d.text(0, 14, "make_shared<T>(): one allocation")
    d.row(0, 34, 70, 36, [("ptr", "object"), ("ptr", "counts")])
    d.box(250, 34, 120, 36, "meta", "use, weak counts")
    d.box(372, 34, 120, 36, "data", "your object")
    d.arrow([(107, 72), (107, 88), (310, 88), (310, 74)])
    d.arrow([(35, 32), (35, 22), (432, 22), (432, 31)])
    d.text(0, 126, "shared_ptr<T>(new T): two allocations")
    d.row(0, 146, 70, 36, [("ptr", "object"), ("ptr", "counts")])
    d.box(250, 146, 120, 36, "meta", "use, weak counts")
    d.box(480, 146, 120, 36, "data", "your object")
    d.arrow([(144, 164), (246, 164)])
    d.arrow([(35, 144), (35, 134), (540, 134), (540, 143)])
    d.arrow([(372, 164), (476, 164)])
    return d


def dist_buckets():
    d = Drawing(720, 330, "Finding 71 in a tree reads a node per level. With uniform keys one multiplication gives the bucket.")
    d.title(0, 14, "A tree searches at every level")
    d.row(110, 28, 44, 32, [("ptr", s) for s in ("20", "45", "68")])
    d.row(0, 92, 34, 32, [("data", s) for s in ("3", "9", "14")])
    d.row(112, 92, 34, 32, [("data", s) for s in ("22", "31", "40")])
    d.row(224, 92, 34, 32, [("data", s) for s in ("71", "80", "96")])
    d.arrow([(178, 62), (54, 88)])
    d.arrow([(178, 62), (164, 88)])
    d.arrow([(178, 62), (276, 88)], "warn")
    d.title(400, 14, "Uniform keys from 0 to 99, in 5 buckets")
    d.text(400, 50, "71 × 5 / 100 = 3.55, so bucket 3")
    buckets = [("0 to 19", "3 9 14"), ("20 to 39", "22 31"), ("40 to 59", "40"), ("60 to 79", "71"), ("80 to 99", "80 96")]
    for i, (span, keys) in enumerate(buckets):
        d.box(400 + i * 64, 92, 60, 32, "hot" if i == 3 else "data", keys)
        d.note(430 + i * 64, 142, span, "middle")
    d.arrow([(622, 58), (622, 88)], "warn")
    d.title(0, 192, "Any other shape: 32 straight lines instead of one")
    counts = [1, 1, 2, 4, 9, 14, 9, 4, 2, 1, 1]
    for i, c in enumerate(counts):
        d.box(i * 26, 300 - c * 7, 23, c * 7, "meta")
    d.note(0, 322, "Many keys in the middle, few at the ends")
    widths = [92, 34, 17, 17, 34, 92]
    x = 400
    for w in widths:
        d.box(x, 236, w - 2, 32, "data")
        x += w
    d.arrow([(300, 252), (392, 252)], "line")
    d.note(400, 226, "Each part holds as many keys as the next one,")
    d.note(400, 290, "so narrow parts sit where keys are close together.")
    d.note(400, 310, "Find the part first, then multiply inside it.")
    return d


def dist_loop():
    d = Drawing(720, 150, "Build with a recorder, run, let the tool read the trace, and build again with the header it writes")
    steps = [("data", "Your program", "with a flag"), ("meta", "app.trace", "calls and keys"),
             ("ptr", "profile", "tries every type"), ("meta", "choices.hpp", "one line per set"), ("data", "Your program", "with the header")]
    for i, (kind, name, sub) in enumerate(steps):
        d.box(i * 148, 30, 128, 60, kind, name, sub)
        if i:
            d.arrow([(i * 148 - 18, 60), (i * 148 - 3, 60)], "line")
    d.note(64, 116, "Slower, for one run", "middle")
    d.note(360, 116, "No guessing: it replays and times them", "middle")
    d.note(656, 116, "Same source", "middle")
    return d


ALL = {
    "dist-buckets": dist_buckets, "dist-loop": dist_loop,
    "bm-nodes": bm_nodes,
    "bm-pinned": bm_pinned,
    "bm-equal": bm_equal,
    "one-int": one_int, "string": string, "vector": vector, "bits": bits, "deque": deque, "lists": lists,
    "hive": hive, "heap": heap, "tree": tree, "wide": wide, "flat": flat, "hashing": hashing,
    "hash-layouts": hash_layouts, "hash-segments": hash_segments, "hash-probe": hash_probe, "sorting": sorting,
    "simd": simd, "vq-split": vq_split, "vq-partition": vq_partition, "vq-small": vq_small, "vq-pivot": vq_pivot,
    "shared": shared,
}
