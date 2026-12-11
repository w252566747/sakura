#!/usr/bin/env python3
"""Exercise the production marker store's cross-window replacement semantics."""
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="sakura-word-marker-") as directory:
    root = Path(directory)
    (root / "charset").mkdir()
    (root / "StdAfx.h").write_text("#pragma once\n")
    (root / "charset/charcode.h").write_text(
        "#pragma once\n#include <cwctype>\n#define IS_KEYWORD_CHAR(c) (std::iswalnum(c) || (c) == L'_')\n")
    for name in ("CWordMarker.cpp", "CWordMarker.h"):
        shutil.copy(ROOT / "sakura_core/view/colors" / name, root / name)
    (root / "test.cpp").write_text(r'''#include "CWordMarker.h"
#include <cassert>
#include <string>
int main() {
  CWordMarker marker;
  int doc1 = 1, doc2 = 2, end = 0;
  marker.SetAutomatic(&doc1, L"local1");
  marker.SetAutomatic(&doc2, L"local2");
  marker.ReplaceFixed({{L"shared", 0x80001234u, true}, {L"other", 0x80005678u, false}});
  assert(marker.Entries().size() == 2 && marker.Entries()[0].word == L"shared");
  assert(!marker.Entries()[1].enabled && marker.Entries()[0].color == 0x80001234u);
  assert(*marker.AutomaticWord(&doc1) == L"local1" && *marker.AutomaticWord(&doc2) == L"local2");
  assert(marker.Match(&doc1, L"shared other local1", 19, 0, &end) == 1 && end == 6);
  assert(marker.Match(&doc1, L"shared other local1", 19, 7, &end) == 0);
  assert(marker.Match(&doc1, L"shared other local1", 19, 13, &end) == 33);
  marker.ReplaceFixed({});
  assert(marker.Entries().empty() && *marker.AutomaticWord(&doc1) == L"local1");
}
''')
    subprocess.run(["clang++", "-std=c++17", "-fsanitize=undefined", "-I", str(root),
                    str(root / "CWordMarker.cpp"), str(root / "test.cpp"), "-o", str(root / "test")], check=True)
    subprocess.run([str(root / "test")], check=True)
print("marker replacement preserves per-document automatic highlights")
