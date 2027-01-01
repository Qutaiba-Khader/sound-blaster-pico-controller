#!/usr/bin/env python3
"""web/index.html -> a C header with the page compressed. Usage: page.py index.html page.h"""
import gzip
import pathlib
import sys

data = gzip.compress(pathlib.Path(sys.argv[1]).read_bytes(), 9, mtime=0)
rows = [", ".join(map(str, data[i:i + 24])) for i in range(0, len(data), 24)]
out = pathlib.Path(sys.argv[2])
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text("static const unsigned char page_gz[] = {\n" + ",\n".join(rows) + "};\n")
