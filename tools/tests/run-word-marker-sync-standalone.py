#!/usr/bin/env python3
"""Exercise the production marker store's cross-window replacement semantics."""
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
mouse = (ROOT / "sakura_core/view/CEditView_Mouse.cpp").read_text(encoding="utf-8-sig")
menu = (ROOT / "sakura_core/cmd/CViewCommander_CustMenu.cpp").read_text(encoding="utf-8-sig")
sync = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
paint = (ROOT / "sakura_core/view/CEditView_Paint.cpp").read_text(encoding="utf-8-sig")
selection = (ROOT / "sakura_core/view/CViewSelect.cpp").read_text(encoding="utf-8-sig")
coloring = (ROOT / "sakura_core/view/colors/CColor_Found.cpp").read_text(encoding="utf-8-sig")
strategy = (ROOT / "sakura_core/view/colors/CColorStrategy.cpp").read_text(encoding="utf-8-sig")
assert "seenMarkerColors" in mouse and "seenColors" in menu
assert "GetDocument()->OnChangeSetting(true, false)" in menu
assert "GetDocument()->OnChangeSetting(true, false)" in sync
assert "if (hasDirectBackColor) bkcolor = directBackColor;" in paint
marker_strategy = coloring.split("bool CColor_WordMarker::BeginColor", 1)[1].split(
    "bool CColor_WordMarker::EndColor", 1)[0]
assert "m_directBackColor = colors[preferred].m_sColorAttr.m_cBACK;" in marker_strategy
assert "m_directBackColor = colors[index].m_sColorAttr.m_cBACK;" in marker_strategy
assert "m_hasDirectBackColor = true;" in marker_strategy
assert "m_pStrategyMarker && m_pStrategyMarker->HasDirectBackColor()" in strategy
assert "entry.word.find(query) != std::wstring::npos" in paint
assert "m_bCurSrchKeyMark || selectionIsMarkerQuery" in paint
assert "bool IsMarkerSubstringSelection(CEditView& view)" in selection
assert "pView->m_bCurSrchKeyMark || IsMarkerSubstringSelection(*pView)" in selection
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
  CWordMarker colors;
  const unsigned first = colors.NextColor({1u, 2u});
  assert(first == 1u);
  assert(colors.Toggle(L"first", first));
  const unsigned second = colors.NextColor({1u, 2u});
  assert(second == 2u && second != first);
}
''')
    subprocess.run(["clang++", "-std=c++17", "-fsanitize=undefined", "-I", str(root),
                    str(root / "CWordMarker.cpp"), str(root / "test.cpp"), "-o", str(root / "test")], check=True)
    subprocess.run([str(root / "test")], check=True)
print("marker replacement preserves per-document automatic highlights")
