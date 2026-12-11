#!/usr/bin/env python3
"""Static integration checks for the Win32 realtime-filter UI wiring."""
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
resource_bytes = (ROOT / "sakura_core/sakura_rc.rc").read_bytes()
resource = resource_bytes[2:].decode("utf-16-le")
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
require(resource, '"含む語句",IDC_REALTIME_FILTER_INCLUDE_LABEL', "Japanese include label")
require(resource, '"除外語句",IDC_REALTIME_FILTER_EXCLUDE_LABEL', "Japanese exclude label")
require(source, "すべての語句に一致", "explain AND behavior in the control itself")
require(source, "いずれかの語句に一致", "explain OR behavior in the control itself")
require(source, 'const std::wstring stats = L"一致 "', "Japanese match count status")
find_template = resource.split("IDD_FIND DIALOGEX", 1)[1].split("\r\nEND", 1)[0]
filter_template = resource.split("IDD_REALTIME_FILTER DIALOGEX", 1)[1].split("\r\nEND", 1)[0]
for copied_part in ("30, 0, 284, 93", 'FONT 9, "ＭＳ Ｐゴシック", 0, 0, 0x1'):
    require(find_template, copied_part, "source search dialog template component")
    require(filter_template, copied_part, "copy the actual search dialog template geometry and style")
find_style = find_template.split("STYLE ", 1)[1].split("\r\n", 1)[0].replace(" | WS_VISIBLE", "")
filter_style = filter_template.split("STYLE ", 1)[1].split("\r\n", 1)[0]
if find_style != filter_style:
    raise SystemExit("filter dialog frame/style no longer matches the search dialog")
require(filter_template, 'DEFPUSHBUTTON   "検索実行",IDC_REALTIME_FILTER_RUN,221,4,58,14',
        "replace the first search-dialog action with filter execution")
require(filter_template, 'PUSHBUTTON      "クリア",IDC_REALTIME_FILTER_CLEAR,221,20,58,14',
        "replace the second search-dialog action with Clear")
require(filter_template, 'PUSHBUTTON      "該当行マーク",IDC_REALTIME_FILTER_MARK,221,38,58,14',
        "retain the search-dialog matching-line mark button")
require(filter_template, 'PUSHBUTTON      "閉じる",IDC_REALTIME_FILTER_CLOSE,221,57,58,14',
        "retain the search-dialog Close button")
require(source, "CreateDialogParamW(instance, MAKEINTRESOURCEW(IDD_REALTIME_FILTER)",
        "instantiate the copied native dialog resource")
if "RegisterRealtimeFilterDialogClass" in source or "SakuraRealtimeFilterDialog" in source:
    raise SystemExit("filter dialog still uses the separately drawn custom window class")
require(source, "message == WM_CLOSE || (message == WM_SYSCOMMAND", "handle the filter dialog title-bar close action")
require(source, "::ShowWindow(hwnd, SW_HIDE);", "hide the modeless filter dialog immediately on title-bar close")
require(source, "MAKEWPARAM(0, IDC_REALTIME_FILTER_CLOSE)", "route the title-bar close action through the editor")
require(source, "wID == IDC_REALTIME_FILTER_CLOSE && (wNotifyCode == BN_CLICKED || wNotifyCode == 0)",
        "hide the criteria window while preserving the active filter")
close_filter = source.split("if (wID == IDC_REALTIME_FILTER_CLOSE", 1)[1].split("if (hwndCtl && (wID == IDC_REALTIME_FILTER_INCLUDE", 1)[0]
require(close_filter, "m_cToolbar.UpdateToolbar()", "refresh toolbar state immediately when the dialog closes")
if "CloseRealtimeFilter(" in close_filter or "SetRealtimeFilterVisibleRanges({}, false)" in close_filter:
    raise SystemExit("closing the criteria dialog must preserve the applied filtered view")
require(source, "return m_bRealtimeFilterButtonOn;",
	"keep the filter button checked until the explicit Clear action")
