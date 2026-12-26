#!/usr/bin/env python3
"""Rebuild api.csv from the LaTeX sources of the C++ standard.

    git clone --filter=blob:none https://github.com/cplusplus/draft /tmp/draft
    python conformance/extract.py /tmp/draft

Reads the header synopses and class definitions at one pinned tag per standard
and records when each public name appears, gains constexpr, gains an
ExecutionPolicy overload, or disappears. The drafts start at C++11, so the
C++98 baseline comes from cpp98.txt.
"""
import csv
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

HERE = Path(__file__).parent

# Last public draft of each standard. N5050 is the final C++26 draft and the
# first C++29 one; N5070 is a C++29 work in progress.
DRAFTS = {"11": "n3337", "14": "n4140", "17": "n4659", "20": "n4861",
          "23": "n4950", "26": "n5050", "29": "n5070"}
ORDER = ["98", *DRAFTS]

# Headers tracked name by name. headers.csv lists every header.
HEADERS = """algorithm numeric vector inplace_vector array deque list forward_list hive
map set unordered_map unordered_set flat_map flat_set queue stack span mdspan string
string_view bitset bit charconv simd iterator ranges memory memory_resource functional
utility execution""".split()

TOKEN = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])+'|
                       \#[^\n]*|[A-Za-z_]\w*|\d[\w.]*|<=>|::|->|\.\.\.|&&|\|\||[<>=!+\-*/%&|^]=|
                       \+\+|--|<<|\S""", re.X | re.S)
KEYWORDS = set("""alignas auto bool char class concept const consteval constexpr
constinit decltype default delete double enum explicit export extern false final float
friend if inline int long mutable namespace new noexcept nullptr operator private
protected public requires return short signed sizeof static static_assert struct
template this true typedef typename union unsigned using virtual void volatile
wchar_t char8_t char16_t char32_t""".split())


def untex(code):
    """Turn a codeblock body into plain C++; exposition-only names get an EXPOS_ prefix."""
    code = re.sub(r"(?<!\\)%\n", "\n", code)
    code = re.sub(r"\\(?:exposid|exposidnc|exposconcept|exposconceptnc|defexposconcept|defexposconceptnc|placeholder|placeholdernc)\{([^{}]*)\}",
                  lambda m: "EXPOS_" + re.sub(r"\W", "_", m[1]), code)
    code = re.sub(r"\\(?:seebelow\w*|unspec\w*|impdef\w*|UNSP|UNSPnc)(?:\{(?:[^{}]|\{[^{}]*\})*\})?",
                  "UNSPEC", code)
    code = re.sub(r"\\expos(?:nc)?\b", " exposition only", code)
    for _ in range(4):
        code = re.sub(r"\\(?:libconcept|deflibconcept|libglobal|libmember|tcode|commentellip|"
                      r"libspec|mbox|textit|textrm|term|placeholder|brk)\{([^{}]*)\}(?:\{[^{}]*\})?",
                      r"\1", code)
    code = re.sub(r"\\[A-Za-z]+\*?(?:\{[^{}]*\})*", " ", code)
    return code.replace("@", "").replace("\\", "")


def tokens(code):
    out = []
    for m in TOKEN.finditer(untex(code)):
        t = m[0]
        if t.startswith("/*") or t.startswith("#"):
            continue
        if t.startswith("//"):
            if "exposition only" in t or "expos" in t.lower().split():
                out.append("//expos")
            continue
        out.append(t)
    return out


def match(toks, i, opening, closing):
    """Index just past the bracket that closes toks[i]."""
    depth = 0
    while i < len(toks):
        depth += (toks[i] == opening) - (toks[i] == closing)
        i += 1
        if depth == 0:
            return i
    return i


def skip_angles(toks, i):
    """Index just past the template argument list opening at toks[i]."""
    depth = 0
    while i < len(toks):
        t = toks[i]
        if t == "(":
            i = match(toks, i, "(", ")")
            continue
        if t == "{":
            i = match(toks, i, "{", "}")
            continue
        depth += (t == "<") - (t == ">")
        i += 1
        if depth <= 0:
            return i
    return i


def has_initialiser(head):
    """True for `T x = {...}`, whose braces are not a body."""
    h = strip_template(head)
    if "operator" in h or h[:1] == ["namespace"]:
        return False
    i = 0
    while i < len(h):
        if h[i] == "(":
            i = match(h, i, "(", ")")
        elif h[i] == "=":
            return True
        else:
            i += 1
    return False


def statements(toks):
    """Split a scope into (head tokens, body tokens or None)."""
    i, head = 0, []
    while i < len(toks):
        t = toks[i]
        if t in "([" and len(t) == 1:
            j = match(toks, i, t, ")" if t == "(" else "]")
            head += toks[i:j]
            i = j
        elif t == "{":
            j = match(toks, i, "{", "}")
            body = toks[i + 1:j - 1]
            if has_initialiser(head):
                head += toks[i:j]          # braced initialiser
                i = j
                continue
            i = j
            if i < len(toks) and toks[i] == ";":
                i += 1
            if i < len(toks) and toks[i] == "//expos":
                head.append("//expos")
                i += 1
            yield head, body
            head = []
        elif t == ";":
            i += 1
            if i < len(toks) and toks[i] == "//expos":
                head.append("//expos")
                i += 1
            yield head, None
            head = []
        elif t == "}":
            i += 1
        elif t in ("public", "private", "protected") and i + 1 < len(toks) and toks[i + 1] == ":":
            yield [t, ":"], None
            i += 2
        else:
            head.append(t)
            i += 1


def strip_template(head):
    """Drop leading template<...> and requires clauses."""
    i = 0
    while i < len(head) and head[i] == "template":
        if i + 1 < len(head) and head[i + 1] == "<":
            i = skip_angles(head, i + 1)
        else:
            i += 1
        if i < len(head) and head[i] == "requires":
            i = requires_end(head, i + 1)
    return head[i:]


def requires_end(head, i):
    """Skip a constraint-expression: primaries joined by && or ||."""
    while i < len(head):
        while i < len(head) and head[i] == "!":
            i += 1
        if head[i] == "(":
            i = match(head, i, "(", ")")
        elif head[i] == "requires":
            i += 1
            if i < len(head) and head[i] == "(":
                i = match(head, i, "(", ")")
        else:
            i += 1
            while i < len(head) and head[i] in ("::", "<"):
                i = skip_angles(head, i) if head[i] == "<" else i + 2
        if i < len(head) and head[i] in ("&&", "||"):
            i += 1
            continue
        return i
    return i


def declared(head):
    """(kind, name, specialization?) declared by a statement, or None."""
    h = [t for t in strip_template(head) if t != "//expos"]
    while h and h[0] in ("inline", "constexpr", "explicit", "friend", "extern", "export", "static", "virtual"):
        if h[0] == "friend":
            return None
        h = h[1:]
        if h and h[0] == "(":
            h = h[match(h, 0, "(", ")"):]
    if not h:
        return None
    if h[0] == "concept":
        return "concept", h[1], False
    if h[0] == "using" and "=" in h:
        return "type", h[1], False
    if h[0] == "using":
        names = [t for t in h if re.match(r"[A-Za-z_]", t)]
        return ("using", names[-1], False) if names[1:2] != ["namespace"] and "::" in h else None
    if h[0] == "typedef":
        flat = h[:]
        while flat and flat[-1] == "]":
            flat = flat[:-3]
        return ("type", flat[-1], False) if flat and re.match(r"[A-Za-z_]", flat[-1]) else None
    if h[0] in ("class", "struct", "union", "enum"):
        i = 1
        while i < len(h) and (h[i] in ("class", "struct") or h[i] == "["):
            i = match(h, i, "[", "]") if h[i] == "[" else i + 1
        if i < len(h) and re.match(r"[A-Za-z_]", h[i]):
            j = skip_angles(h, i + 1) if h[i + 1:i + 2] == ["<"] else i + 1
            if h[j:j + 1] == ["::"]:
                return None                # out-of-class definition of a nested class
            if "(" not in h[j:] or ":" in h[j:]:
                return "class", h[i], h[i + 1:i + 2] == ["<"]
    # A function: the identifier or operator before the first parameter list.
    i = 0
    while i < len(h):
        t = h[i]
        if t == "operator":
            j = i + 1
            if h[j:j + 2] == ["(", ")"]:
                return "function", "operator()", False
            name = ""
            while j < len(h) and h[j] != "(":
                name += h[j] if not (name[-1:].isalnum() and h[j][0].isalnum()) else " " + h[j]
                j += 1
            if re.match(r"[A-Za-z_]", name) and not name.startswith(("new", "delete", "co_await")):
                return "function", "(conversion)", False
            return "function", "operator" + (" " if name[0].isalpha() else "") + name, False
        if t == "(" and i and re.match(r"[A-Za-z_]", h[i - 1]) and h[i - 1] not in KEYWORDS:
            if "->" in h and "auto" not in h[:i]:
                return None                # deduction guide
            return "function", h[i - 1], False
        if t == "(" and i and h[i - 1] in ("decltype", "noexcept", "alignas", "explicit"):
            i = match(h, i, "(", ")")
            continue
        if t == "<" and i and re.match(r"[A-Za-z_]", h[i - 1]):
            i = skip_angles(h, i)
            continue
        if t == "=":
            break
        i += 1
    end = h.index("=") if "=" in h else len(h)
    names = [t for t in h[:end] if re.match(r"[A-Za-z_]", t) and t not in KEYWORDS]
    if names and end >= 2 and h[end - 1] != ">":      # not a partial specialisation
        return "object", names[-1], False
    return None


class Entity:
    def __init__(self, kind):
        self.kind, self.constexpr, self.parallel, self.sigs = kind, False, False, set()


def scan(toks, scope, table, bodies, in_class=None):
    """Walk one scope, adding public names to table and class bodies to bodies."""
    public = True
    for head, body in statements(toks):
        if len(head) == 2 and head[1] == ":":
            public = head[0] == "public"
            continue
        if head[:1] == ["//expos"]:
            head = head[1:]
        h = [t for t in head if t != "inline"]
        if h[:1] == ["namespace"] and body is not None:
            parts = [t for t in h[1:] if t != "::" and t != "UNSPEC"]
            scan(body, scope + parts, table, bodies)
            continue
        if not public or "//expos" in head:
            continue
        info = declared(head)
        if not info:
            continue
        kind, name, special = info
        if name.startswith(("EXPOS_", "UNSPEC")) or name in KEYWORDS or name in ("N", "_M") or "EXPOS" in name:
            continue
        if in_class and kind == "function" and name == in_class:
            name = "(destructor)" if "~" in head else "(constructor)"
        if in_class and name == "operator" + "=" and "delete" in head:
            continue
        # Out-of-scope qualified names and operators on other headers' types.
        full = "::".join([*scope, name])
        if not special:
            e = table.setdefault(full, Entity(kind))
            if e.kind == "using":
                e.kind = kind
            text = " ".join(head)
            e.constexpr |= "constexpr" in head or "consteval" in head
            e.parallel |= "ExecutionPolicy" in head or "EXPOS_execution_policy" in head
            e.sigs.add(text)
        if special and full.endswith("::vector") and "bool" in head and "hash" not in head:
            full, special = full + "<bool>", False
            table.setdefault(full, Entity(kind)).sigs.add("")
        if kind == "class" and body is not None:
            strip = strip_template(head)
            if strip and strip[0] == "enum":
                continue
            members = {}
            if ":" in head and "iterator" in head[head.index(":"):]:    # typedefs inherited before C++17
                for t in ("iterator_category", "value_type", "difference_type", "pointer", "reference"):
                    members[t] = Entity("type")
            scan(body, [], members, {}, in_class=name)
            key = full + "<>" if special else full
            if len(members) > len(bodies.get(key, ())):
                bodies[key] = members


def codeblocks(text):
    text = text.replace("assign(initializer_list<bool>;", "assign(initializer_list<bool>);")   # N3337 typo
    return [m[2] for m in re.finditer(r"\\begin\{(codeblock|itemdecl)\}(.*?)\\end\{\1\}", text, re.S)]


CLASS_BLOCK = re.compile(r"\s*(?:template\s*<[^{;]*>\s*)?(?:class|struct) \w+[^;(]*\{")


def read_draft(repo, tag):
    """(header -> names, class -> members, names kept only in Annex D) for one draft."""
    files = subprocess.run(["git", "-C", repo, "ls-tree", "--name-only", tag, "source/"],
                           capture_output=True, text=True, check=True).stdout.split()
    synopses, bodies, annex = {}, {}, {}
    for path in files:
        if not path.endswith(".tex"):
            continue
        text = subprocess.run(["git", "-C", repo, "show", f"{tag}:{path}"],
                              capture_output=True, text=True, check=True).stdout
        if path.endswith("future.tex"):
            members = {}
            for block in codeblocks(text):
                named = re.search(r"\bnamespace std", block)
                scan(tokens(block), [] if named else ["std"], annex, members)
            for cls, found in members.items():
                annex.update({f"{cls}::{m}": e for m, e in found.items()})
            continue
        for m in re.finditer(r"^[^%\n]*Header \\tcode\{<([\w.]+)>\}[^\n]*synopsis[^\n]*$", text, re.M):
            end = re.search(r"^\\(?:rSec|synopsis)", text[m.end():], re.M)
            stop = m.end() + (end.start() if end else len(text))
            table = synopses.setdefault(m[1], {})
            for block in codeblocks(text[m.end():stop]):
                scan(tokens(block), [], table, bodies)
        for block in codeblocks(text):
            if re.match(r"\s*(?://[^\n]*\n\s*)*(?:#include[^\n]*\n\s*)*namespace std", block):
                scan(tokens(block), [], {}, bodies)
            elif CLASS_BLOCK.match(block):
                scan(tokens(block), ["?"], {}, bodies)      # the enclosing namespace is not shown
    return synopses, bodies, annex


def members_of(full, bodies):
    """Members of a class, or None when this draft shows no class body."""
    bare = "?::" + full.rsplit("::", 1)[-1]
    nested = full.count("::") > 1 and not full.startswith("std::pmr::")
    keys = [full, full + "<>"] if nested else [full, bare, full + "<>", bare + "<>"]
    return next((bodies[k] for k in keys if k in bodies), None)


def macros(repo):
    """Feature-test macros of the tracked headers with their value in each standard since C++20."""
    values, where = defaultdict(dict), {}
    for std in ("20", "23", "26", "29"):
        text = subprocess.run(["git", "-C", repo, "show", f"{DRAFTS[std]}:source/support.tex"],
                              capture_output=True, text=True, check=True).stdout
        for m in re.finditer(r"#define @\\defnlibxname\{(\w+)\}@\s+(\d+L)((?:[^\n]*\n(?=\s*//))*[^\n]*)", text):
            values[m[1]][std] = m[2]
            where[m[1]] = [h for h in re.findall(r"\\libheader\w*\{(\w+)\}", m[3]) if h in HEADERS]
    with open(HERE / "macros.csv", "w", newline="") as f:
        out = csv.writer(f, lineterminator="\n")
        out.writerow(["macro", "headers", "cpp20", "cpp23", "cpp26", "cpp29"])
        for name in sorted(values):
            if where[name]:
                out.writerow(["__" + name, " ".join(where[name]), *(values[name].get(s, "") for s in ("20", "23", "26", "29"))])


def overrides():
    """Corrections for what the drafts do not show; see corrections.csv."""
    with open(HERE / "corrections.csv", newline="") as f:
        return {(r["header"], r["name"]): r for r in csv.DictReader(f)}


def main(repo):
    since, seen, annexed = {}, defaultdict(set), {}
    main_seen = defaultdict(set)
    flags, kinds, known = defaultdict(dict), {}, {}
    for std, tag in DRAFTS.items():
        synopses, bodies, annex = read_draft(repo, tag)
        if std == "17":                             # P0682R1 split <charconv> off after N4659
            chars = {n: e for n, e in synopses["utility"].items() if "chars" in n}
            synopses["charconv"] = chars
            for n in chars:
                del synopses["utility"][n]
        for header in HEADERS:
            names = {}
            for full, e in synopses.get(header, {}).items():
                if not full.startswith("std::") or (e.kind == "using" and header == "simd"):
                    continue
                if full == "std::views" or (full == "std::hash" and header != "functional"):
                    continue                        # redeclared for its specialisations
                if header == "execution" and "policy" not in full and \
                        full.rsplit("::", 1)[-1] not in ("seq", "par", "par_unseq", "unseq"):
                    continue                        # senders and receivers: header level only
                names[full[5:]] = e
                if e.kind == "class":
                    members = members_of(full, bodies)
                    if members is None:
                        members = known.get((header, full), {})
                    known[header, full] = members
                    names.update({f"{full[5:]}::{m}": me for m, me in members.items()})
            for key in {*since, *((header, n) for n in names)}:
                if key[0] == header and "std::" + key[1] in annex and not key[1].startswith("operator"):
                    annexed.setdefault(key, std)
                    if key[1] not in names:         # moved to Annex D: deprecated, still there
                        seen[key].add(std)
            for name, e in names.items():
                key = header, name
                since.setdefault(key, std)
                seen[key].add(std)
                main_seen[key].add(std)
                kinds[key] = e.kind if e.kind != "using" else kinds.get(key, "type")
                for flag in ("constexpr", "parallel"):
                    if getattr(e, flag) and e.kind == "function":
                        flags[key].setdefault(flag, std)
    rows = {}
    base = set((HERE / "cpp98.txt").read_text().splitlines())
    for key in since:
        gone = max(map(ORDER.index, seen[key])) + 1
        leaves_main = gone < len(ORDER) or max(map(ORDER.index, main_seen[key])) + 1 < len(ORDER)
        rows[key] = {"header": key[0], "name": key[1], "kind": kinds[key],
                     "since": "98" if " ".join(key) in base else since[key],
                     "constexpr_since": flags[key].get("constexpr", ""),
                     "parallel_since": flags[key].get("parallel", ""),
                     "deprecated_in": annexed.get(key, "") if leaves_main else "",
                     "removed_in": ORDER[gone] if gone < len(ORDER) else ""}
    for key, fix in overrides().items():
        if key not in rows:
            sys.exit(f"corrections.csv names an unknown entry: {key}")
        rows[key].update({k: v.strip("-") for k, v in fix.items() if v and k in rows[key]})
    with open(HERE / "api.csv", "w", newline="") as f:
        out = csv.DictWriter(f, list(next(iter(rows.values()))), lineterminator="\n")
        out.writeheader()
        for key in sorted(rows, key=lambda k: (HEADERS.index(k[0]), k[1])):
            out.writerow(rows[key])


if __name__ == "__main__":
    main(sys.argv[1])
    macros(sys.argv[1])
