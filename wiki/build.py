"""Redraws the diagrams and builds index.html from the Markdown pages.

    pip install markdown-it-py
    python wiki/build.py
"""

import re
import sys
from html import escape
from pathlib import Path

from markdown_it import MarkdownIt

import diagrams

HERE = Path(__file__).parent
PAGES = ["README", "string", "vector", "sequences", "ordered", "bminus", "profiled-sets", "unordered", "our-hash-tables", "algorithms", "vqsort", "text-and-bits", "vocabulary"]
MD = MarkdownIt("commonmark", {"html": True}).enable("table")


def page_id(name):
    return "home" if name == "README" else name


def slug(heading):
    """The anchor GitHub gives a heading."""
    return re.sub(r"[^\w\- ]", "", heading.lower()).replace(" ", "-")


def label_cells(table):
    """Name each cell after its column, for the stacked layout on phones."""
    heads = [escape(re.sub(r"<[^>]+>", "", h)) for h in re.findall(r"<th[^>]*>(.*?)</th>", table, re.S)]

    def row(match):
        cells = iter(heads)
        return re.sub(r"<td", lambda _: f'<td data-l="{next(cells)}"', match.group())

    return f'<div class="scroll">{re.sub(r"<tr>.*?</tr>", row, table, flags=re.S)}</div>'


def render(name, figures):
    """One Markdown page as HTML, plus its (anchor, title) sections."""
    html = MD.render((HERE / f"{name}.md").read_text(encoding="utf-8"))
    sections = []

    def heading(match):
        inner = match.group(1)
        text = re.sub(r"<[^>]+>", "", inner)
        anchor = slug(text.replace("&lt;", "<").replace("&gt;", ">"))
        sections.append((anchor, text))
        return f'<h2 id="{anchor}">{inner}</h2>'

    def image(match):
        return f"<figure>{figures[match.group(1)]}</figure>"

    def link(match):
        target, _, anchor = match.group(1).partition("#")
        return f'href="#{anchor or page_id(target.removesuffix(".md"))}"'

    html = re.sub(r"<h2>(.*?)</h2>", heading, html)
    html = re.sub(r'<p><img src="diagrams/([\w-]+)\.svg"[^>]*></p>', image, html)
    html = re.sub(r'href="([\w-]+\.md(?:#[\w-]+)?)"', link, html)
    html = re.sub(r"<table>.*?</table>", lambda m: label_cells(m.group()), html, flags=re.S)
    html = html.replace("<p><strong>In short:</strong>", '<p class="short">')
    html = html.replace("<p><strong>Ours:</strong>", '<p class="ours"><strong>Ours</strong>')
    return html, sections


def main():
    drawings = {name: draw() for name, draw in diagrams.ALL.items()}
    for name, drawing in drawings.items():
        (HERE / "diagrams" / f"{name}.svg").write_text(drawing.svg(standalone=True), encoding="utf-8", newline="\n")
    figures = {name: drawing.svg(standalone=False) for name, drawing in drawings.items()}

    nav, body = [], []
    for name in PAGES:
        html, sections = render(name, figures)
        title = re.search(r"<h1>(.*?)</h1>", html).group(1)
        items = "".join(f'<li><a href="#{a}">{t.replace("std::", "")}</a></li>' for a, t in sections)
        if name == "README":
            nav.append('<a class="top" href="#home">Overview</a>')
        else:
            nav.append(f'<a class="top" href="#{page_id(name)}">{title}</a><ul>{items}</ul>')
        body.append(f'<article id="{page_id(name)}">\n{html}</article>')

    page = (HERE / "page.html").read_text(encoding="utf-8")
    page = page.replace("<!-- nav -->", "\n".join(nav)).replace("<!-- pages -->", "\n".join(body))
    ids = re.findall(r'\bid="([^"]+)"', page)
    broken = {h for h in re.findall(r'href="#([^"]+)"', page) if h not in ids}
    repeated = {i for i in ids if ids.count(i) > 1}
    if broken or repeated:
        sys.exit(f"broken links: {sorted(broken)}, repeated anchors: {sorted(repeated)}")
    (HERE / "index.html").write_text(page, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
