#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# flutter's own words on the browser emulator's page (tools/build.sh --web, after fm1-base's build.py): under its
# title, what it is and the way back to the site's other pages.   tools/emu_page.py app/build/emu/index.html
import sys
from pathlib import Path

MARK = "</h1>\n</header>"
WORDS = """</h1>
  <p>The FM-1's own firmware, running in your browser, with a USB stick of demo loops in it.</p>
  <nav><a href="../">Home</a><a href="../manual/">Manual</a><a href="../install/">Install</a></nav>
</header>"""

p = Path(sys.argv[1])
s = p.read_text(encoding="utf-8")
if s.count(MARK) != 1:
    raise SystemExit(f"{p}: fm1-base's page has no header to put flutter's words in")
p.write_bytes(s.replace(MARK, WORDS).encode("utf-8"))
