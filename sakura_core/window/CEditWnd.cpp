/*!	@file
	@brief 編集ウィンドウ（外枠）管理クラス

	@author Norio Nakatani
*/
/*
	Copyright (C) 1998-2001, Norio Nakatani
	Copyright (C) 2000-2001, genta, jepro, ao
	Copyright (C) 2001, MIK, Stonee, Misaka, hor, YAZAKI
	Copyright (C) 2002, YAZAKI, genta, hor, aroka, minfu, 鬼, MIK, ai
	Copyright (C) 2003, genta, MIK, Moca, wmlhq, ryoji, KEITA
	Copyright (C) 2004, genta, Moca, yasu, MIK, novice, Kazika
	Copyright (C) 2005, genta, MIK, Moca, aroka, ryoji
	Copyright (C) 2006, genta, ryoji, aroka, fon, yukihane
	Copyright (C) 2007, ryoji
	Copyright (C) 2008, ryoji, nasukoji
	Copyright (C) 2009, ryoji, nasukoji, Hidetaka Sakai
	Copyright (C) 2010, ryoji, Moca、Uchi
	Copyright (C) 2011, ryoji
	Copyright (C) 2013, Uchi
	Copyright (C) 2018-2026, Sakura Editor Organization

	SPDX-License-Identifier: Zlib
*/

#include "StdAfx.h"
#include <ShlObj.h>
#include <algorithm>
#include <chrono>
#include <cwctype>
#include <limits>
#include <string_view>

#include "window/CEditWnd.h"
#include "window/EnhancementToolbarSettings.h"
#include "parse/CSVTableSettings.h"
#include "parse/CSVTableSnapshotChunk.h"
#include "parse/CSVStatistics.h"
#include "_main/CControlTray.h"
#include "_main/CCommandLine.h"	/// 2003/1/26 aroka
#include "_main/CAppMode.h"
#include "basis/CErrorInfo.h"
#include "dlg/CDlgAbout.h"
#include "dlg/CDlgInput1.h"
#include "dlg/CDlgPrintSetting.h"
#include "env/CShareData.h"
#include "env/CAppNodeManager.h"
#include "env/CSakuraEnvironment.h"
#include "charset/CCodeFactory.h"
#include "charset/CCodeBase.h"
#include "CEditApp.h"
#include "recent/CMRUFile.h"
#include "recent/CMRUFolder.h"
#include "util/module.h"
#include "util/os.h"		//WM_MOUSEWHEEL,WM_THEMECHANGED
#include "util/window.h"
#include "util/shell.h"
#include "util/string_ex2.h"
#include "plugin/CJackManager.h"
#include "agent/CGrepAgent.h"
#include "env/CMarkMgr.h"
#include "docplus/CBookmarkManager.h"
#include "doc/layout/CLayout.h"
#include "doc/CEditDoc.h"
#include "doc/logic/CDocLine.h"
#include "view/colors/CWordMarker.h"
#include "config/system_constants.h"
#include "debug/CRunningTimer.h"
#include "apiwrap/StdApi.h"
#include "apiwrap/CommonControl.h"
#include "sakura_rc.h"
#include "config/app_constants.h"
#include "recent/CRecentEditNode.h"
#include "recent/CRecentFile.h"
#include "recent/CRecentFolder.h"
#include "apiwrap/DarkMode.h"

#include "macro/CMacroFactory.h"
#include "view/colors/CColorStrategy.h"
#include "view/figures/CFigureManager.h"

//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたので
//	定義を削除

#define		YOHAKU_X		4		/* ウィンドウ内の枠と紙の隙間最小値 */
#define		YOHAKU_Y		4		/* ウィンドウ内の枠と紙の隙間最小値 */

// タイトルバーのシステムメニューからファイル名・パスをコピーするコマンド
static constexpr UINT SC_COPY_DOCUMENT_FILENAME = 0x1F00;
static constexpr UINT SC_COPY_DOCUMENT_FULL_PATH = 0x1F10;