invalidate_filter = source.split("void CEditWnd::InvalidateRealtimeFilterResults", 1)[1].split("void CEditWnd::ContinueRealtimeFilterScan", 1)[0]
require(invalidate_filter, "m_cToolbar.UpdateToolbar()", "turn the filter button off when Clear restores the source")
toggle_filter = source.split("void CEditWnd::ToggleRealtimeFilter()", 1)[1].split("void CEditWnd::", 1)[0]
require(toggle_filter, "::ShowWindow(m_hwndRealtimeFilterBar, SW_SHOW)", "reopen the criteria window from the toolbar")
require(toggle_filter, "m_bRealtimeFilterButtonOn = true", "light the filter control when filtering is first opened")
require(toggle_filter, "SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW", "raise the existing criteria window without resetting it")
if "CloseRealtimeFilter();" in toggle_filter:
    raise SystemExit("toolbar click still exits filter mode")
if "InvalidateRealtimeFilterResults();" in toggle_filter.split("if (m_bRealtimeFilterMode)", 1)[1].split("if (m_bCSVTableMode)", 1)[0]:
    raise SystemExit("reopening the criteria dialog must preserve current filter results")
require(filter_template, '"クリア"', "label the condition reset action as Clear")
require(filter_template, '"該当行マーク"', "provide a filter-match bookmark action")
require(source, "case IDC_REALTIME_FILTER_MARK:", "handle filter-match bookmark action")
clear_filter = source.split("case IDC_REALTIME_FILTER_CLEAR:", 1)[1].split("case IDC_REALTIME_FILTER_RUN:", 1)[0]
require(clear_filter, "ClearRealtimeFilterConditions();", "clear conditions and applied results from the explicit Clear action")
require(source, "CBookmarkGetter(line).IsBookmarked()", "inspect bookmark state for matching rows")
require(source, "CBookmarkSetter(line).SetBookmark(setBookmarks)", "toggle matching-row bookmarks on or off")
require(source, 'setBookmarks ? L"設定しました。" : L"解除しました。"', "report bookmark toggle direction")
require(filter_template, '"最新の一致行へ自動スクロール"', "explain the autoscroll option in Japanese")
require(source, "result->finalBatch && m_bRealtimeFilterAutoScroll", "navigate only after the final filter batch")
require(source, "m_cLayoutMgr.LogicToLayout(", "map the matching source line into the editor view")
require(source, "GetActiveView().ScrollAtV(targetPosition.y)", "scroll the editor to the newest matching line")
if "ListView_EnsureVisible(m_hwndRealtimeFilterList" in source:
    raise SystemExit("autoscroll still targets the hidden result list")
require(layout, "bool CLayoutMgr::IsDisplayHiddenLine(CLogicInt logicLine) const", "filter visibility mapping")
require(layout_header, "bool IsDisplayHiddenLine(CLogicInt logicLine) const", "source-view visibility API")

# Editing and clipboard commands remain available while the filter is active.
if "IsRealtimeFilterSafeCommand" in commander or "フィルター表示中は編集できません" in commander + source:
    raise SystemExit("filter edit restriction is still present")
require(source, "m_bRealtimeFilterScanComplete && wID == F_COPY", "only intercept copy after a complete filter scan")
require(source, "if (focus == m_hwndRealtimeFilterInclude || focus == m_hwndRealtimeFilterExclude)", "route clipboard commands to a focused filter edit")
require(matcher, "std::vector<std::wstring> ParseTerms(std::wstring_view delimitedTerms)", "shared multi-term parser")
require(source, "textfilter::ParseTerms(value)", "use the tested parser for UI conditions")
start_filter = source.split("void CEditWnd::StartRealtimeFilterScan()", 1)[1].split(
    "void CEditWnd::ToggleCSVTableMode()", 1)[0]
require(start_filter, "options.includeTerms.empty() && options.excludeTerms.empty()",
        "treat a filter execution with no keyword terms as Clear")
