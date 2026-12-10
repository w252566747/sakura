#!/usr/bin/env python3
"""Compile enhancement feature settings and verify Win32 wiring."""
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def check_toolbar_wiring() -> None:
    toolbar = (ROOT / "sakura_core/window/CMainToolBar.cpp").read_text(encoding="utf-8-sig")
    settings_io = (ROOT / "sakura_core/env/CShareData_IO.cpp").read_text(encoding="utf-8-sig")
    returned_menu_calls = re.findall(r"::TrackPopupMenu\(menu, ([^,]+)", toolbar)
    assert returned_menu_calls
    assert all("TPM_RETURNCMD" in flags and "TPM_NONOTIFY" in flags for flags in returned_menu_calls)
    resource_ids = (ROOT / "src/main/resources/sakura_rc.h").read_text(encoding="utf-8-sig")
    assert "TOOLBAR_MENU_CURL_SYNTAX = 0xE601" in toolbar
    assert "IDC_REALTIME_FILTER_RUN          0x7CF1" in resource_ids
    assert "IDC_REALTIME_FILTER_MARK         0x7CF2" in resource_ids
    assert "ShowEnhancementToolbarMenu(point)" in toolbar
    assert "TB_HIDEBUTTON" in toolbar
    assert "header->code != NM_CUSTOMDRAW" in toolbar
    assert "HandleEnhancementToolbarNotify(header, &customDrawResult)" in toolbar
    assert "DrawEnhancementToolbarText" not in toolbar
    assert "self->DrawEnhancementToolbarText();" not in toolbar
    assert "customDraw->nmcd.dwItemSpec < static_cast<UINT_PTR>(buttonCount)" in toolbar
    assert "DrawEnhancementToolbarTextButtons" not in toolbar
    assert "*result = CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;" in toolbar
    assert "void DrawNativeDisabledEnhancementLabel(HWND toolbar" in toolbar
    assert "customDraw->nmcd.dwDrawStage == CDDS_POSTPAINT" in toolbar
    assert "WS_CHILD | WS_CLIPSIBLINGS | TBSTYLE_LIST | TBSTYLE_TOOLTIPS" in toolbar
    for label in ("構文チェック", "括弧色", "折りたたみ", "フィルター"):
        assert f'L"\\u2009{label}"' in toolbar
    assert "TB_GETPADDING" in toolbar and "currentHorizontalPadding / 2" in toolbar
    assert "GetToolbarTextColor()" in toolbar
    assert "DrawCenteredTextEnhancementButtons" not in toolbar
    assert "void DrawCenteredEnhancementToolbarLabels(HWND toolbar)" not in toolbar
    assert "DrawCenteredEnhancementToolbarLabels(hWnd);" not in toolbar
    assert "DrawCenteredTextEnhancementButtons(hWnd);" not in toolbar
    notify_draw = toolbar.split("bool CMainToolBar::HandleEnhancementToolbarNotify", 1)[1].split(
        "CMainToolBar::CMainToolBar", 1)[0]
    assert "DrawNativeDisabledEnhancementLabel(m_hwndEnhancementToolBar, customDraw, command);" in notify_draw
    assert "DrawCustomEnhancementButton(m_hwndEnhancementToolBar, &buttonDraw);" in notify_draw
    assert "*result = CDRF_SKIPDEFAULT;" in notify_draw
    assert "DrawCustomEnhancementButton(HWND toolbar, NMTBCUSTOMDRAW* customDraw)" in toolbar
    assert "centeredTextOnly" not in toolbar
    assert "DrawTextW(customDraw->nmcd.hdc" in toolbar
    assert "AddEnhancementButtonCenteringPadding" not in toolbar

    assert "AUTOMATIC_HIGHLIGHT_COLOR" in toolbar
    marker_header = (ROOT / "sakura_core/view/colors/CWordMarker.h").read_text(encoding="utf-8-sig")
    assert "AUTOMATIC_HIGHLIGHT_COLOR = 0x00FFE0BFu" in marker_header
    marker_color_handler = toolbar.split("void CMainToolBar::HandleMarkerColorChange(UINT controlId)", 1)[1].split(
        "void CMainToolBar::HandleMarkerControl(UINT controlId)", 1
    )[0]
    assert "markers.NextColor({}, unavailable, currentColor, markerIndex)" in marker_color_handler
    assert "ChooseColorW" not in marker_color_handler
    marker_colors = (ROOT / "sakura_core/view/colors/CWordMarker.cpp").read_text(encoding="utf-8-sig")
    next_color = marker_colors.split("unsigned CWordMarker::NextColor", 1)[1].split("void CWordMarker::ClearFixed", 1)[0]
    assert "size_t colorStart = 0" in next_color
    assert "(colorStart + offset) % std::size(customColors)" in next_color
    assert "isBlocked(color, EncodeCustomColor(color))" in next_color
    assert "return 0;" in next_color
    assert "COLORREF color = 0;" in marker_color_handler
    assert "if (nextColor != 0) markers.SetColor(markerIndex, nextColor);" in marker_color_handler
    right_click_handler = toolbar.split("case WM_RBUTTONDOWN:", 1)[1].split(
        "case WM_RBUTTONUP:", 1
    )[0]
    assert "TB_BUTTONCOUNT" in right_click_handler
    assert "TB_GETITEMRECT" in right_click_handler
    assert "PtInRect(&buttonRect, point)" in right_click_handler
    assert "HandleMarkerColorChange(hitCommand)" in right_click_handler
    assert "TB_HITTEST" not in right_click_handler
    layout_handler = toolbar.split("void CMainToolBar::LayoutMarkerControls()", 1)[1].split(
        "void CMainToolBar::HandleMarkerColorChange", 1
    )[0]
    assert "const bool toolbarNeedsShow" in layout_handler
    assert "toolbarNeedsShow ? HWND_TOP : nullptr" in layout_handler
    assert "toolbarNeedsShow ? SWP_SHOWWINDOW : SWP_NOZORDER" in layout_handler
    assert "toolbarGeometryChanged" in layout_handler
    enhancement_create = toolbar.split("void CMainToolBar::RefreshCurlSyntaxControl()", 1)[1].split(
        "void CMainToolBar::LoadEnhancementToolbarSettings()", 1
    )[0]
    toolbar_style = enhancement_create.split("const DWORD style =", 1)[1].split(
        "m_hwndEnhancementToolBar = ::CreateWindowExW", 1
    )[0]
    assert "WS_CHILD | WS_CLIPSIBLINGS | TBSTYLE_LIST | TBSTYLE_TOOLTIPS" in toolbar_style
    assert "TBSTYLE_LIST" in toolbar_style
    assert "WS_VISIBLE" not in toolbar_style
    text_button_styles = enhancement_create.split("buttons[1].fsStyle =", 1)[1].split("buttons[5].iBitmap", 1)[0]
    assert "BTNS_OWNERDRAW" not in text_button_styles
    assert "BTNS_SHOWTEXT" in text_button_styles
    assert "buttons[1].iString = stringBase;" in text_button_styles
    assert "buttons[2].iString = stringBase + 1;" in text_button_styles
    assert "buttons[3].iString = stringBase + 2;" in text_button_styles
    assert "buttons[4].iString = stringBase + 3;" in text_button_styles
    assert "setTextButtonWidth" not in enhancement_create
    assert "buttons[4].fsStyle = BTNS_CHECK | BTNS_AUTOSIZE | BTNS_SHOWTEXT;" in toolbar
    assert "TB_CHECKBUTTON, REALTIME_FILTER_BUTTON" in toolbar
    for command in ("CODEFOLD_BUTTON", "CURL_SYNTAX_BUTTON", "RAINBOW_BRACKET_BUTTON",
                    "REALTIME_FILTER_BUTTON"):
        assert f"TB_PRESSBUTTON, {command}" in toolbar
    custom_marker_draw = toolbar.split("void DrawCustomEnhancementButton", 1)[1].split(
        "void DrawNativeDisabledEnhancementLabel", 1
    )[0]
    assert "OffsetRect(&textRect, DpiScaleX(1), DpiScaleY(1))" not in custom_marker_draw
    assert "OffsetRect(&buttonRect, DpiScaleX(1), DpiScaleY(1))" not in toolbar
    marker_menu = (ROOT / "sakura_core/view/CEditView.cpp").read_text(encoding="utf-8-sig")
    assert 'L"色を選択..."' in marker_menu
    marker_commands = (ROOT / "sakura_core/cmd/CViewCommander_CustMenu.cpp").read_text(encoding="utf-8-sig")
    assert "IDM_WORDMARKER_PICK_COLOR_BASE" in marker_commands
    assert "EncodeCustomColor(chooser.rgbResult)" in marker_commands
    automatic_colors = (ROOT / "sakura_core/view/colors/CColor_Found.cpp").read_text(encoding="utf-8-sig")
    assert "AUTOMATIC_HIGHLIGHT_COLOR" in automatic_colors

    edit_view = (ROOT / "sakura_core/view/CEditView.cpp").read_text(encoding="utf-8-sig")
    marker_menu_validation = edit_view.split("int cMenuItems = ::GetMenuItemCount( hMenu );", 1)[1].split(
        "POINT\t\tpo;", 1
    )[0]
    assert "IDM_WORDMARKER_TOGGLE" in marker_menu_validation
    assert "IDM_WORDMARKER_CLEAR" in marker_menu_validation
    assert "IDM_WORDMARKER_REMOVE_BASE" in marker_menu_validation
    assert "IDM_WORDMARKER_COLOR_BASE" in marker_menu_validation
    assert "continue;" in marker_menu_validation
    assert 'L"マーカー"' in edit_view
    assert 'L"選択語を固定マーカーに追加"' in edit_view
    draw_filter = toolbar.split("bool IsCustomDrawEnhancementButton(UINT command)", 1)[1].split("\n}", 1)[0]
    for command in ("WORDMARKER_BUTTON_BASE",):
        assert command in draw_filter
    for command in ("CURL_SYNTAX_BUTTON", "RAINBOW_BRACKET_BUTTON", "CODEFOLD_BUTTON",
                    "REALTIME_FILTER_BUTTON"):
        assert command not in draw_filter
    assert "WORDMARKER_PREVIOUS_BUTTON" not in draw_filter
    assert "WORDMARKER_NEXT_BUTTON" not in draw_filter
    assert "WORDMARKER_OVERFLOW_BUTTON" in draw_filter
    for group in ("CurlSyntax", "RainbowBracket", "MarkerNavigation", "MarkerNavigationButtons",
                  "RealtimeFilter", "CodeFolding", "CSVTable"):
        assert f"enhancementtoolbar::Group::{group}" in toolbar
    assert "buttons[3].idCommand = CODEFOLD_BUTTON" in toolbar
    assert "buttons[3].fsStyle = BTNS_CHECK | BTNS_AUTOSIZE | BTNS_SHOWTEXT;" in toolbar
    assert "buttons[4].idCommand = REALTIME_FILTER_BUTTON" in toolbar
    assert "buttons[7].idCommand = WORDMARKER_PREVIOUS_BUTTON" in toolbar
    assert toolbar.index('labels.append(L"\\u2009折りたたみ")') < toolbar.index('labels.append(L"\\u2009フィルター")')
    assert toolbar.index('labels.append(L"\\u2009フィルター")') < toolbar.index('labels.append(L"前へ")')
    assert toolbar.index('labels.append(L"\\u2009フィルター")') < toolbar.index('labels.append(L"CSV")') < toolbar.index('labels.append(L"前へ")')
    assert "buttons[5].idCommand = CSV_TABLE_BUTTON" in toolbar
    assert "MULTICURSOR_BUTTON" not in toolbar
    assert "ShowMultiCursorMenu" not in toolbar
    commander = (ROOT / "sakura_core/cmd/CViewCommander.cpp").read_text(encoding="utf-8-sig")
    for command in (
        "F_MULTICURSOR_SELECT_NEXT", "F_MULTICURSOR_SELECT_ALL",
        "F_MULTICURSOR_ADD_UP", "F_MULTICURSOR_ADD_DOWN",
        "F_MULTICURSOR_REMOVE_LAST", "F_MULTICURSOR_CLEAR",
    ):
        assert f"case {command}:" in commander
    assert "enhancementtoolbar::Group::MultiCursor" in (ROOT / "sakura_core/prop/CPropCommon.cpp").read_text(encoding="utf-8-sig")
    assert "CODEFOLD_BUTTON = 0x7CF5" in toolbar
    assert "command == CODEFOLD_BUTTON && fromEnhancementToolbar" in toolbar

    edit_window = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
    csv_check = edit_window.split("void CEditWnd::RunCSVCheck()", 1)[1].split(
        "void CEditWnd::AcceptCSVValidationResult()", 1
    )[0]
    assert "if (m_bCSVValidationListActive && m_bCurlSyntaxErrorListVisible)" in csv_check
    assert "m_bCSVValidationListActive && m_bCurlSyntaxErrorListVisible && !m_bCSVValidationStale" not in csv_check
    csv_edit_menu = edit_window.split("void CEditWnd::ShowCSVTableContextMenu", 1)[1].split(
        "void CEditWnd::ShowCSVTableEditMenu()", 1
    )[0]
    for label in ("選択行の上に行を挿入", "選択行の下に行を挿入", "末尾に行を追加",
                  "選択列の左に列を挿入", "選択列の右に列を挿入", "末尾に列を追加"):
        assert label in csv_edit_menu
    for label in ("テーブル", "表示設定", "形式チェック", "フィルター", "並べ替え", "行・列編集"):
        assert f'L"{label}"' in edit_window
    for operation in ("CSV_OP_FILTER_APPLY", "CSV_OP_FILTER_CLEAR_COLUMN", "CSV_OP_FILTER_CLEAR_ALL",
                      "CSV_OP_SORT_APPLY", "CSV_OP_SORT_REMOVE", "CSV_OP_SORT_CLEAR_ALL",
                      "CSV_OP_INSERT_ROW_ABOVE", "CSV_OP_INSERT_COLUMN_LEFT"):
        assert operation in edit_window
    assert "WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN" in edit_window
    assert "WM_CLOSE" in edit_window and "SW_HIDE" in edit_window
    assert "ShowCSVOperationsDialog(bool focusDelimiterSettings)" in edit_window
    assert "if (fromCSVMenu) self->m_pOwner->ShowCSVOperationsDialog()" in toolbar
    assert "self->m_pOwner->ShowCSVOperationsDialog(true)" in toolbar
    assert "const int removeCount = end - start;" in settings_io
    assert "mainmenu.m_cMainMenuTbl[start].m_nFunc != F_CSV_TOPMENU" in settings_io
    assert "CSV_TABLE_BUTTON" in toolbar
    rc_text = (ROOT / "sakura_core/sakura_rc.rc").read_text(encoding="utf-16")
    assert 'F_CSV_EDIT               "CSV 操作..."' in rc_text
    fold_click = toolbar.split("if (command == CODEFOLD_BUTTON && fromEnhancementToolbar)", 1)[1].split(
        "if (command == CURL_SYNTAX_BUTTON)", 1)[0]
    assert "m_pOwner->OnCommand(HIWORD(wParam), command" not in fold_click
    assert "document->OnChangeSetting()" in fold_click
    assert "ResetCodeFolds()" not in fold_click
    assert "return 0;" in fold_click
    assert "enhancementtoolbar::SetEnabledMask(enableFoldFeature" in toolbar
    assert "TB_ENABLEBUTTON, CODEFOLD_BUTTON, document != nullptr" in toolbar
    assert "TB_CHECKBUTTON, CODEFOLD_BUTTON" in toolbar
    assert "FindCodeFoldContainingLine(caretLine)" not in fold_click
    assert "m_bLayingOutMarkerControls" in toolbar
    assert "if (m_bLayingOutMarkerControls) return;" in toolbar
    assert "desiredSpacerWidth != sepWidth" in toolbar
    visibility_layout = toolbar.split("void CMainToolBar::UpdateMarkerVisibility()", 1)[1].split(
        "void CMainToolBar::LayoutMarkerControls()", 1)[0]
    marker_layout = toolbar.split("void CMainToolBar::LayoutMarkerControls()", 1)[1].split(
        "void CMainToolBar::HandleMarkerColorChange", 1)[0]
    assert "TB_AUTOSIZE" not in visibility_layout
    assert "TB_AUTOSIZE" not in marker_layout
    assert "button.idCommand != WORDMARKER_SPACER_BUTTON" in visibility_layout
    assert "currentToolbar.left != leftLimit || currentToolbar.top != y" in marker_layout
    assert "TOOLBAR_MENU_CURL_SYNTAX = 0xE601" in toolbar
    assert "TOOLBAR_MENU_CODEFOLD = 0xE605" in toolbar
    assert "TOOLBAR_MENU_FILTER = 0x7CF4" not in toolbar
    assert "void CMainToolBar::ShowEnhancementToolbarMenu" in toolbar
    menu_layout = toolbar.split("void CMainToolBar::ShowEnhancementToolbarMenu", 1)[1].split(
        "void CMainToolBar::ApplyEnhancementToolbarVisibility", 1)[0]
    assert menu_layout.count("LayoutMarkerControls();") == 0
    assert "PostMessageW(m_pOwner->GetHwnd(), WM_APP_ENHANCEMENT_TOOLBAR_VISIBILITY_CHANGED" in menu_layout
    assert "case WM_APP_ENHANCEMENT_TOOLBAR_VISIBILITY_CHANGED:" in toolbar
    visibility_handler = toolbar.split("case WM_APP_ENHANCEMENT_TOOLBAR_VISIBILITY_CHANGED:", 1)[1].split(
        "case WM_RBUTTONDOWN:", 1)[0]
    assert "ApplyEnhancementToolbarVisibility(group, lParam == TRUE)" in visibility_handler
    assert "RefreshCurlSyntaxControl" not in visibility_handler
    visibility_apply = toolbar.split("void CMainToolBar::ApplyEnhancementToolbarVisibility", 1)[1].split(
        "void CMainToolBar::ShowCSVOptionsMenu", 1)[0]
    assert "enhancementtoolbar::SetVisible(group, visible)" in visibility_apply
    marker_visibility = visibility_apply.rsplit(
        "case enhancementtoolbar::Group::MarkerNavigationButtons:", 1)[1].split("break;", 1)[0]
    assert "setButtonVisibility(WORDMARKER_PREVIOUS_BUTTON)" in marker_visibility
    assert "setButtonVisibility(WORDMARKER_NEXT_BUTTON)" in marker_visibility
    assert "LayoutMarkerControls();" in visibility_apply
    assert "command >= TOOLBAR_MENU_CURL_SYNTAX && command <= TOOLBAR_MENU_CSV_TABLE) return 0L" in toolbar
    menu_labels = ['L"構文チェックを表示"', 'L"括弧色を表示"', 'L"折りたたみを表示"',
                   'L"フィルターを表示"', 'L"CSVを表示"', 'L"前へ／次へを表示"', 'L"Markerを表示"']
    menu_positions = [menu_layout.index(label) for label in menu_labels]
    assert menu_positions == sorted(menu_positions)
    assert "Group::MarkerNavigationButtons" in menu_layout
    assert "Group::MarkerNavigation" in menu_layout
    assert menu_layout.count("AppendMenuW(menu, MF_SEPARATOR") == 2
    assert "clientPoint.x, clientPoint.y, 0, m_hwndEnhancementToolBar, nullptr" in toolbar
    edit_window = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
    assert "LOWORD(wParam) >= 0xE601 && LOWORD(wParam) <= 0xE607) return 0L" in edit_window
    assert 'L"EnhancementToolbar", L"VisibilityMask"' in settings_io
    assert 'L"EnhancementToolbar", L"MarkerNavigationVisibilityVersion"' in settings_io
    assert "NeedsMarkerNavigationVisibilityMigration" in settings_io
    assert 'L"EnhancementToolbar", L"CSVTableVisibilityVersion"' in settings_io
    assert "NeedsCSVTableVisibilityMigration(csvTableVisibilityVersion)" in settings_io
    assert "enhancementtoolbar::SetVisibilityMask" in settings_io
    assert "enhancementtoolbar::GetVisibilityMask" in settings_io
    assert "CShareData_IO::SaveShareData();" not in toolbar
    assert "MYWM_SAVE_ENHANCEMENT_SETTINGS" in toolbar
    assert "LoadEnhancementToolbarSettings();" in toolbar
    tray = (ROOT / "sakura_core/_main/CControlTray.cpp").read_text(encoding="utf-8-sig")
    assert "case MYWM_GET_ENHANCEMENT_TOOLBAR_VISIBILITY:" in tray
    assert "case MYWM_GET_ENHANCEMENT_FEATURES_ENABLED:" in tray
    save_settings = tray.split("case MYWM_SAVE_ENHANCEMENT_SETTINGS:", 1)[1].split(
        "case WM_MENUCHAR:", 1)[0]
    assert "enhancementtoolbar::SetVisibilityMask" in save_settings
    assert "enhancementtoolbar::SetEnabledMask" in save_settings
    assert "CShareData_IO::SaveShareData();" in save_settings


