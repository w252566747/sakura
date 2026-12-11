#!/usr/bin/env python3
"""Guard the selected-text Enter-to-search-next message-loop integration."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
loop = source.split("void CEditWnd::MessageLoop( void )", 1)[1].split("LRESULT CEditWnd::DispatchEvent", 1)[0]
assert "msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN" in loop
assert "const bool editorHasFocus = focusedWindow == activeViewWindow" in loop
assert "!csvEditorHasFocus" in loop
assert "view.GetSelectionInfo().IsTextSelected()" in loop
assert "!view.GetSelectionInfo().IsBoxSelecting()" in loop
assert "view.m_strCurSearchKey.assign(selected.GetStringPtr()" in loop
assert "view.m_nCurSearchKeySequence = GetDllShareData().m_Common.m_sSearch.m_nSearchKeySequence;" in loop
assert "view.m_sCurSearchOption.bRegularExp = false;" in loop
assert "view.m_sCurSearchOption.bWordOnly = false;" in loop
assert "view.m_bCurSearchUpdate = true;" in loop
assert "view.GetSelectionInfo().m_sSelect.GetTo()" in loop
assert "view.GetSelectionInfo().DisableSelectArea(false, false);" in loop
assert "view.GetSelectionInfo().m_bSelectingLock = false;" in loop
assert "m_bSearchAll = TRUE;" in loop
assert "m_bSearchAll = previousSearchAll;" in loop
assert "HandleCommand(F_SEARCH_NEXT" in loop
assert "continue;" in loop
print("selected-text Enter starts a wrapping next-search from the active editor selection")