require(start_filter, "ClearRealtimeFilterConditions();", "reuse the explicit Clear action for empty criteria")
require(start_filter, "m_bRealtimeFilterButtonOn = true", "turn filtering on again when non-empty criteria are executed")
require(start_filter, "m_cToolbar.UpdateToolbar()", "refresh filter button state after non-empty execution")
clear_helper = source.split("void CEditWnd::ClearRealtimeFilterConditions()", 1)[1].split(
    "void CEditWnd::StartRealtimeFilterScan()", 1)[0]
for fragment in ("m_bRealtimeFilterButtonOn = false", "SetWindowTextW(m_hwndRealtimeFilterInclude, L\"\")",
                 "SetWindowTextW(m_hwndRealtimeFilterExclude, L\"\")", "InvalidateRealtimeFilterResults()"):
    require(clear_helper, fragment, "empty filter restores the same state as the Clear button")
require(source, "m_bRealtimeFilterScanActive = false;", "clear scan-active state on error paths")
require(source, "::SetFocus(m_hwndRealtimeFilterInclude);", "restore condition editing after a completed search")

# Flow's cross-computer modifier issue is external to Sakura. Activation must
# not rewrite keyboard state or synthesize key transitions as a workaround.
activate_app = source.split("case WM_ACTIVATEAPP:", 1)[1].split("case WM_ENABLE:", 1)[0]
for keyboard_api in ("GetKeyboardState(", "GetAsyncKeyState(", "SetKeyboardState(",
                     "SendInput(", "keybd_event("):
    if keyboard_api in activate_app:
        raise SystemExit(f"activation must not manipulate modifier state: {keyboard_api}")
require(activate_app, "m_bIsActiveApp = (wParam != 0)", "track native activation state")
require(activate_app, "ClearMouseState();", "retain normal mouse-state cleanup")
require(activate_app, "UpdateCaption();", "retain activation caption update")
require(activate_app, "Timer_ONOFF( m_bIsActiveApp )", "retain activation timers")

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
load_filter = source.split("void CEditWnd::NotifyRealtimeFilterDocumentLoading", 1)[1].split(
    "void CEditWnd::NotifyRealtimeFilterDocumentLoadFinished", 1)[0]
for fragment in (
    "m_strRealtimeFilterReloadInclude = readFilterText(m_hwndRealtimeFilterInclude)",
    "m_strRealtimeFilterReloadExclude = readFilterText(m_hwndRealtimeFilterExclude)",
    "m_bRealtimeFilterRestoreConditionsAfterLoad = true",
):
    require(load_filter, fragment, "snapshot active filter criteria before external reload")
finished_filter_load = source.split("void CEditWnd::NotifyRealtimeFilterDocumentLoadFinished", 1)[1].split(
    "void CEditWnd::CloseRealtimeFilter", 1)[0]
for fragment in (
    "SetWindowTextW(m_hwndRealtimeFilterInclude, m_strRealtimeFilterReloadInclude.c_str())",
    "SetWindowTextW(m_hwndRealtimeFilterExclude, m_strRealtimeFilterReloadExclude.c_str())",
    "m_bRealtimeFilterRestoreConditionsAfterLoad = false",
    "InvalidateRealtimeFilterResults(m_bRealtimeFilterAppendCachePending)",
):
    require(finished_filter_load, fragment, "restore filter criteria without dropping append cache")
# Add Start 2026-12-11 Codex: Completed filters resume after external reload.
require(finished_filter_load, "m_bRealtimeFilterMode && m_bRealtimeFilterAppendCachePending", "resume only an active completed filter")
require(finished_filter_load, "if (resumeFilterAfterReload) StartRealtimeFilterScan();", "rescan reloaded logs")
if finished_filter_load.index("InvalidateRealtimeFilterResults(m_bRealtimeFilterAppendCachePending)") > finished_filter_load.index("if (resumeFilterAfterReload) StartRealtimeFilterScan();"):
    raise SystemExit("external reload must invalidate stale results before restarting the scan")
# Add End 2026-12-11 Codex
if "EN_CHANGE && !m_bRealtimeFilterDocumentLoading" not in source:
    raise SystemExit("restoring filter text during document loading must not discard the append cache")

print("realtime-filter layout, editing/clipboard routing and source-view integration checks passed (not a GUI test)")