static void EnsureTitleBarCopyMenu(HWND hwnd, bool hasFilePath)
{
	HMENU hSystemMenu = ::GetSystemMenu(hwnd, FALSE);
	if (!hSystemMenu) return;
	if (::GetMenuState(hSystemMenu, SC_COPY_DOCUMENT_FILENAME, MF_BYCOMMAND) == -1) {
		::AppendMenuW(hSystemMenu, MF_SEPARATOR, 0, nullptr);
		::AppendMenuW(hSystemMenu, MF_STRING, SC_COPY_DOCUMENT_FILENAME, L"ファイル名をコピー");
		::AppendMenuW(hSystemMenu, MF_STRING, SC_COPY_DOCUMENT_FULL_PATH, L"フルパスをコピー");
	}
	const UINT pathItemState = MF_BYCOMMAND | (hasFilePath ? MF_ENABLED : MF_GRAYED);
	::EnableMenuItem(hSystemMenu, SC_COPY_DOCUMENT_FILENAME, pathItemState);
	::EnableMenuItem(hSystemMenu, SC_COPY_DOCUMENT_FULL_PATH, pathItemState);
}

static constexpr std::size_t CSV_BATCH_EDIT_MAX_SOURCE_CHARS = 8u * 1024u * 1024u;
static constexpr std::size_t CSV_BATCH_EDIT_MAX_RECORDS = 100000u;
static INT_PTR CALLBACK RealtimeFilterDialogProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	HWND owner = reinterpret_cast<HWND>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	if (message == WM_INITDIALOG) {
		owner = reinterpret_cast<HWND>(lParam);
		::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(owner));
		return TRUE;
	}
	if (message == WM_COMMAND && owner) {
		::SendMessageW(owner, message, wParam, lParam);
		return TRUE;
	}
	if (message == WM_CLOSE || (message == WM_SYSCOMMAND && (wParam & 0xFFF0) == SC_CLOSE)) {
		// Hide this modeless window immediately, then return focus to the active
		// editor view while keeping the filtered result applied.
		::ShowWindow(hwnd, SW_HIDE);
		if (owner && ::IsWindow(owner))
			::SendMessageW(owner, WM_COMMAND, MAKEWPARAM(0, IDC_REALTIME_FILTER_CLOSE), 0);
		return TRUE;
	}
	return FALSE;
}

static std::size_t GetRealtimeFilterContextRows(HWND combo)
{
	wchar_t text[32]{};
	const LRESULT selection = ::SendMessageW(combo, CB_GETCURSEL, 0, 0);
	if (selection < 0 || selection >= ::SendMessageW(combo, CB_GETCOUNT, 0, 0)) return 0;
	if (::SendMessageW(combo, CB_GETLBTEXT, selection, reinterpret_cast<LPARAM>(text)) == CB_ERR) return 0;
	wchar_t* end = nullptr;
	const unsigned long long value = std::wcstoull(text, &end, 10);
	if (!end || end == text || *end != L'\0') return 0;
	return static_cast<std::size_t>(std::min<unsigned long long>(value, 1000000ull));
}

