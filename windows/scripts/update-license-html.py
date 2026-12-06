"""Regenerate the source and notice lists in LICENSE/README.html and README.en.html.

VidDeck: the lists after "<h2>ソースコード</h2>" (pinned third-party sources)
and "<h2>第三者の著作権表示・許諾原文</h2>" (notice files per component) are
built from LICENSE/third-party-sources.json and third-party-components.json,
so they always match the audited inventory. Run it after changing either file.
VidDeck 1.23.1: the English translation README.en.html gets the same lists
after "<h2>Source code</h2>" and "<h2>Third-party copyright notices and
original license texts</h2>".
"""

from __future__ import annotations

import html
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
LICENSE = ROOT / "LICENSE"
# (file name, heading before the source list, heading of the notice list)
PAGES = (
    ("README.html", "<h2>ソースコード</h2>", "<h2>第三者の著作権表示・許諾原文</h2>"),
    ("README.en.html", "<h2>Source code</h2>",
     "<h2>Third-party copyright notices and original license texts</h2>"),
)


def update_page(name: str, source_heading: str, notice_heading: str,
                sources: list, inventory: dict) -> None:
    page_path = LICENSE / name
    raw = page_path.read_bytes().decode("utf-8")
    newline = "\r\n" if "\r\n" in raw else "\n"
    page = raw.replace("\r\n", "\n")

    start = page.index(source_heading)
    paragraph_end = page.index("</p>\n", start) + len("</p>\n")
    if not page.rstrip().endswith("</html>"):
        raise RuntimeError(f"{name} must end with </html>")

    lines = []
    for entry in sorted(sources, key=lambda e: e["component"]):
        lines.append(
            f'<details><summary>{html.escape(entry["component"])} {html.escape(entry["version"])}</summary>'
            f'<a href="{html.escape(entry["url"])}">{html.escape(entry["file"])}</a><br>'
            f'SHA-256: <code>{entry["sha256"]}</code></details>')
    lines.append(notice_heading)
    for component_name, component in inventory["components"].items():
        lines.append(f'<details><summary>{html.escape(component_name)} {html.escape(component["version"])} - '
                     f'{html.escape(component["license"])}</summary><ul>')
        for notice in sorted(component["notices"]):
            lines.append(f'<li><a href="{html.escape(notice)}">{html.escape(notice)}</a></li>')
        lines.append("</ul></details>")
    lines.append("</html>")
    page = page[:paragraph_end] + "\n".join(lines) + "\n"
    page_path.write_bytes(page.replace("\n", newline).encode("utf-8"))
    print(f"{name}: {len(sources)} sources, {len(inventory['components'])} components")


def main() -> int:
    sources = json.loads((LICENSE / "third-party-sources.json").read_text(encoding="utf-8"))["sources"]
    inventory = json.loads((LICENSE / "third-party-components.json").read_text(encoding="utf-8"))
    for name, source_heading, notice_heading in PAGES:
        update_page(name, source_heading, notice_heading, sources, inventory)
    return 0


if __name__ == "__main__":
    sys.exit(main())
