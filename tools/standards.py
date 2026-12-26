"""Cache public C++ working drafts and index their section headings for offline use."""

import hashlib
import re
import shutil
import subprocess
from html import escape
from pathlib import Path
from urllib.request import urlopen


CACHE = Path(__file__).resolve().parents[1] / "cache" / "standards"
WG21 = "https://www.open-std.org/jtc1/sc22/wg21/docs/papers"
# Edition, document number, public PDF, SHA-256 of the referenced copy.
DRAFTS = [
    ("11", "n3337", f"{WG21}/2012/n3337.pdf",
     "b77495d3fa06a9bc8cfb1ba2f9127584c98aa1a903ea885d3fd29e17efa98b36"),
    ("14", "n4140", "https://timsong-cpp.github.io/cppwp/n4140/draft.pdf",
     "ecce48f0ac5e0b570856907e5e3ba9d00c0146002714e21fc674ddb7cef761e6"),
    ("17", "n4659", f"{WG21}/2017/n4659.pdf",
     "642b26867e3803d66696b240b7913042c4ccc37b9b0478b330de247d1daec9d1"),
    ("20", "n4861", f"{WG21}/2020/n4861.pdf",
     "ba9b98596751fa3d16ac7e34996a5b582bb594261162449d5848cba8865253d2"),
    ("23", "n4950", f"{WG21}/2023/n4950.pdf",
     "2a2fdee7eb4271263451468ff689d6fd3bbb377d7c6e45375796badfb60d50a2"),
    ("26 draft", "n5050", f"{WG21}/2026/n5050.pdf",
     "448eede1a455bc745239a3f6cb0d05e124ccecbfe91bd6402b8cd562b205a6f7"),
]

# Some labels wrap to the next line or include operators such as [string::op+=].
HEADING = re.compile(r"^ *(\d+(?:\.\d+)*) +(.+?)(?:\n *)?\[([a-z]\S+)\] *$", re.M)


def fetch(pdf, url, digest):
    if pdf.exists():
        data = pdf.read_bytes()
    else:
        print(f"Downloading {url}", flush=True)
        with urlopen(url, timeout=90) as response:
            data = response.read()
    if hashlib.sha256(data).hexdigest() != digest:
        raise SystemExit(f"Unexpected SHA-256 for {pdf.name}. Check the PDF against {url}.")
    if not pdf.exists():
        pdf.write_bytes(data)


def index_draft(pdf, sections):
    txt = pdf.with_suffix(".txt")
    if not txt.exists() or txt.stat().st_mtime < pdf.stat().st_mtime:
        data = subprocess.check_output(["pdftotext", "-layout", "-enc", "UTF-8", pdf, "-"])
        txt.write_bytes(data)
    # Physical PDF pages include front matter, unlike the printed page numbers.
    for page, body in enumerate(txt.read_text(encoding="utf-8").split("\f"), 1):
        for heading in HEADING.finditer(body):
            number, title, label = heading.groups()
            if not title.strip():  # Defined terms appear below the label.
                title = body[heading.end() + 1:].partition("\n")[0]
            links = sections.setdefault(label, {})
            links[pdf.name] = (number, page, " ".join(title.split()))


def write_index(sections):
    template = Path(__file__).with_suffix(".html").read_text(encoding="utf-8")
    headings = "".join(
        f'<th>C++{edition}<br><a href="{doc}.pdf">{doc.upper()}</a></th>'
        for edition, doc, _, _ in DRAFTS
    )
    rows = []
    for label, links in sorted(sections.items()):
        title = next(reversed(links.values()))[2]
        cells = [f"<th><code>[{escape(label)}]</code><br>{escape(title)}</th>"]
        for _, doc, _, _ in DRAFTS:
            name = f"{doc}.pdf"
            if name in links:
                number, page, _ = links[name]
                cells.append(f'<td><a href="{name}#page={page}">{number}</a></td>')
            else:
                cells.append("<td>—</td>")
        rows.append("<tr>" + "".join(cells) + "</tr>")
    index = CACHE / "index.html"
    page = template.replace("<!-- editions -->", headings)
    index.write_text(page.replace("<!-- sections -->", "\n".join(rows)), encoding="utf-8")
    print(f"{len(rows)} clause labels indexed in {index}")


def main():
    CACHE.mkdir(parents=True, exist_ok=True)
    sections = {}
    converter = shutil.which("pdftotext")
    for edition, doc, url, digest in DRAFTS:
        pdf = CACHE / f"{doc}.pdf"
        fetch(pdf, url, digest)
        print(f"C++{edition}   {pdf.name} verified", flush=True)
        if converter:
            index_draft(pdf, sections)
    if converter:
        write_index(sections)
    else:
        print("PDFs ready. Install Poppler's pdftotext and rerun for text and a clause index.")


if __name__ == "__main__":
    main()
