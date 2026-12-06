"""Rebuild docs/diagrams.html from docs/DIAGRAMS.md.

Run after editing DIAGRAMS.md:  python docs/build_diagrams_html.py
The page draws the diagrams with Mermaid in the browser (needs internet the first time).
"""

import html
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))

PAGE = """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>File Manager - System Design Diagrams</title>
<style>
  body {{ font-family: "Segoe UI", system-ui, sans-serif; margin: 0; background: #f6f7f9; color: #1f2937; }}
  header {{ background: #ffffff; border-bottom: 1px solid #e5e7eb; padding: 24px 32px; }}
  header h1 {{ margin: 0 0 4px; font-size: 22px; }}
  header p {{ margin: 0; color: #6b7280; }}
  nav {{ padding: 12px 32px; display: flex; flex-wrap: wrap; gap: 6px 14px; font-size: 14px; }}
  nav a {{ color: #2563eb; text-decoration: none; }}
  section {{ background: #ffffff; margin: 16px 32px; padding: 20px 24px; border: 1px solid #e5e7eb;
             border-radius: 8px; page-break-inside: avoid; break-inside: avoid; }}
  section h2 {{ margin: 0 0 12px; font-size: 18px; }}
  .mermaid {{ text-align: center; overflow-x: auto; }}
  table {{ border-collapse: collapse; width: 100%; font-size: 14px; margin-top: 16px; }}
  th, td {{ border: 1px solid #e5e7eb; padding: 6px 10px; text-align: left; vertical-align: top; }}
  th {{ background: #f9fafb; }}
  @media print {{ nav {{ display: none; }} body {{ background: #fff; }} section {{ border: none; margin: 0 0 24px; }} }}
</style>
</head>
<body>
<header>
  <h1>File System Directories and File Management</h1>
  <p>System analysis and design diagrams. Press Ctrl+P and choose "Save as PDF" to export.</p>
</header>
<nav>{nav}</nav>
{sections}
<script type="module">
  import mermaid from "https://cdn.jsdelivr.net/npm/mermaid@11.4.1/dist/mermaid.esm.min.mjs";
  mermaid.initialize({{ startOnLoad: true, theme: "default", securityLevel: "loose",
                        flowchart: {{ htmlLabels: true }} }});
</script>
</body>
</html>
"""


def table_to_html(lines):
    rows = [[c.strip() for c in line.strip().strip("|").split("|")] for line in lines if not re.match(r"^\|[-| ]+\|$", line.strip())]
    head, body = rows[0], rows[1:]
    out = ["<table><tr>" + "".join(f"<th>{html.escape(c)}</th>" for c in head) + "</tr>"]
    for row in body:
        cells = "".join(f"<td>{html.escape(c).replace('`', '')}</td>" for c in row)
        out.append(f"<tr>{cells}</tr>")
    out.append("</table>")
    return "\n".join(out)


def main():
    with open(os.path.join(HERE, "DIAGRAMS.md"), encoding="utf-8") as f:
        text = f.read()
    sections, nav = [], []
    for number, chunk in enumerate(re.split(r"^## ", text, flags=re.M)[1:], 1):
        title = chunk.splitlines()[0].strip()
        anchor = f"d{number}"
        diagrams = re.findall(r"```mermaid\n(.*?)```", chunk, flags=re.S)
        body = "".join(f'<div class="mermaid">\n{html.escape(d)}</div>\n' for d in diagrams)
        table_lines = [line for line in chunk.splitlines() if line.startswith("|")]
        if table_lines:
            body += table_to_html(table_lines)
        sections.append(f'<section id="{anchor}"><h2>{html.escape(title)}</h2>\n{body}</section>')
        nav.append(f'<a href="#{anchor}">{html.escape(title)}</a>')
    page = PAGE.format(nav="\n".join(nav), sections="\n".join(sections))
    with open(os.path.join(HERE, "diagrams.html"), "w", encoding="utf-8") as f:
        f.write(page)
    print(f"Wrote diagrams.html with {len(sections)} sections.")


if __name__ == "__main__":
    main()