namespace {
constexpr wchar_t CSV_OPERATIONS_WINDOW_CLASS[] = L"SakuraCsvOperationsWindow";
enum CSVOperationsControl : int {
	CSV_OP_TABS = 0x7D20,
	CSV_OP_TABLE_TOGGLE, CSV_OP_TABLE_STATUS,
	CSV_OP_DELIMITER_LABEL, CSV_OP_DELIMITER, CSV_OP_DELIMITER_CUSTOM, CSV_OP_DELIMITER_APPLY,
	CSV_OP_HEADER, CSV_OP_AUTOSIZE,
	CSV_OP_CHECK_RUN, CSV_OP_CHECK_STATUS,
	CSV_OP_FILTER_COLUMN_LABEL, CSV_OP_FILTER_COLUMN, CSV_OP_FILTER_OPERATOR_LABEL,
	CSV_OP_FILTER_OPERATOR, CSV_OP_FILTER_VALUE_LABEL, CSV_OP_FILTER_VALUE,
	CSV_OP_FILTER_LOGIC_LABEL, CSV_OP_FILTER_LOGIC, CSV_OP_FILTER_APPLY,
	CSV_OP_FILTER_CLEAR_COLUMN, CSV_OP_FILTER_CLEAR_ALL, CSV_OP_FILTER_STATUS,
	CSV_OP_SORT_COLUMN_LABEL, CSV_OP_SORT_COLUMN, CSV_OP_SORT_KIND_LABEL,
	CSV_OP_SORT_KIND, CSV_OP_SORT_DIRECTION_LABEL, CSV_OP_SORT_DIRECTION,
	CSV_OP_SORT_APPLY, CSV_OP_SORT_REMOVE, CSV_OP_SORT_CLEAR_ALL, CSV_OP_SORT_STATUS,
	CSV_OP_EDIT_ROW_LABEL, CSV_OP_EDIT_ROW, CSV_OP_EDIT_COLUMN_LABEL, CSV_OP_EDIT_COLUMN,
	CSV_OP_INSERT_ROW_ABOVE, CSV_OP_INSERT_ROW_BELOW, CSV_OP_APPEND_ROW, CSV_OP_DELETE_ROW,
	CSV_OP_INSERT_COLUMN_LEFT, CSV_OP_INSERT_COLUMN_RIGHT, CSV_OP_APPEND_COLUMN,
	CSV_OP_DELETE_COLUMN, CSV_OP_EDIT_STATUS,
};

struct CSVOperationsControlDefinition {
	int id;
	int page;
	const wchar_t* type;
	const wchar_t* text;
	DWORD style;
};

constexpr CSVOperationsControlDefinition CSV_OPERATIONS_CONTROLS[] = {
	{ CSV_OP_TABLE_TOGGLE, 0, L"BUTTON", L"CSV テーブル表示を切り替える", BS_PUSHBUTTON },
	{ CSV_OP_TABLE_STATUS, 0, L"STATIC", L"", SS_LEFT },
	{ CSV_OP_DELIMITER_LABEL, 1, L"STATIC", L"区切り文字", SS_LEFT },
	{ CSV_OP_DELIMITER, 1, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL },
	{ CSV_OP_DELIMITER_CUSTOM, 1, L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER },
	{ CSV_OP_DELIMITER_APPLY, 1, L"BUTTON", L"適用", BS_PUSHBUTTON },
	{ CSV_OP_HEADER, 1, L"BUTTON", L"先頭行を見出しとして扱う", BS_AUTOCHECKBOX },
	{ CSV_OP_AUTOSIZE, 1, L"BUTTON", L"列幅を自動調整", BS_PUSHBUTTON },
	{ CSV_OP_CHECK_RUN, 2, L"BUTTON", L"CSV 形式チェックを実行／結果を閉じる", BS_PUSHBUTTON },
	{ CSV_OP_CHECK_STATUS, 2, L"STATIC", L"", SS_LEFT },
	{ CSV_OP_FILTER_COLUMN_LABEL, 3, L"STATIC", L"対象列", SS_LEFT },
	{ CSV_OP_FILTER_COLUMN, 3, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL },
	{ CSV_OP_FILTER_OPERATOR_LABEL, 3, L"STATIC", L"条件", SS_LEFT },
	{ CSV_OP_FILTER_OPERATOR, 3, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL },
	{ CSV_OP_FILTER_VALUE_LABEL, 3, L"STATIC", L"値", SS_LEFT },
	{ CSV_OP_FILTER_VALUE, 3, L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER },
	{ CSV_OP_FILTER_LOGIC_LABEL, 3, L"STATIC", L"複数条件", SS_LEFT },
	{ CSV_OP_FILTER_LOGIC, 3, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL },
	{ CSV_OP_FILTER_APPLY, 3, L"BUTTON", L"条件を適用", BS_PUSHBUTTON },
	{ CSV_OP_FILTER_CLEAR_COLUMN, 3, L"BUTTON", L"この列を解除", BS_PUSHBUTTON },
	{ CSV_OP_FILTER_CLEAR_ALL, 3, L"BUTTON", L"すべて解除", BS_PUSHBUTTON },
	{ CSV_OP_FILTER_STATUS, 3, L"STATIC", L"", SS_LEFT },
	{ CSV_OP_SORT_COLUMN_LABEL, 4, L"STATIC", L"対象列", SS_LEFT },
	{ CSV_OP_SORT_COLUMN, 4, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL },
	{ CSV_OP_SORT_KIND_LABEL, 4, L"STATIC", L"並べ替え方法", SS_LEFT },
	{ CSV_OP_SORT_KIND, 4, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL },
	{ CSV_OP_SORT_DIRECTION_LABEL, 4, L"STATIC", L"順序", SS_LEFT },
	{ CSV_OP_SORT_DIRECTION, 4, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL },
	{ CSV_OP_SORT_APPLY, 4, L"BUTTON", L"並べ替えを適用", BS_PUSHBUTTON },
	{ CSV_OP_SORT_REMOVE, 4, L"BUTTON", L"この列を解除", BS_PUSHBUTTON },
	{ CSV_OP_SORT_CLEAR_ALL, 4, L"BUTTON", L"すべて解除", BS_PUSHBUTTON },
	{ CSV_OP_SORT_STATUS, 4, L"STATIC", L"", SS_LEFT },
	{ CSV_OP_EDIT_ROW_LABEL, 5, L"STATIC", L"行番号（1 始まり）", SS_LEFT },
	{ CSV_OP_EDIT_ROW, 5, L"EDIT", L"1", ES_NUMBER | ES_RIGHT | WS_BORDER },
	{ CSV_OP_EDIT_COLUMN_LABEL, 5, L"STATIC", L"列番号（1 始まり）", SS_LEFT },
	{ CSV_OP_EDIT_COLUMN, 5, L"EDIT", L"1", ES_NUMBER | ES_RIGHT | WS_BORDER },
	{ CSV_OP_INSERT_ROW_ABOVE, 5, L"BUTTON", L"指定行の前に挿入", BS_PUSHBUTTON },
	{ CSV_OP_INSERT_ROW_BELOW, 5, L"BUTTON", L"指定行の後に挿入", BS_PUSHBUTTON },
	{ CSV_OP_APPEND_ROW, 5, L"BUTTON", L"末尾に行を追加", BS_PUSHBUTTON },
	{ CSV_OP_DELETE_ROW, 5, L"BUTTON", L"指定行を削除", BS_PUSHBUTTON },
	{ CSV_OP_INSERT_COLUMN_LEFT, 5, L"BUTTON", L"指定列の左に挿入", BS_PUSHBUTTON },
	{ CSV_OP_INSERT_COLUMN_RIGHT, 5, L"BUTTON", L"指定列の右に挿入", BS_PUSHBUTTON },
	{ CSV_OP_APPEND_COLUMN, 5, L"BUTTON", L"末尾に列を追加", BS_PUSHBUTTON },
	{ CSV_OP_DELETE_COLUMN, 5, L"BUTTON", L"指定列を削除", BS_PUSHBUTTON },
	{ CSV_OP_EDIT_STATUS, 5, L"STATIC", L"", SS_LEFT },
};

void LayoutCSVOperationsWindow(HWND window)
{
	HWND tabs = ::GetDlgItem(window, CSV_OP_TABS);
	if (!tabs) return;
	RECT client{};
	::GetClientRect(window, &client);
	const int margin = 8;
	RECT tabRect{ margin, margin, client.right - margin, client.bottom - margin };
	::MoveWindow(tabs, tabRect.left, tabRect.top, tabRect.right - tabRect.left,
		tabRect.bottom - tabRect.top, TRUE);
	RECT pageRect{};
	::GetClientRect(tabs, &pageRect);
	::TabCtrl_AdjustRect(tabs, FALSE, &pageRect);
	pageRect.left += tabRect.left;
	pageRect.right += tabRect.left;
	pageRect.top += tabRect.top;
	pageRect.bottom += tabRect.top;
	const int page = static_cast<int>(::SendMessageW(tabs, TCM_GETCURSEL, 0, 0));
	for (const auto& control : CSV_OPERATIONS_CONTROLS) {
		HWND child = ::GetDlgItem(window, control.id);
		if (!child) continue;
		::ShowWindow(child, control.page == page ? SW_SHOW : SW_HIDE);
	}
	const int x = pageRect.left + 14;
	const int y = pageRect.top + 16;
	const int width = (std::max)(160, pageRect.right - pageRect.left - 28);
	auto move = [window, x, y, width](int id, int left, int top, int w, int h) {
		if (HWND child = ::GetDlgItem(window, id))
			::MoveWindow(child, x + left, y + top, (std::max)(24, (std::min)(w, width - left)), h, TRUE);
	};
	move(CSV_OP_TABLE_TOGGLE, 0, 0, width, 26);
	move(CSV_OP_TABLE_STATUS, 0, 42, width, 32);
	move(CSV_OP_DELIMITER_LABEL, 0, 0, 100, 20);
	move(CSV_OP_DELIMITER, 110, -3, 220, 160);
	move(CSV_OP_DELIMITER_CUSTOM, 340, -3, 45, 22);
	move(CSV_OP_DELIMITER_APPLY, 392, -3, 64, 24);
	move(CSV_OP_HEADER, 0, 36, width, 22);
	move(CSV_OP_AUTOSIZE, 0, 72, 220, 26);
	move(CSV_OP_CHECK_RUN, 0, 0, 260, 26);
	move(CSV_OP_CHECK_STATUS, 0, 42, width, 36);
	move(CSV_OP_FILTER_COLUMN_LABEL, 0, 0, 72, 20);
	move(CSV_OP_FILTER_COLUMN, 78, -3, 220, 140);
	move(CSV_OP_FILTER_OPERATOR_LABEL, 0, 34, 72, 20);
	move(CSV_OP_FILTER_OPERATOR, 78, 31, 220, 180);
	move(CSV_OP_FILTER_VALUE_LABEL, 0, 68, 72, 20);
	move(CSV_OP_FILTER_VALUE, 78, 65, width - 78, 22);
	move(CSV_OP_FILTER_LOGIC_LABEL, 0, 101, 72, 20);
	move(CSV_OP_FILTER_LOGIC, 78, 98, 150, 100);
	move(CSV_OP_FILTER_APPLY, 0, 140, 120, 26);
	move(CSV_OP_FILTER_CLEAR_COLUMN, 130, 140, 120, 26);
	move(CSV_OP_FILTER_CLEAR_ALL, 260, 140, 120, 26);
	move(CSV_OP_FILTER_STATUS, 0, 178, width, 34);
	move(CSV_OP_SORT_COLUMN_LABEL, 0, 0, 72, 20);
	move(CSV_OP_SORT_COLUMN, 78, -3, 220, 140);
	move(CSV_OP_SORT_KIND_LABEL, 0, 34, 72, 20);
	move(CSV_OP_SORT_KIND, 78, 31, 220, 140);
	move(CSV_OP_SORT_DIRECTION_LABEL, 0, 68, 72, 20);
	move(CSV_OP_SORT_DIRECTION, 78, 65, 180, 100);
	move(CSV_OP_SORT_APPLY, 0, 110, 140, 26);
	move(CSV_OP_SORT_REMOVE, 150, 110, 120, 26);
	move(CSV_OP_SORT_CLEAR_ALL, 280, 110, 120, 26);
	move(CSV_OP_SORT_STATUS, 0, 148, width, 34);
	move(CSV_OP_EDIT_ROW_LABEL, 0, 0, 140, 20);
	move(CSV_OP_EDIT_ROW, 145, -3, 80, 22);
	move(CSV_OP_EDIT_COLUMN_LABEL, 250, 0, 150, 20);
	move(CSV_OP_EDIT_COLUMN, 400, -3, 80, 22);
	move(CSV_OP_INSERT_ROW_ABOVE, 0, 38, 180, 26);
	move(CSV_OP_INSERT_ROW_BELOW, 190, 38, 180, 26);
	move(CSV_OP_APPEND_ROW, 0, 74, 180, 26);
	move(CSV_OP_DELETE_ROW, 190, 74, 180, 26);
	move(CSV_OP_INSERT_COLUMN_LEFT, 0, 116, 180, 26);
	move(CSV_OP_INSERT_COLUMN_RIGHT, 190, 116, 180, 26);
	move(CSV_OP_APPEND_COLUMN, 0, 152, 180, 26);
	move(CSV_OP_DELETE_COLUMN, 190, 152, 180, 26);
	move(CSV_OP_EDIT_STATUS, 0, 190, width, 32);
}

LRESULT CALLBACK CSVOperationsWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	auto* owner = reinterpret_cast<CEditWnd*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
	if (message == WM_NCCREATE) {
		const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
		owner = static_cast<CEditWnd*>(create->lpCreateParams);
		::SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(owner));
	}
	if (message == WM_CREATE) {
		INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_TAB_CLASSES };
		::InitCommonControlsEx(&controls);
		const HINSTANCE instance = reinterpret_cast<HINSTANCE>(::GetWindowLongPtrW(window, GWLP_HINSTANCE));
		HWND tabs = ::CreateWindowExW(0, WC_TABCONTROLW, L"",
			WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_TABSTOP,
			0, 0, 0, 0, window, reinterpret_cast<HMENU>(CSV_OP_TABS), instance, nullptr);
		if (!tabs) return -1;
		const wchar_t* tabLabels[] = { L"テーブル", L"表示設定", L"形式チェック", L"フィルター", L"並べ替え", L"行・列編集" };
		for (int index = 0; index < static_cast<int>(std::size(tabLabels)); ++index) {
			TCITEMW item{};
			item.mask = TCIF_TEXT;
			item.pszText = const_cast<wchar_t*>(tabLabels[index]);
			::SendMessageW(tabs, TCM_INSERTITEMW, index, reinterpret_cast<LPARAM>(&item));
		}
		::SendMessageW(tabs, TCM_SETCURSEL, 0, 0);
		for (const auto& control : CSV_OPERATIONS_CONTROLS) {
			const DWORD style = WS_CHILD | WS_TABSTOP | control.style;
			HWND child = ::CreateWindowExW(0, control.type, control.text, style,
				0, 0, 10, 10, window, reinterpret_cast<HMENU>(control.id), instance, nullptr);
			if (child) ::SendMessageW(child, WM_SETFONT,
				reinterpret_cast<WPARAM>(::GetStockObject(DEFAULT_GUI_FONT)), FALSE);
		}
		const wchar_t* delimiterLabels[] = { L"自動判定", L"カンマ (,)", L"タブ", L"セミコロン (;)", L"縦棒 (|)", L"その他" };
		for (const auto* label : delimiterLabels)
			::SendDlgItemMessageW(window, CSV_OP_DELIMITER, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
		const wchar_t* operators[] = { L"次を含む", L"次を含まない", L"完全一致", L"次で始まる", L"次で終わる",
			L"正規表現", L"数値がより大きい", L"数値がより小さい", L"数値が等しい", L"空欄", L"空欄以外" };
		for (const auto* label : operators)
			::SendDlgItemMessageW(window, CSV_OP_FILTER_OPERATOR, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
		::SendDlgItemMessageW(window, CSV_OP_FILTER_LOGIC, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"AND（すべて一致）"));
		::SendDlgItemMessageW(window, CSV_OP_FILTER_LOGIC, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"OR（いずれか一致）"));
		const wchar_t* sortKinds[] = { L"文字列順", L"数値順", L"日付順", L"自然順" };
		for (const auto* label : sortKinds)
			::SendDlgItemMessageW(window, CSV_OP_SORT_KIND, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
		::SendDlgItemMessageW(window, CSV_OP_SORT_DIRECTION, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"昇順"));
		::SendDlgItemMessageW(window, CSV_OP_SORT_DIRECTION, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"降順"));
		::SendDlgItemMessageW(window, CSV_OP_FILTER_OPERATOR, CB_SETCURSEL, 0, 0);
		::SendDlgItemMessageW(window, CSV_OP_FILTER_LOGIC, CB_SETCURSEL, 0, 0);
		::SendDlgItemMessageW(window, CSV_OP_SORT_KIND, CB_SETCURSEL, 0, 0);
		::SendDlgItemMessageW(window, CSV_OP_SORT_DIRECTION, CB_SETCURSEL, 0, 0);
		LayoutCSVOperationsWindow(window);
		if (owner) owner->RefreshCSVOperationsDialog();
		return 0;
	}
	if (message == WM_SIZE) {
		LayoutCSVOperationsWindow(window);
		return 0;
	}
	if (message == WM_GETMINMAXINFO && lParam != 0) {
		auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
		limits->ptMinTrackSize.x = 520;
		limits->ptMinTrackSize.y = 390;
		return 0;
	}
	if (message == WM_NOTIFY && lParam != 0) {
		const auto* header = reinterpret_cast<const NMHDR*>(lParam);
		if (header->idFrom == CSV_OP_TABS && header->code == TCN_SELCHANGE) {
			LayoutCSVOperationsWindow(window);
			if (owner) owner->RefreshCSVOperationsDialog();
			return 0;
		}
	}
	if (message == WM_COMMAND && owner) {
		owner->HandleCSVOperationsCommand(LOWORD(wParam));
		return 0;
	}
	if (message == WM_CLOSE) {
		::ShowWindow(window, SW_HIDE);
		return 0;
	}
	if (message == WM_NCDESTROY) {
		::SetWindowLongPtrW(window, GWLP_USERDATA, 0);
	}
	return ::DefWindowProcW(window, message, wParam, lParam);
}
}
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたので
//	定義を削除

