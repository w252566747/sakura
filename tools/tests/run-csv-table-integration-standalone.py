#!/usr/bin/env python3
"""Static integration checks for responsive Win32 CSV snapshot collection."""
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
header = (ROOT / "sakura_core/window/CEditWnd.h").read_text(encoding="utf-8-sig")
search_agent = (ROOT / "sakura_core/agent/CSearchAgent.cpp").read_text(encoding="utf-8-sig")


def require(text: str, fragment: str, description: str) -> None:
    if fragment not in text:
        raise SystemExit(f"missing CSV integration: {description}")


require(header, "IDT_CSV_TABLE_SNAPSHOT", "snapshot collection timer")
require(header, "void ContinueCSVTableSnapshot();", "chunk continuation entry point")
require(header, "void SubmitCSVTableParseSnapshot();", "worker submit entry point")
require(source, "case IDT_CSV_TABLE_SNAPSHOT:", "timer dispatch")
require(source, "processedLines < 2048", "bounded per-turn row count")
require(source, "\n\t\t\t\t32768,", "bounded single-line copy size")
require(source, "CSV_SNAPSHOT_UI_BUDGET = std::chrono::milliseconds(2)", "bounded per-turn time budget")
require(source, "CSV_SNAPSHOT_TIMER_INTERVAL_MS = 8", "yield between bounded UI-thread snapshot batches")
require(source, "IDT_CSV_TABLE_SNAPSHOT, CSV_SNAPSHOT_TIMER_INTERVAL_MS, nullptr",
        "yield between bounded UI-thread snapshot batches")
require((ROOT / "sakura_core/parse/CSVTableParseService.h").read_text(encoding="utf-8-sig"),
        "ScheduleFromSnapshot", "reparse cached source text without copying document lines")
require(source, "cachedSourceIsCurrent", "reuse a parsed snapshot when the document version is unchanged")
require(source, "m_uCSVTableSnapshotDocumentIdentity == documentIdentity", "bind cached CSV data to its document")
require(source, "m_bCSVTableParseInFlight", "reuse an in-flight parse when the source version is unchanged")
table_mode = source[source.index("void CEditWnd::ToggleCSVTableMode()"):source.index("void CEditWnd::RunCSVCheck()")]
if "m_csvTableModel.reset()" in table_mode or "m_csvTableSnapshot.reset()" in table_mode:
    raise SystemExit("CSV view toggle must retain the current document snapshot")
if "m_pCSVTableParseService->Cancel()" in table_mode:
    raise SystemExit("CSV view toggle must not cancel a parse for an unchanged document")
require(source, "m_uCSVTableSnapshotDocumentIdentity = 0", "invalidate snapshot identity after document replacement")
require(source, "ListView_SubItemHitTest(m_hwndCSVTable, &hit)", "edit the subitem under the double-click")
require(source, "PostMessageW(GetHwnd(), WM_APP_CSV_BEGIN_CELL_EDIT", "defer cell editor creation until ListView focus handling completes")
require(source, "PostMessageW(owner->GetHwnd(), WM_APP_CSV_FINISH_CELL_EDIT", "defer cell edit commit until focus handling completes")
require(source, "reinterpret_cast<HWND>(wParam) == m_hwndCSVCellEdit", "ignore stale deferred cell edit commits")
cell_edit_finish = source[source.index("void CEditWnd::FinishCSVCellEdit(bool commit)"):source.index("LRESULT CALLBACK CEditWnd::CSVTableProc")]
require(cell_edit_finish, "const CLogicRange logicRange(logicFrom, logicTo);", "target the original CSV cell by logic range")
require(cell_edit_finish, "Command_INSTEXT(false, patch.replacement.c_str()", "edit CSV source without visible editor coordinates")
require(cell_edit_finish, "true, false, true, &logicRange", "use fast logic-range replacement in CSV view mode")
require(cell_edit_finish, "view.GetSelectionInfo().CancelMouseSelecting();",
        "clear stale hidden-view mouse selection before CSV source edits")