def check_runtime_feature_wiring() -> None:
    settings = (ROOT / "sakura_core/window/EnhancementToolbarSettings.h").read_text(encoding="utf-8-sig")
    edit_window = (ROOT / "sakura_core/window/CEditWnd.cpp").read_text(encoding="utf-8-sig")
    settings_io = (ROOT / "sakura_core/env/CShareData_IO.cpp").read_text(encoding="utf-8-sig")
    layout = (ROOT / "sakura_core/doc/layout/CLayoutMgr.cpp").read_text(encoding="utf-8-sig")
    rainbow_layout = (ROOT / "sakura_core/doc/layout/CLayoutMgr_DoLayout.cpp").read_text(encoding="utf-8-sig")
    view_scroll = (ROOT / "sakura_core/view/CEditView_Scroll.cpp").read_text(encoding="utf-8-sig")
    commander = (ROOT / "sakura_core/cmd/CViewCommander_Edit.cpp").read_text(encoding="utf-8-sig")
    syntax_service = (ROOT / "sakura_core/curl/CurlSyntaxCheckService.cpp").read_text(encoding="utf-8-sig")
    assert "DEFAULT_ENABLED_MASK = KNOWN_ENABLED_MASK &" in settings
    assert "~static_cast<std::uint32_t>(Group::CodeFolding)" in settings
    assert 'L"EnhancementFeatures", L"EnabledMask"' in settings_io and "SetFeatureEnabled" in settings_io
    assert 'L"EnhancementFeatures", L"DefaultsVersion"' in settings_io
    assert "NeedsCodeFoldingDefaultMigration(enhancementFeatureDefaultsVersion)" in settings_io
    assert "NeedsRainbowBracketDefaultMigration(enhancementFeatureDefaultsVersion)" in settings_io
    assert "type.m_ColorInfoArr[COLORIDX_RAINBOW_BRACKET_ENABLE].m_bDisp = false" in settings_io
    assert "if (enhancementtoolbar::NeedsCodeFoldingDefaultMigration(enhancementFeatureDefaultsVersion))" in settings_io
    assert 'cProfile.SetProfileData(L"EnhancementFeatures", L"DefaultsVersion"' in settings_io
    assert "HandleEnhancementToolbarNotify(pnmh, &toolbarNotifyResult)" in edit_window
    assert "RefreshCurlSyntaxRealtime" in edit_window and "RefreshScrollBarMarkerFeature" in edit_window
    assert "ToggleRealtimeFilter();" in edit_window and "ToggleCSVTableMode();" in edit_window
    assert "enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CSVTable)" in edit_window
    assert "ResetCodeFolds();" not in edit_window
    assert "Group::CodeFolding" in layout
    fold_support = layout.split("bool CLayoutMgr::IsCodeFoldSupported() const", 1)[1].split("\nbool CLayoutMgr::EnsureCodeFoldRegions()", 1)[0]
    assert "m_pTypeConfig != nullptr" in fold_support and "m_pcDocLineMgr != nullptr" in fold_support
    assert "m_szTypeName" not in fold_support and "m_szTypeExts" not in fold_support
    assert "Group::RainbowBracket" in rainbow_layout and "Group::MarkerNavigation" in view_scroll
    assert "Group::MultiCursor" in commander and "ClearExtraCursors" in edit_window
    assert "IsRealtimePreferenceEnabled" in syntax_service and "SetFeatureEnabled" in syntax_service
    assert "GetScrollBarMarkerConfiguredVisibility" in settings_io