//	状況によりメニューの表示を変えるコマンドリスト(SetMenuFuncSelで使用)
//		2010/5/19	Uchi
//		2012/10/19	syat	各国語対応のため定数化
struct SFuncMenuName {
	EFunctionCode	eFunc;
	int				nNameId[2];		// 選択文字列ID
};

static const SFuncMenuName	sFuncMenuName[] = {
	{F_RECKEYMACRO,			{F_RECKEYMACRO_REC,				F_RECKEYMACRO_APPE}},
	{F_SAVEKEYMACRO,		{F_SAVEKEYMACRO_REC,			F_SAVEKEYMACRO_APPE}},
	{F_LOADKEYMACRO,		{F_LOADKEYMACRO_REC,			F_LOADKEYMACRO_APPE}},
	{F_EXECKEYMACRO,		{F_EXECKEYMACRO_REC,			F_EXECKEYMACRO_APPE}},
	{F_SPLIT_V,				{F_SPLIT_V_ON,					F_SPLIT_V_OFF}},
	{F_SPLIT_H,				{F_SPLIT_H_ON,					F_SPLIT_H_OFF}},
	{F_SPLIT_VH,			{F_SPLIT_VH_ON,					F_SPLIT_VH_OFF}},
	{F_TAB_CLOSEOTHER,		{F_TAB_CLOSEOTHER_TAB,			F_TAB_CLOSEOTHER_WINDOW}},
	{F_TOPMOST,				{F_TOPMOST_SET,					F_TOPMOST_REL}},
	{F_BIND_WINDOW,			{F_TAB_GROUPIZE,				F_TAB_GROUPDEL}},
	{F_SHOWTOOLBAR,			{F_SHOWTOOLBAR_ON,				F_SHOWTOOLBAR_OFF}},
	{F_SHOWFUNCKEY,			{F_SHOWFUNCKEY_ON,				F_SHOWFUNCKEY_OFF}},
	{F_SHOWTAB,				{F_SHOWTAB_ON,					F_SHOWTAB_OFF}},
	{F_SHOWSTATUSBAR,		{F_SHOWSTATUSBAR_ON,			F_SHOWSTATUSBAR_OFF}},
	{F_SHOWMINIMAP,			{F_SHOWMINIMAP_ON,				F_SHOWMINIMAP_OFF}},
	{F_TOGGLE_KEY_SEARCH,	{F_TOGGLE_KEY_SEARCH_ON,		F_TOGGLE_KEY_SEARCH_OFF}},
};

static void ShowCodeBox( HWND hWnd, CEditDoc* pcEditDoc )
{
	// カーソル位置の文字列を取得
	const CLayout*	pcLayout;
	CLogicInt		nLineLen;
	const CEditView* pcView = &GetEditWnd().GetActiveView();
	const CCaret* pcCaret = &pcView->GetCaret();
	const CLayoutMgr* pLayoutMgr = &pcEditDoc->m_cLayoutMgr;
	const wchar_t*	pLine = pLayoutMgr->GetLineStr( pcCaret->GetCaretLayoutPos().GetY2(), &nLineLen, &pcLayout );

	// -- -- -- -- キャレット位置の文字情報 -> szCaretChar -- -- -- -- //
	//
	if( pLine ){
		// 指定された桁に対応する行のデータ内の位置を調べる
		CLogicInt nIdx = pcView->LineColumnToIndex( pcLayout, pcCaret->GetCaretLayoutPos().Get