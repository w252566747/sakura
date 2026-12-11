#!/usr/bin/env python3
"""Compile and exercise the production CSV parser and table model."""
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def main() -> None:
    dialog_source = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
    assert "if (message == WM_CTLCOLORLISTBOX)" in dialog_source
    assert dialog_source.count("CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL") == 6
    assert "IsCSVOperationsComboControl(control.id) ? WS_EX_CLIENTEDGE : 0" in dialog_source
    assert "CB_SETITEMHEIGHT, 1, itemHeight" in dialog_source
    assert "Match the search dialog: frame both the combo and its selection" in dialog_source
    assert "SetWindowLongPtrW(edit, GWL_EXSTYLE, editExtendedStyle | WS_EX_CLIENTEDGE)" in dialog_source
    assert "CB_SETITEMHEIGHT, 0, itemHeight" not in dialog_source
    assert dialog_source.count('L"EDIT", L"') >= 10
    assert dialog_source.count("ES_AUTOHSCROLL | ES_READONLY | WS_BORDER") == 9
    assert "IsCSVOperationsLabelControl(control.id) ? 0 : WS_TABSTOP" in dialog_source
    assert "EM_SETREADONLY, TRUE, 0" in dialog_source
    assert "CB_SETEXTENDEDUI, TRUE, 0" in dialog_source
    assert "SendMessageW(tabs, WM_SETFONT" in dialog_source
    assert 'L"区切り単位"' in dialog_source
    assert 'L"カンマ（,）"' in dialog_source and 'L"セミコロン（;）"' in dialog_source
    assert "CSV_OP_DELIMITER, CB_ADDSTRING" in dialog_source
    assert "SetCSVDelimiter(delimiters[selection], false)" in dialog_source
    assert "ShowCSVOperationsDialog(bool focusDelimiterSettings)" in dialog_source
    delimiter_setter = dialog_source.split("void CEditWnd::SetCSVDelimiter(", 1)[1].split(
        "void CEditWnd::ToggleCSVHeader()", 1)[0]
    assert "MYWM_SAVE_ENHANCEMENT_SETTINGS" in delimiter_setter
    assert 'cProfile.SetProfileData(L"CSVTable", L"Delimiter"' in (
        ROOT / "sakura_core/env/CShareData_IO.cpp").read_text(encoding="utf-8-sig")
    assert "m_bCSVAutoDetectDelimiter = true;" not in dialog_source
    assert "bool autoDetectDelimiter = false;" in (ROOT / "sakura_core/parse/CSVTableSettings.h").read_text()
    assert "bool m_bCSVAutoDetectDelimiter = false;" in (ROOT / "sakura_core/window/CEditWnd.h").read_text()
    assert "CellSourceText(dataRow, dataColumn)" in dialog_source
    assert "PrepareCellSourceEdit(dataRow, dataColumn, value)" in dialog_source
    assert "if (message == WM_PAINT)" in dialog_source
    assert "void CEditWnd::PaintCSVTableBands(HDC hdc, const RECT& invalidRect)" in dialog_source
    assert "GetUpdateRect(hwnd, &invalidRect, FALSE)" in dialog_source
    assert "m_bCSVCollectingPaintCellText = true" in dialog_source
    assert "m_csvTablePaintCellText.find({ item, subItem })" in dialog_source
    assert "m_ColorInfoArr[COLORIDX_SEARCH].m_sColorAttr.m_cBACK" in dialog_source
    assert "::DrawTextW(hdc, cellText->c_str(), -1, &textRect" in dialog_source
    assert "DT_END_ELLIPSIS" not in dialog_source.split("void CEditWnd::PaintCSVTableBands", 1)[1].split(
        "LRESULT CALLBACK CEditWnd::CSVCellEditProc", 1)[0]
    assert "void CEditWnd::InvalidateCSVTableColumn(int subItem)" in dialog_source
    assert "expectedTitles.push_back(L\"列\" + std::to_wstring(index + 1))" in dialog_source
    assert "title = L\"列\" + std::to_wstring(index + 1)" in dialog_source
    populate_columns = dialog_source.split("void CEditWnd::PopulateCSVTableColumns", 1)[1].split(
        "void CEditWnd::AutoSizeCSVTableColumns", 1)[0]
    same_schema_path = populate_columns.rsplit("if (sameSchema) {", 1)[1].split(
        "ListView_SetItemCountEx(m_hwndCSVTable, 0", 1)[0]
    assert "InvalidateRect(m_hwndCSVTable" not in same_schema_path
    query_fast_path = dialog_source.split("void CEditWnd::ScheduleCSVTableQuery()", 1)[1].split(
        "try {\n\t\tif (!m_pCSVTableQueryService)", 1)[0]
    assert "ListView_RedrawItems(m_hwndCSVTable, changedSourceRow, changedSourceRow)" in query_fast_path
    assert "redrawSingleEditedRow" in query_fast_path
    click_handler = dialog_source.split("pnmh->code == NM_CLICK)", 1)[1].split(
        "pnmh->code == LVN_ITEMCHANGED", 1)[0]
    assert "InvalidateCSVTableColumn(previouslySelectedColumn)" in click_handler
    assert "InvalidateRect(m_hwndCSVTable, nullptr" not in click_handler
    assert "m_nCSVSelectedColumn = headerClick->iItem;" in dialog_source
    header_click = dialog_source.split("pnmh->code == HDN_ITEMCLICKW", 1)[1].split(
        "if (m_hwndCurlSyntaxErrorList", 1)[0]
    assert "ListView_SetItemState(m_hwndCSVTable, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);" in header_click
    assert "ScheduleCSVTableQuery();" not in header_click
    assert "m_nCSVSelectedColumn > 0" in dialog_source
    assert "bool CEditWnd::CopyCSVTableSelection()" in dialog_source
    assert "csvtable::SerializeField(value, L'\\t')" in dialog_source
    assert "m_nCSVCellAnchorRow" in dialog_source and "m_nCSVCellCurrentColumn" in dialog_source
    assert "cellSelectionBrush" in dialog_source and "COLOR_HIGHLIGHTTEXT" in dialog_source
    autosize = dialog_source.split("void CEditWnd::AutoSizeCSVTableColumns()", 1)[1].split(
        "void CEditWnd::ShowCSVOperationsDialog", 1)[0]
    assert "row < rowCount" in autosize and "sampleRows" not in autosize
    assert "value.size() - offset" in autosize and "GetTextExtentPoint32W" in autosize
    assert 'L"選択行の上に挿入"' in dialog_source and 'L"選択列の左に挿入"' in dialog_source
    assert "static_cast<int>(editRow), static_cast<int>(column + 1)" in dialog_source
    assert "focusedWindow == GetActiveView().GetHwnd()" in dialog_source
    assert "m_bSearchAll = TRUE" in dialog_source and "F_SEARCH_NEXT" in dialog_source
    assert "CSVTableSnapshot::CreatePatched" in (ROOT / "sakura_core/parse/CSVTableParseService.cpp").read_text(encoding="utf-8-sig")
    assert "ScheduleCSVTablePatchedSnapshot(patch, dataRow, dataColumn, value)" in dialog_source
    assert "m_strCSVOptimisticCellValue = std::move(value)" in dialog_source
    assert "m_nCSVOptimisticSourceRow" in dialog_source
    assert "PopulateCSVTableColumns(previousRowCount == m_csvTableModel->RowCount())" in dialog_source
    assert "if (sameSchema)" in dialog_source
    assert "LVS_EX_FULLROWSELECT" in dialog_source
    assert "ShowCSVTableContextMenu(screenPoint, activate->iItem, activate->iSubItem)" in dialog_source
    assert "CSVTableProc" in dialog_source
    csv_proc = dialog_source.split("LRESULT CALLBACK CEditWnd::CSVTableProc", 1)[1].split(
        "LRESULT CALLBACK CEditWnd::CSVCellEditProc", 1)[0]
    assert "LOWORD(wParam) & MK_CONTROL" in csv_proc
    assert ".m_pKeyNameArr[zoomIn ? MOUSEFUNCTION_WHEELUP : MOUSEFUNCTION_WHEELDOWN]" in csv_proc
    assert "m_nCSVZoomWheelDelta" in csv_proc
    assert "binding == F_SETFONTSIZEUP || binding == F_SETFONTSIZEDOWN" in csv_proc
    assert "IDT_CSV_FONT_SYNC" in csv_proc
    assert "void CEditWnd::UpdateCSVTableFont()" in dialog_source
    assert "RGB(230, 238, 247)" in dialog_source
    assert "!m_bCSVFastTableEditInProgress" in dialog_source
    assert "SetBkColor(dc, ::GetSysColor(COLOR_WINDOW))" in dialog_source
    menu_source = (ROOT / "sakura_core/env/CShareData_IO.cpp").read_text(encoding="utf-8-sig")
    assert "mainmenu.m_cMainMenuTbl[start].m_nFunc != F_CSV_TOPMENU" in menu_source
    assert "const int removeCount = end - start;" in menu_source
    toolbar_source = (ROOT / "sakura_core/window/CMainToolBar.cpp").read_text(encoding="utf-8-sig")
    assert 'labels.append(L"\\u2009フィルター")' in toolbar_source
    assert 'labels.append(L"CSV")' in toolbar_source
    assert toolbar_source.index('labels.append(L"\\u2009フィルター")') < toolbar_source.index('labels.append(L"CSV")')
    assert "buttons[5].idCommand = CSV_TABLE_BUTTON" in toolbar_source
    assert "SchedulePatchedFromSnapshot" in (ROOT / "sakura_core/parse/CSVTableParseService.cpp").read_text(encoding="utf-8-sig")
    assert "pcMenu->m_cMainMenuTbl[nIdxStr].m_nFunc == F_CSV_TOPMENU" in dialog_source
    assert "InitMenu_Function(hMenu, static_cast<EFunctionCode>(F_CSV_EDIT), LS(F_CSV_EDIT), L\"\")" in dialog_source
    with tempfile.TemporaryDirectory(prefix="sakura-csv-table-") as temp:
        (Path(temp) / "StdAfx.h").write_text("#pragma once\n", encoding="utf-8")
        source = Path(temp) / "main.cpp"
        executable = Path(temp) / "csv-table-test"
        source.write_text(r'''#include "parse/CSVTableModel.h"
#include <cassert>
#include <iostream>

static std::wstring Apply(const std::wstring& source, const csvtable::TextEditPatch& patch) {
  assert(patch.valid && patch.begin <= source.size() && patch.deleteLength <= source.size() - patch.begin);
  std::wstring result = source;
  result.replace(patch.begin, patch.deleteLength, patch.replacement);
  return result;
}

int main() {
  using namespace csvtable;
  const std::wstring text = L"id,name,qty\r\n10,\"A, one\",5\r\n2,B,12";
  auto snapshot = CSVTableSnapshot::Create(text, {}, 73);
  assert(snapshot && snapshot->DocumentVersion() == 73);
  CSVTableModel model(snapshot, true);
  assert(model.RowCount() == 2 && model.ColumnCount() == 3);
  assert(model.CellText(0, 1) == L"A, one");

  const std::wstring quotedText = L"id,value\r\n1,\"  keep  spaces, \"\"double\"\" and 'single'  \"";
  auto quotedSnapshot = CSVTableSnapshot::Create(quotedText);
  CSVTableModel quotedModel(quotedSnapshot, true);
  assert(quotedModel.CellText(0, 1) == L"  keep  spaces, \"double\" and 'single'  ");
  const std::wstring quotedRaw = L"\"  keep  spaces, \"\"double\"\" and 'single'  \"";
  assert(quotedModel.CellSourceText(0, 1) == quotedRaw);
  const auto unchangedRaw = quotedModel.PrepareCellSourceEdit(0, 1, quotedRaw);
  assert(unchangedRaw.valid && Apply(quotedText, unchangedRaw) == quotedText);
  const std::wstring editedRaw = L"\"  keep  spaces, \"\"double\"\" and 'single', revised  \"";
  const auto rawEdit = quotedModel.PrepareCellSourceEdit(0, 1, editedRaw);
  assert(rawEdit.valid && rawEdit.replacement == editedRaw);
  const auto rawEditedSnapshot = CSVTableSnapshot::Create(Apply(quotedText, rawEdit));
  CSVTableModel rawEditedModel(rawEditedSnapshot, true);
  assert(rawEditedModel.CellSourceText(0, 1) == editedRaw);
  assert(rawEditedModel.CellText(0, 1) == L"  keep  spaces, \"double\" and 'single', revised  ");
  assert(!quotedModel.PrepareCellSourceEdit(0, 1, L"unquoted, comma").valid);
  const auto spacedEdit = quotedModel.PrepareCellEdit(0, 1, L"  added spaces  ");
  const auto spacedText = Apply(quotedText, spacedEdit);
  assert(spacedText.find(L"\"  added spaces  \"") != std::wstring::npos);
  const auto spacedSnapshot = CSVTableSnapshot::Create(spacedText);
  CSVTableModel spacedModel(spacedSnapshot, true);
  assert(spacedModel.CellText(0, 1) == L"  added spaces  ");

  const auto shortRowSnapshot = CSVTableSnapshot::Create(L"a,b,c\r\nx");
  CSVTableModel shortRowModel(shortRowSnapshot, false);
  assert(shortRowModel.CellSourceText(1, 2).empty());
  const auto fillMissingCell = shortRowModel.PrepareCellSourceEdit(1, 2, L"\"\"");
  assert(fillMissingCell.valid && fillMissingCell.replacement == L",,\"\"");
  const auto filledSnapshot = CSVTableSnapshot::Create(Apply(std::wstring(shortRowSnapshot->Text()), fillMissingCell));
  CSVTableModel filledModel(filledSnapshot, false);
  assert(filledSnapshot->Text() == L"a,b,c\r\nx,,\"\"");
  assert(filledModel.CellSourceText(1, 2) == L"\"\"");
  assert(filledModel.CellText(1, 2).empty());
  const auto patchedFilledSnapshot = CSVTableSnapshot::CreatePatched(shortRowSnapshot, fillMissingCell, {}, 1);
  assert(patchedFilledSnapshot && patchedFilledSnapshot->Text() == filledSnapshot->Text());
  CSVTableModel patchedFilledModel(patchedFilledSnapshot, false);
  assert(patchedFilledModel.CellSourceText(1, 2) == L"\"\"");
  const auto typeIntoMissingCell = shortRowModel.PrepareCellSourceEdit(1, 2, L"new value");
  assert(typeIntoMissingCell.valid && Apply(std::wstring(shortRowSnapshot->Text()), typeIntoMissingCell) == L"a,b,c\r\nx,,new value");

  const auto blankCellSnapshot = CSVTableSnapshot::Create(L"name,value\r\nitem,");
  CSVTableModel blankCellModel(blankCellSnapshot, true);
  assert(blankCellModel.CellSourceText(0, 1).empty());
  const auto typeIntoBlank = blankCellModel.PrepareCellSourceEdit(0, 1, L" ");
  assert(typeIntoBlank.valid && Apply(std::wstring(blankCellSnapshot->Text()), typeIntoBlank) == L"name,value\r\nitem, ");
  const auto typeTextIntoBlank = blankCellModel.PrepareCellSourceEdit(0, 1, L"new value");
  assert(typeTextIntoBlank.valid && Apply(std::wstring(blankCellSnapshot->Text()), typeTextIntoBlank) == L"name,value\r\nitem,new value");
  const auto typedBlankSnapshot = CSVTableSnapshot::Create(
    Apply(std::wstring(blankCellSnapshot->Text()), typeTextIntoBlank));
  CSVTableModel typedBlankModel(typedBlankSnapshot, true);
  assert(typedBlankModel.CellText(0, 1) == L"new value");

  const auto edit = model.PrepareCellEdit(0, 1, L"A, one, revised");
  const auto edited = Apply(text, edit);
  const auto editedSnapshot = CSVTableSnapshot::Create(edited);
  CSVTableModel editedModel(editedSnapshot, true);
  assert(editedModel.CellText(0, 1) == L"A, one, revised");
  assert(edited.find(L"\r\n2,B,12") != std::wstring::npos);

  ParseOptions automatic;
  automatic.autoDetectDelimiter = true;
  auto automaticSource = CSVTableSnapshot::Create(text, automatic, 73);
  CSVTableModel automaticModel(automaticSource, true);
  auto multilinePatch = automaticModel.PrepareCellEdit(0, 1, L"first line\nsecond line");
  auto patchedSnapshot = CSVTableSnapshot::CreatePatched(automaticSource, multilinePatch, automatic, 74);
  assert(patchedSnapshot && patchedSnapshot->DocumentVersion() == 74);
  CSVTableModel patchedModel(patchedSnapshot, true);
  assert(patchedModel.RowCount() == 2 && patchedModel.CellText(0, 1) == L"first line\nsecond line");
  assert(patchedModel.FirstPhysicalLine(1) == automaticModel.FirstPhysicalLine(1) + 1);
  auto fullReparse = CSVTableSnapshot::Create(std::wstring(patchedSnapshot->Text()), automatic, 74);
  CSVTableModel fullModel(fullReparse, true);
  assert(fullReparse->Parsed().records.size() == patchedSnapshot->Parsed().records.size());
  assert(fullReparse->Parsed().fields.size() == patchedSnapshot->Parsed().fields.size());
  assert(fullModel.CellText(1, 2) == patchedModel.CellText(1, 2));

  const auto append = model.PrepareAppendRow({L"3", L"C", L"0"});
  const auto appended = Apply(text, append);
  const auto appendedSnapshot = CSVTableSnapshot::Create(appended);
  CSVTableModel appendedModel(appendedSnapshot, true);
  assert(appendedModel.RowCount() == 3 && appendedModel.CellText(2, 0) == L"3");

  const auto insertBeforeSecond = model.PrepareInsertRow(1);
  const auto insertedRowText = Apply(text, insertBeforeSecond);
  const auto insertedRowSnapshot = CSVTableSnapshot::Create(insertedRowText);
  CSVTableModel insertedRowModel(insertedRowSnapshot, true);
  assert(insertedRowModel.RowCount() == 3);
  assert(insertedRowModel.CellText(0, 0) == L"10");
  assert(insertedRowModel.CellText(1, 0).empty() && insertedRowModel.CellText(1, 1).empty());
  assert(insertedRowModel.CellText(2, 0) == L"2");

  const auto insertBeforeFirst = model.PrepareInsertRow(0, {L"5", L"before", L"7"});
  const auto insertedFirstText = Apply(text, insertBeforeFirst);
  const auto insertedFirstSnapshot = CSVTableSnapshot::Create(insertedFirstText);
  CSVTableModel insertedFirstModel(insertedFirstSnapshot, true);
  assert(insertedFirstModel.CellText(0, 0) == L"5");
  assert(insertedFirstModel.CellText(1, 0) == L"10");

  const auto insertColumn = model.PrepareInsertColumn(1);
  assert(insertColumn.size() == 3);
  std::wstring insertedColumnText = text;
  for (const auto& patch : insertColumn) insertedColumnText = Apply(insertedColumnText, patch);
  const auto insertedColumnSnapshot = CSVTableSnapshot::Create(insertedColumnText);
  CSVTableModel insertedColumnModel(insertedColumnSnapshot, true);
  assert(insertedColumnModel.ColumnCount() == 4);
  assert(insertedColumnModel.ColumnTitle(1).empty());
  assert(insertedColumnModel.CellText(0, 0) == L"10");
  assert(insertedColumnModel.CellText(0, 1).empty());
  assert(insertedColumnModel.CellText(0, 2) == L"A, one");
  assert(insertedColumnModel.CellText(1, 3) == L"12");

  const auto insertAtStart = model.PrepareInsertColumn(0);
  std::wstring insertedFirstColumnText = text;
  for (const auto& patch : insertAtStart) insertedFirstColumnText = Apply(insertedFirstColumnText, patch);
  const auto insertedFirstColumnSnapshot = CSVTableSnapshot::Create(insertedFirstColumnText);
  CSVTableModel insertedFirstColumnModel(insertedFirstColumnSnapshot, true);
  assert(insertedFirstColumnModel.CellText(0, 0).empty());
  assert(insertedFirstColumnModel.CellText(0, 1) == L"10");

  const auto removedColumn = model.PrepareDeleteColumn(1);
  assert(removedColumn.size() == 3);
  std::wstring withoutColumn = text;
  for (const auto& patch : removedColumn) withoutColumn = Apply(withoutColumn, patch);
  const auto compactSnapshot = CSVTableSnapshot::Create(withoutColumn);
  CSVTableModel compactModel(compactSnapshot, true);
  assert(compactModel.ColumnCount() == 2);
  assert(compactModel.CellText(0, 1) == L"5" && compactModel.CellText(1, 1) == L"12");

  const auto natural = model.BuildViewOrder({}, FilterLogic::And, {{0, SortKind::Natural, false}});
  assert(!natural.identity && natural.rows.size() == 2 && natural.rows[0] == 1 && natural.rows[1] == 0);
  const auto numericFilter = model.BuildViewOrder({{2, FilterOperator::NumberGreater, L"5"}},
    FilterLogic::And, {});
  assert(numericFilter.rows.size() == 1 && numericFilter.rows[0] == 1);
  const auto invalidRegex = model.BuildViewOrder({{1, FilterOperator::Regex, L"["}}, FilterLogic::And, {});
  assert(invalidRegex.invalidFilter == 0);

  int checks = 0;
  const auto cancelled = model.BuildViewOrder({{1, FilterOperator::Contains, L"A"}}, FilterLogic::And, {},
    [&checks] { return ++checks > 0; });
  assert(cancelled.cancelled && cancelled.rows.empty());
  std::cout << "production CSV parser, positional row/column edits, source preservation, sorting and filters passed\n";
}
''', encoding="utf-8")
        subprocess.run([
            "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=undefined", "-I", temp, "-I", str(ROOT / "sakura_core"),
            str(ROOT / "sakura_core/parse/CSVParser.cpp"),
            str(ROOT / "sakura_core/parse/CSVTableModel.cpp"), str(source),
            "-o", str(executable),
        ], check=True)
        subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    main()