def check_common_settings_page() -> None:
    common = (ROOT / "sakura_core/prop/CPropCommon.cpp").read_text(encoding="utf-8-sig")
    header = (ROOT / "sakura_core/prop/CPropCommon.h").read_text(encoding="utf-8-sig")
    resources = (ROOT / "sakura_core/sakura_rc.rc").read_text(encoding="utf-16")
    resource_ids = (ROOT / "src/main/resources/sakura_rc.h").read_text(encoding="utf-8-sig")
    assert "CPropEnhancement::DlgProc_page" in common
    assert "enhancementtoolbar::SetVisibilityMask(m_uEnhancementToolbarVisibilityMask);" in common
    assert "m_uEnhancementToolbarVisibilityMask = enhancementtoolbar::GetVisibilityMask();" in common
    assert "header->code == PSN_KILLACTIVE" in common and "DWLP_MSGRESULT, FALSE" in common
    get_data = common.split("int CPropEnhancement::GetData", 1)[1].split("\n}", 1)[0]
    assert "m_uEnhancementToolbarVisibilityMask = mask;" in get_data
    assert "Group::MarkerNavigationButtons" in get_data
    assert "m_uEnhancementFeatureEnabledMask = mask;" in get_data
    assert "SetVisibilityMask" not in get_data
    assert "class CPropEnhancement final" in header
    assert "IDD_PROP_EXTENSION DIALOGEX" in resources
    assert "STR_PROPCOMMON_EXTENSION" in resources
    assert "#define IDD_PROP_EXTENSION" in resource_ids
    assert "IDC_CHECK_EXT_TOOLBAR_MULTICURSOR" not in resources
    toolbar_controls = ("CURL", "RAINBOW", "MARKER", "FILTER", "FOLD")
    for control in toolbar_controls:
        control_id = f"IDC_CHECK_EXT_TOOLBAR_{control}"
        assert control_id in common and control_id in resources and control_id in resource_ids
    definitions = {
        name: int(value)
        for name, value in re.findall(r"^#define\s+(\w+)\s+(\d+)\s*$", resource_ids, re.M)
    }
    controls = [f"IDC_CHECK_EXT_TOOLBAR_{name}" for name in toolbar_controls]
    control_values = [definitions[name] for name in controls]
    assert control_values == [1749, 1750, 1751, 1752, 1754]
    assert len(set(control_values)) == len(control_values)
    feature_controls = [f"IDC_CHECK_EXT_FEATURE_{name}" for name in (
        "CURL", "RAINBOW", "MARKER", "FILTER", "CSV", "FOLD", "MULTICURSOR"
    )]
    feature_values = [definitions[name] for name in feature_controls]
    assert feature_values == list(range(1756, 1763))
    assert len(set(control_values + feature_values)) == 12
    for name in feature_controls:
        assert name in common and name in resources
    assert definitions["_APS_NEXT_CONTROL_VALUE"] == 1763
    settings_io = (ROOT / "sakura_core/env/CShareData_IO.cpp").read_text(encoding="utf-8-sig")
    assert 'L"EnhancementFeatures", L"EnabledMask"' in settings_io
    assert "enhancementtoolbar::SetEnabledMask" in settings_io
    assert "enhancementtoolbar::GetEnabledMask" in settings_io