batch_edit = source[source.index("bool CEditWnd::ApplyCSVEditBatch("):source.index("void CEditWnd::ShowCSVTableContextMenu(")]
require(batch_edit, "const CLogicRange logicRange(logicFrom, logicTo);",
        "target inserted or deleted CSV source ranges by logic coordinates")
require(batch_edit, "Command_INSTEXT(false, patch.replacement.c_str()",
        "edit row and column insertions without stale text-view coordinates")
require(batch_edit, "m_bCSVFastTableEditInProgress = true;",
        "suppress duplicate full parses while applying a positional batch edit")
require(batch_edit, "document->m_uCurlSyntaxVersion == documentVersionBeforeEdit",
        "reject an edit command that did not change the source document")
require(batch_edit, "ScheduleCSVTablePatchedSnapshot(patch,",
        "reparse the inserted row or column from the applied source patch")
require(search_agent, "if( bChangeOneLine && 0 < nInsLen && i == pArg->sDelRange.GetFrom().y )",
        "insert replacement text for an empty logical range")
require(search_agent, "tmp.AppendString(pLine, nWorkPos);\n\t\t\t\ttmp.AppendString(pInsData, nInsLen);\n\t\t\t\ttmp.AppendString(&pLine[nWorkPos], nAfterLen);",
        "preserve source text around the empty field and its line ending")
require(search_agent, "pArg->nInsSeq = CModifyVisitor().GetLineModifiedSeq(pCDocLine);",
        "preserve undo sequence for pure insertion")
if "GetCaret().MoveCursor(layoutRange.GetFrom(), false)" in cell_edit_finish:
    raise SystemExit("CSV cell edits must not position the hidden text view caret through layout coordinates")
require(source, "m_bCSVOperationsColumnsInitialized", "cache CSV column combo population between tab changes")
refresh_dialog = source[source.index("void CEditWnd::RefreshCSVOperationsDialog()"):source.index("void CEditWnd::HandleCSVOperationsCommand(")]
require(refresh_dialog, "CSV_OP_FILTER_COLUMN, CB_SETCURSEL", "refresh selected column without rebuilding its list")
require(refresh_dialog, "CSV_OP_SORT_COLUMN, CB_SETCURSEL", "refresh selected sort column without rebuilding its list")
require(source, "GetDocument()->m_uCurlSyntaxVersion != m_uCSVTableSnapshotVersion", "restart when document changes")
require(source, "csvtable::snapshot::AppendNextChunk(", "production bounded chunk helper")
chunk_helper = (ROOT / "sakura_core/parse/CSVTableSnapshotChunk.h").read_text(encoding="utf-8")
require(chunk_helper, "sourceOffset += chunkLength", "advance source offset after successful append")
require(chunk_helper, "std::min(remaining, maxChunkLength)", "respect maximum per-call chunk length")
require(source, "m_pCSVTableParseService->Schedule(documentId, version, std::move(text)", "parse snapshot on worker")
require(source, "KillTimer(m_hWnd, IDT_CSV_TABLE_SNAPSHOT)", "stop collection at window teardown")
schedule = source[source.index("void CEditWnd::ScheduleCSVTableParse()"):source.index("void CEditWnd::ContinueCSVTableSnapshot()")]
if "for (const CDocLine* line" in schedule:
    raise SystemExit("CSV scheduling still walks the entire source synchronously")
loading = source[source.index("void CEditWnd::NotifyRealtimeFilterDocumentLoading"):source.index("void CEditWnd::NotifyRealtimeFilterDocumentLoadFinished")]
require(loading, "m_pCSVTableSnapshotScanLine = nullptr", "invalidate line cursor before document replacement")
require(loading, "FinishCSVCellEdit(false)", "discard in-progress cell editor before document replacement")
require(loading, "m_pCSVTableParseService->Cancel()", "cancel parse before document replacement")
finished = source[source.index("void CEditWnd::NotifyRealtimeFilterDocumentLoadFinished"):source.index("void CEditWnd::CloseRealtimeFilter")]
require(finished, "if (m_bCSVTableMode) ScheduleCSVTableParse();", "rebuild CSV snapshot after document load")

print("CSV snapshot UI integration static checks passed (not a Win32 GUI test)")
