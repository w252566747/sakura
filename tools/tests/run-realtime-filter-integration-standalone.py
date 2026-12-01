#!/usr/bin/env python3
"""Static integration checks for the Win32 realtime-filter UI wiring."""
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
commander = (ROOT / "sakura_core/cmd/CViewCommander.cpp").read_text(encoding="utf-8-sig")
matcher = (ROOT / "sakura_core/parse/RealtimeTextFilter.cpp").read_text(encoding="utf-8-sig")
layout = (ROOT / "sakura_core/doc/layout/CLayoutMgr.cpp").read_text(encoding="utf-8-sig")
layout_header = (ROOT / "sakura_core/doc/layout/CLayoutMgr.h").read_text(encoding="utf-8-sig")


def require(text: str, fragment: str, description: str) -> None:
    if fragment not in text:
        raise SystemExit(f"missing realtime-filter integration: {description}")


# Filtering hides unmatched logical lines without replacing the editor.
require(source, "SetRealtimeFilterVisibleRanges(displayRanges, true)", "apply matching ranges to the source editor")
require(source, "SetRealtimeFilterVisibleRanges({}, false)", "restore all source lines when clearing or closing")
require(source, "含む語句", "Japanese include label")
require(source, "除外語句", "Japanese exclude label")
require(source, "すべての語句に一致", "explain AND behavior in the control itself")
require(source, "いずれかの語句に一致", "explain OR behavior in the control itself")
require(source, 'const std::wstring stats = L"一致 "', "Japanese match count status")
require(source, "int dialogWidth = DpiScaleX(500)", "search-dialog-sized fallback")
require(source, "m_cDlgFind.GetHwnd()", "match the existing search dialog size when available")
require(source, "const int runX = clearX - gap - 116", "search action positioned left of clear action")
require(source, "move(IDC_REALTIME_FILTER_RUN, runX", "place the search button at its calculated position")
require(source, "move(IDC_REALTIME_FILTER_CLEAR, clearX", "place the clear button after search")
require(source, "move(IDC_REALTIME_FILTER_STATS, margin, 89, width - margin * 2, 20)", "reserve vertical room for actions in the compact dialog")
require(source, "const int buttonY = 110", "keep action buttons inside the compact filter dialog client area")
require(source, "::GetClientRect(hwnd, &client)", "layout controls from the current dialog client width")
require(source, "move(IDC_REALTIME_FILTER_CLEAR, clearX, buttonY, 88, 24)", "fit the clear action inside the compact dialog height")
require(source, "message == WM_CLOSE || (message == WM_SYSCOMMAND", "handle the filter dialog title-bar close action")
require(source, "MAKEWPARAM(0, IDC_REALTIME_FILTER_CLOSE)", "route the title-bar close action through the editor")
require(source, "wID == IDC_REALTIME_FILTER_CLOSE && (wNotifyCode == BN_CLICKED || wNotifyCode == 0)",
        "hide the criteria window while preserving the active filter")
toggle_filter = source.split("void CEditWnd::ToggleRealtimeFilter()", 1)[1].split("void CEditWnd::", 1)[0]
require(toggle_filter, "CloseRealtimeFilter();", "clear results on the next toolbar click")
if "!::IsWindowVisible(m_hwndRealtimeFilterBar)" in toggle_filter:
    raise SystemExit("toolbar click still reopens the criteria window instead of clearing the filter")
if "DpiScaleX(760)" in source or "DpiScaleY(190)" in source:
    raise SystemExit("filter dialog still uses the oversized fixed dimensions")
require(layout, "bool CLayoutMgr::IsDisplayHiddenLine(CLogicInt logicLine) const", "filter visibility mapping")
require(layout_header, "bool IsDisplayHiddenLine(CLogicInt logicLine) const", "source-view visibility API")

# Editing and clipboard commands remain available while the filter is active.
if "IsRealtimeFilterSafeCommand" in commander or "フィルター表示中は編集できません" in commander + source:
    raise SystemExit("filter edit restriction is still present")
require(source, "m_bRealtimeFilterScanComplete && wID == F_COPY", "only intercept copy after a complete filter scan")
require(source, "if (focus == m_hwndRealtimeFilterInclude || focus == m_hwndRealtimeFilterExclude)", "route clipboard commands to a focused filter edit")
require(matcher, "std::vector<std::wstring> ParseTerms(std::wstring_view delimitedTerms)", "shared multi-term parser")
require(source, "textfilter::ParseTerms(value)", "use the tested parser for UI conditions")
require(source, "m_bRealtimeFilterScanActive = false;", "clear scan-active state on error paths")

# A stale Ctrl-down state must be reconciled when Sakura receives activation.
activate_app = source.split("case WM_ACTIVATEAPP:", 1)[1].split("case WM_ENABLE:", 1)[0]
require(activate_app, "GetKeyboardState(keyboardState)", "read the thread keyboard state on activation")
require(activate_app, "GetAsyncKeyState(key)", "compare against the physical keyboard state")
require(activate_app, "SetKeyboardState(keyboardState)", "clear stale modifier state")
require(activate_app, "if (m_bIsActiveApp)", "leave keyboard state unchanged when deactivating")

# Results are version-tagged and cancellation invalidates queued messages.
require(source, "result->documentVersion != GetDocument()->m_uCurlSyntaxVersion", "reject stale document results")
require(source, "result->requestToken != m_uRealtimeFilterToken", "reject stale request results")
require(source, "case IDC_REALTIME_FILTER_CANCEL:", "cancel action")
require(source, "++m_uRealtimeFilterToken;", "cancel generation invalidation")
require(source, "if (m_pRealtimeFilterService) m_pRealtimeFilterService->Cancel();", "worker cancellation")
require(source, "処理を中止しました。原文全行を表示しています", "cancel restores the original full view")

# The incremental append cache validates old line content and line-ending state.
require(source, "m_bRealtimeFilterAppendCachePending = m_bRealtimeFilterScanComplete", "append cache gate")
require(source, "textfilter::FingerprintLine(lineText, line->GetEol().IsValid())", "line fingerprint check")
require(source, "m_vRealtimeFilterAppendCacheFingerprints[lineNumber]", "detect changed old prefix")
require(source, "m_bRealtimeFilterDocumentLoading", "wait for external reload completion")

print("realtime-filter layout, editing/clipboard routing and source-view integration checks passed (not a GUI test)")