def main() -> None:
    check_toolbar_wiring()
    check_common_settings_page()
    check_runtime_feature_wiring()
    with tempfile.TemporaryDirectory(prefix="sakura-enhancement-toolbar-") as temp:
        source = Path(temp) / "main.cpp"
        executable = Path(temp) / "toolbar-settings-test"
        source.write_text(r'''#include "window/EnhancementToolbarSettings.h"
#include <cassert>
#include <iostream>
int main() {
  using enhancementtoolbar::Group;
  assert(enhancementtoolbar::GetVisibilityMask() == enhancementtoolbar::DEFAULT_VISIBILITY_MASK);
  assert(enhancementtoolbar::IsVisible(Group::CurlSyntax));
  assert(enhancementtoolbar::GetEnabledMask() == enhancementtoolbar::DEFAULT_ENABLED_MASK);
  assert(enhancementtoolbar::IsEnabled(Group::CSVTable));
  assert(enhancementtoolbar::IsEnabled(Group::RainbowBracket));
  assert(!enhancementtoolbar::IsEnabled(Group::CodeFolding));
  assert(enhancementtoolbar::NeedsCodeFoldingDefaultMigration(1));
  assert(enhancementtoolbar::NeedsCodeFoldingDefaultMigration(3));
  assert(!enhancementtoolbar::NeedsCodeFoldingDefaultMigration(4));
  assert(enhancementtoolbar::NeedsRainbowBracketDefaultMigration(2));
  assert(enhancementtoolbar::NeedsRainbowBracketDefaultMigration(3));
  assert(enhancementtoolbar::NeedsRainbowBracketDefaultMigration(4));
  assert(!enhancementtoolbar::NeedsRainbowBracketDefaultMigration(5));
  assert(enhancementtoolbar::NeedsMarkerNavigationVisibilityMigration(0));
  assert(!enhancementtoolbar::NeedsMarkerNavigationVisibilityMigration(1));
  assert(enhancementtoolbar::NeedsCSVTableVisibilityMigration(0));
  assert(!enhancementtoolbar::NeedsCSVTableVisibilityMigration(1));
  assert(enhancementtoolbar::DEFAULTS_VERSION == 5);
  enhancementtoolbar::SetEnabledMask(0u);
  assert(!enhancementtoolbar::IsEnabled(Group::CSVTable));
  enhancementtoolbar::SetEnabledMask(0xffffffffu);
  assert(enhancementtoolbar::GetEnabledMask() == enhancementtoolbar::KNOWN_ENABLED_MASK);
  enhancementtoolbar::SetEnabledMask(0u);
  assert(!enhancementtoolbar::IsEnabled(Group::CodeFolding));
  enhancementtoolbar::SetVisible(Group::RealtimeFilter, false);
  assert(!enhancementtoolbar::IsVisible(Group::RealtimeFilter));
  assert(enhancementtoolbar::GetVisibilityMask() == 0xF7u);
  enhancementtoolbar::SetVisible(Group::MarkerNavigationButtons, false);
  assert(!enhancementtoolbar::IsVisible(Group::MarkerNavigationButtons));
  assert(enhancementtoolbar::IsVisible(Group::MarkerNavigation));
  enhancementtoolbar::SetVisibilityMask(0xffffffffu);
  assert(enhancementtoolbar::GetVisibilityMask() == enhancementtoolbar::KNOWN_VISIBILITY_MASK);
  enhancementtoolbar::SetVisibilityMask(0u);
  assert(enhancementtoolbar::GetVisibilityMask() == 0u);
  enhancementtoolbar::SetVisible(Group::CSVTable, true);
  assert(enhancementtoolbar::IsVisible(Group::CSVTable));
  std::cout << "enhancement toolbar and runtime feature settings boundaries passed\n";
}
''', encoding="utf-8")
        subprocess.run([
            "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=undefined", "-I", str(ROOT / "sakura_core"),
            str(source), "-o", str(executable),
        ], check=True)
        subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    main()
