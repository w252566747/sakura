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
#include <cstdlib>
// Add Start 2026-12-11 Codex: Decode bounded interprocess marker snapshots.
#include <cstring>
// Add End 2026-12-11 Codex
#include <cwctype>
#include <limits>
#include <string_view>

#include "window/CEditWnd.h"
#include "window/EnhancementToolbarSettings.h"
#include "config/system_constants.h"
#include "parse/CSVTableSettings.h"
#include "parse/CSVTableSnapshotChunk.h"
#include "parse/CSVStatistics.h"
#include "_main/CControlTray.h"
#include "_main/CCommandLine.h"	/// 2003/1/26 aroka
#include "_main/CAppMode.h"
#include "_main/global.h"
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
// Defer CSV cell editor focus handling until the ListView finishes its own message.
static constexpr UINT WM_APP_CSV_BEGIN_CELL_EDIT = WM_APP + 1534;
static constexpr UINT WM_APP_CSV_FINISH_CELL_EDIT = WM_APP + 1535;

// Add Start 2026-12-11 Codex: Versioned fixed-marker transport for separate editor processes.
namespace {
constexpr ULONG_PTR WORD_MARKER_COPYDATA = 0x534d4b31u;
UINT WordMarkerSyncRequest() { static const UINT message = ::RegisterWindowMessageW(L"SakuraEditor.FixedWordMarker.Sync.v1"); return message; }
bool IsRegisteredMarkerEditor(HWND hwnd)
{
	if (!hwnd || !IsSakuraMainWindow(hwnd)) return false;
	EditNode* nodes = nullptr;
	const int count = CAppNodeManager::getInstance()->GetOpenedWindowArr(&nodes, FALSE);
	bool found = false;
	for (int i = 0; i < count; ++i) if (nodes[i].m_hWnd == hwnd) { found = true; break; }
	delete [] nodes;
	return found;
}
void AppendMarkerInteger(std::vector<unsigned char>& bytes, std::uint32_t value)
{
	const auto* data = reinterpret_cast<const unsigned char*>(&value);
	bytes.insert(bytes.end(), data, data + sizeof(value));
}
bool ReadMarkerInteger(const unsigned char*& cursor, const unsigned char* end, std::uint32_t& value)
{
	if (static_cast<std::size_t>(end - cursor) < sizeof(value)) return false;
	std::memcpy(&value, cursor, sizeof(value));
	cursor += sizeof(value);
	return true;
}
}

void CEditWnd::SendFixedMarkers(HWND target)
{
	if (!IsRegisteredMarkerEditor(target)) return;
	try {
		const auto& entries = CWordMarker::Instance().Entries();
		std::vector<unsigned char> bytes;
		AppendMarkerInteger(bytes, static_cast<std::uint32_t>(entries.size()));
		for (const auto& entry : entries) {
			if (entry.word.size() > (std::numeric_limits<DWORD>::max() - 16u) / sizeof(wchar_t)) return;
			unsigned sharedColor = entry.color;
			const auto* type = GetActiveView().m_pTypeData;
			if (type && !CWordMarker::IsCustomColor(sharedColor) && sharedColor > 0 &&
				sharedColor <= static_cast<unsigned>(COLORIDX_SEARCHTAIL - COLORIDX_SEARCH)) {
				const auto& attr = type->m_ColorInfoArr[COLORIDX_SEARCH + sharedColor].m_sColorAttr;
				if (attr.m_cTEXT != attr.m_cBACK)
					sharedColor = CWordMarker::EncodeCustomColor(static_cast<unsigned>(attr.m_cBACK));
			}
			AppendMarkerInteger(bytes, sharedColor);
			AppendMarkerInteger(bytes, entry.enabled ? 1u : 0u);
			AppendMarkerInteger(bytes, static_cast<std::uint32_t>(entry.word.size()));
			const auto* word = reinterpret_cast<const unsigned char*>(entry.word.data());
			bytes.insert(bytes.end(), word, word + entry.word.size() * sizeof(wchar_t));
			if (bytes.size() > std::numeric_limits<DWORD>::max()) return;
		}
		COPYDATASTRUCT data{ WORD_MARKER_COPYDATA, static_cast<DWORD>(bytes.size()), bytes.data() };
		DWORD_PTR ignored = 0;
		const LRESULT delivered = ::SendMessageTimeoutW(target, WM_COPYDATA, reinterpret_cast<WPARAM>(GetHwnd()),
			reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG, 2000, &ignored);
		if (!delivered || ignored != TRUE) {
			SendStatusMessage(L"別ウィンドウへの Marker 同期を確認できませんでした。");
		}
	} catch (...) {
		SendStatusMessage(L"Marker の同期に失敗しました。");
	}
}

void CEditWnd::BroadcastFixedMarkers()
{
	EditNode* nodes = nullptr;
	const int count = CAppNodeManager::getInstance()->GetOpenedWindowArr(&nodes, FALSE);
	for (int i = 0; i < count; ++i) {
		if (nodes[i].m_hWnd != GetHwnd() && IsSakuraMainWindow(nodes[i].m_hWnd)) SendFixedMarkers(nodes[i].m_hWnd);
	}
	delete [] nodes;
}

void CEditWnd::RequestFixedMarkers()
{
	EditNode* nodes = nullptr;
	const int count = CAppNodeManager::getInstance()->GetOpenedWindowArr(&nodes, FALSE);
	for (int i = 0; i < count; ++i) {
		if (nodes[i].m_hWnd != GetHwnd() && IsSakuraMainWindow(nodes[i].m_hWnd)) {
			::PostMessageW(nodes[i].m_hWnd, WordMarkerSyncRequest(), reinterpret_cast<WPARAM>(GetHwnd()), 0);
			break;
		}
	}
	delete [] nodes;
}
// Add End 2026-12-11 Codex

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
// Keep document copying cooperative: bounded work followed by an idle interval
// gives input, painting, and the modeless CSV dialog time on the UI thread.
static constexpr UINT CSV_SNAPSHOT_TIMER_INTERVAL_MS = 8;
static constexpr auto CSV_SNAPSHOT_UI_BUDGET = std::chrono::milliseconds(2);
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
constexpr wchar_t CSV_OPERATIONS_TAB_FONT_PROPERTY[] = L"SakuraCsvOperationsTabFont";

void TraceCSVCellEdit(const wchar_t* stage, int row, int column, std::size_t valueLength,
	std::uint64_t documentVersion) noexcept
{
	wchar_t path[32768]{};
	const DWORD pathLength = ::GetEnvironmentVariableW(L"SAKURA_CSV_CELL_EDIT_TRACE", path,
		static_cast<DWORD>(std::size(path)));
	if (pathLength == 0 || pathLength >= std::size(path)) return;
	HANDLE file = ::CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
		nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file == INVALID_HANDLE_VALUE) return;
	wchar_t line[256]{};
	const int length = _snwprintf_s(line, std::size(line), _TRUNCATE,
		L"%ls row=%d column=%d value_chars=%llu version=%llu\r\n", stage, row, column,
		static_cast<unsigned long long>(valueLength),
		static_cast<unsigned long long>(documentVersion));
	if (length > 0) {
		DWORD written = 0;
		::WriteFile(file, line, static_cast<DWORD>(length * sizeof(wchar_t)), &written, nullptr);
	}
	::CloseHandle(file);
}

enum CSVOperationsControl : int {
	CSV_OP_TABS = 0x7D20,
	CSV_OP_TABLE_TOGGLE, CSV_OP_TABLE_STATUS,
	CSV_OP_DELIMITER_LABEL, CSV_OP_DELIMITER,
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

bool IsCSVOperationsComboControl(int id) noexcept
{
	switch (id) {
	case CSV_OP_FILTER_COLUMN:
	case CSV_OP_FILTER_OPERATOR:
	case CSV_OP_FILTER_LOGIC:
	case CSV_OP_DELIMITER:
	case CSV_OP_SORT_COLUMN:
	case CSV_OP_SORT_KIND:
	case CSV_OP_SORT_DIRECTION:
		return true;
	default:
		return false;
	}
}

bool IsCSVOperationsLabelControl(int id) noexcept
{
	switch (id) {
	case CSV_OP_FILTER_COLUMN_LABEL:
	case CSV_OP_FILTER_OPERATOR_LABEL:
	case CSV_OP_FILTER_VALUE_LABEL:
	case CSV_OP_FILTER_LOGIC_LABEL:
	case CSV_OP_SORT_COLUMN_LABEL:
	case CSV_OP_SORT_KIND_LABEL:
	case CSV_OP_SORT_DIRECTION_LABEL:
	case CSV_OP_EDIT_ROW_LABEL:
	case CSV_OP_EDIT_COLUMN_LABEL:
		return true;
	default:
		return false;
	}
}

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
	{ CSV_OP_DELIMITER_LABEL, 1, L"STATIC", L"区切り単位", SS_LEFT },
	{ CSV_OP_DELIMITER, 1, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL },
	{ CSV_OP_HEADER, 1, L"BUTTON", L"先頭行を見出しとして扱う", BS_AUTOCHECKBOX },
	{ CSV_OP_AUTOSIZE, 1, L"BUTTON", L"列幅を自動調整", BS_PUSHBUTTON },
	{ CSV_OP_CHECK_RUN, 2, L"BUTTON", L"CSV 形式チェックを実行／結果を閉じる", BS_PUSHBUTTON },
	{ CSV_OP_CHECK_STATUS, 2, L"STATIC", L"", SS_LEFT },
	{ CSV_OP_FILTER_COLUMN_LABEL, 3, L"EDIT", L"対象列", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_FILTER_COLUMN, 3, WC_COMBOBOXW, L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL },
	{ CSV_OP_FILTER_OPERATOR_LABEL, 3, L"EDIT", L"条件", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_FILTER_OPERATOR, 3, WC_COMBOBOXW, L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL },
	{ CSV_OP_FILTER_VALUE_LABEL, 3, L"EDIT", L"値", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_FILTER_VALUE, 3, L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER },
	{ CSV_OP_FILTER_LOGIC_LABEL, 3, L"EDIT", L"複数条件", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_FILTER_LOGIC, 3, WC_COMBOBOXW, L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL },
	{ CSV_OP_FILTER_APPLY, 3, L"BUTTON", L"条件を適用", BS_PUSHBUTTON },
	{ CSV_OP_FILTER_CLEAR_COLUMN, 3, L"BUTTON", L"この列を解除", BS_PUSHBUTTON },
	{ CSV_OP_FILTER_CLEAR_ALL, 3, L"BUTTON", L"すべて解除", BS_PUSHBUTTON },
	{ CSV_OP_FILTER_STATUS, 3, L"STATIC", L"", SS_LEFT },
	{ CSV_OP_SORT_COLUMN_LABEL, 4, L"EDIT", L"対象列", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_SORT_COLUMN, 4, WC_COMBOBOXW, L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL },
	{ CSV_OP_SORT_KIND_LABEL, 4, L"EDIT", L"並べ替え方法", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_SORT_KIND, 4, WC_COMBOBOXW, L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL },
	{ CSV_OP_SORT_DIRECTION_LABEL, 4, L"EDIT", L"順序", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_SORT_DIRECTION, 4, WC_COMBOBOXW, L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL },
	{ CSV_OP_SORT_APPLY, 4, L"BUTTON", L"並べ替えを適用", BS_PUSHBUTTON },
	{ CSV_OP_SORT_REMOVE, 4, L"BUTTON", L"この列を解除", BS_PUSHBUTTON },
	{ CSV_OP_SORT_CLEAR_ALL, 4, L"BUTTON", L"すべて解除", BS_PUSHBUTTON },
	{ CSV_OP_SORT_STATUS, 4, L"STATIC", L"", SS_LEFT },
	{ CSV_OP_EDIT_ROW_LABEL, 5, L"EDIT", L"対象行（表で選択可）", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_EDIT_ROW, 5, L"EDIT", L"1", ES_NUMBER | ES_RIGHT | WS_BORDER },
	{ CSV_OP_EDIT_COLUMN_LABEL, 5, L"EDIT", L"対象列（見出しで選択可）", ES_AUTOHSCROLL | ES_READONLY | WS_BORDER },
	{ CSV_OP_EDIT_COLUMN, 5, L"EDIT", L"1", ES_NUMBER | ES_RIGHT | WS_BORDER },
	{ CSV_OP_INSERT_ROW_ABOVE, 5, L"BUTTON", L"選択行の上に挿入", BS_PUSHBUTTON },
	{ CSV_OP_INSERT_ROW_BELOW, 5, L"BUTTON", L"選択行の下に挿入", BS_PUSHBUTTON },
	{ CSV_OP_APPEND_ROW, 5, L"BUTTON", L"末尾に行を追加", BS_PUSHBUTTON },
	{ CSV_OP_DELETE_ROW, 5, L"BUTTON", L"選択行を削除", BS_PUSHBUTTON },
	{ CSV_OP_INSERT_COLUMN_LEFT, 5, L"BUTTON", L"選択列の左に挿入", BS_PUSHBUTTON },
	{ CSV_OP_INSERT_COLUMN_RIGHT, 5, L"BUTTON", L"選択列の右に挿入", BS_PUSHBUTTON },
	{ CSV_OP_APPEND_COLUMN, 5, L"BUTTON", L"末尾に列を追加", BS_PUSHBUTTON },
	{ CSV_OP_DELETE_COLUMN, 5, L"BUTTON", L"選択列を削除", BS_PUSHBUTTON },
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
	TabCtrl_AdjustRect(tabs, FALSE, &pageRect);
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
	const int width = (std::max)(160, static_cast<int>(pageRect.right - pageRect.left - 28));
	auto move = [window, x, y, width](int id, int left, int top, int w, int h) {
		if (HWND child = ::GetDlgItem(window, id))
			::MoveWindow(child, x + left, y + top, (std::max)(24, (std::min)(w, width - left)), h, TRUE);
	};
	move(CSV_OP_TABLE_TOGGLE, 0, 0, width, 26);
	move(CSV_OP_TABLE_STATUS, 0, 42, width, 32);
	move(CSV_OP_DELIMITER_LABEL, 0, 0, 112, 24);
	move(CSV_OP_DELIMITER, 118, -3, 220, 140);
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
		HFONT tabFont = nullptr;
		LOGFONTW tabFontDescription{};
		HFONT defaultGuiFont = reinterpret_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));
		if (defaultGuiFont && ::GetObjectW(defaultGuiFont, sizeof(tabFontDescription), &tabFontDescription) == sizeof(tabFontDescription)) {
			tabFontDescription.lfHeight = tabFontDescription.lfHeight > 0
				? (std::max)(1L, tabFontDescription.lfHeight * 9 / 10)
				: (std::min)(-1L, tabFontDescription.lfHeight * 9 / 10);
			tabFont = ::CreateFontIndirectW(&tabFontDescription);
		}
		if (tabFont) {
			::SetPropW(window, CSV_OPERATIONS_TAB_FONT_PROPERTY, tabFont);
			::SendMessageW(tabs, WM_SETFONT, reinterpret_cast<WPARAM>(tabFont), TRUE);
		} else {
			::SendMessageW(tabs, WM_SETFONT, reinterpret_cast<WPARAM>(defaultGuiFont), TRUE);
		}
		const wchar_t* tabLabels[] = { L"テーブル", L"表示設定", L"形式チェック", L"フィルター", L"並べ替え", L"行・列編集" };
		for (int index = 0; index < static_cast<int>(std::size(tabLabels)); ++index) {
			TCITEMW item{};
			item.mask = TCIF_TEXT;
			item.pszText = const_cast<wchar_t*>(tabLabels[index]);
			::SendMessageW(tabs, TCM_INSERTITEMW, index, reinterpret_cast<LPARAM>(&item));
		}
		::SendMessageW(tabs, TCM_SETCURSEL, 0, 0);
		for (const auto& control : CSV_OPERATIONS_CONTROLS) {
			const DWORD style = WS_CHILD | (IsCSVOperationsLabelControl(control.id) ? 0 : WS_TABSTOP) | control.style;
			const DWORD extendedStyle = IsCSVOperationsComboControl(control.id) ? WS_EX_CLIENTEDGE : 0;
			HWND child = ::CreateWindowExW(extendedStyle, control.type, control.text, style,
				0, 0, 10, 10, window, reinterpret_cast<HMENU>(control.id), instance, nullptr);
			if (child) ::SendMessageW(child, WM_SETFONT,
				reinterpret_cast<WPARAM>(::GetStockObject(DEFAULT_GUI_FONT)), FALSE);
			if (child && IsCSVOperationsComboControl(control.id)) {
				// Match the search dialog: frame both the combo and its selection
				// edit so the closed field remains visibly outlined.
				::SendMessageW(child, CB_SETEXTENDEDUI, TRUE, 0);
				HWND edit = ::FindWindowExW(child, nullptr, L"Edit", nullptr);
				if (!edit) edit = ::GetWindow(child, GW_CHILD);
				if (edit) {
					const LONG_PTR editExtendedStyle = ::GetWindowLongPtrW(edit, GWL_EXSTYLE);
					::SetWindowLongPtrW(edit, GWL_EXSTYLE, editExtendedStyle | WS_EX_CLIENTEDGE);
					::SetWindowPos(edit, nullptr, 0, 0, 0, 0,
						SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
					::SendMessageW(edit, WM_SETFONT,
						reinterpret_cast<WPARAM>(::GetStockObject(DEFAULT_GUI_FONT)), FALSE);
					::SendMessageW(edit, EM_SETREADONLY, TRUE, 0);
				}
				HWND list = ::FindWindowExW(child, nullptr, L"ComboLBox", nullptr);
				if (list) ::SendMessageW(list, WM_SETFONT,
					reinterpret_cast<WPARAM>(::GetStockObject(DEFAULT_GUI_FONT)), FALSE);

				// Match the selection field and popup list to the same font metrics.
				// The combo window height controls its popup area; keep that separate
				// from the one-line selection field height.
				HDC dc = ::GetDC(child);
				TEXTMETRICW metrics{};
				int itemHeight = 20;
				if (dc) {
					HFONT font = reinterpret_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));
					HGDIOBJ previousFont = ::SelectObject(dc, font);
					if (::GetTextMetricsW(dc, &metrics))
						itemHeight = metrics.tmHeight + metrics.tmExternalLeading + 4;
					if (previousFont && previousFont != HGDI_ERROR) ::SelectObject(dc, previousFont);
					::ReleaseDC(child, dc);
				}
				itemHeight = (std::max)(18, (std::min)(itemHeight, 32));
				::SendMessageW(child, CB_SETITEMHEIGHT, 1, itemHeight);
			}
		}
		const wchar_t* operators[] = { L"次を含む", L"次を含まない", L"完全一致", L"次で始まる", L"次で終わる",
			L"正規表現", L"数値がより大きい", L"数値がより小さい", L"数値が等しい", L"空欄", L"空欄以外" };
		for (const auto* label : operators)
			::SendDlgItemMessageW(window, CSV_OP_FILTER_OPERATOR, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
		const wchar_t* delimiters[] = { L"カンマ（,）", L"タブ", L"セミコロン（;）", L"パイプ（|）" };
		for (const auto* label : delimiters)
			::SendDlgItemMessageW(window, CSV_OP_DELIMITER, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
		::SendDlgItemMessageW(window, CSV_OP_FILTER_LOGIC, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"AND（すべて一致）"));
		::SendDlgItemMessageW(window, CSV_OP_FILTER_LOGIC, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"OR（いずれか一致）"));
		const wchar_t* sortKinds[] = { L"文字列順", L"数値順", L"日付順", L"自然順" };
		for (const auto* label : sortKinds)
			::SendDlgItemMessageW(window, CSV_OP_SORT_KIND, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
		::SendDlgItemMessageW(window, CSV_OP_SORT_DIRECTION, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"昇順"));
		::SendDlgItemMessageW(window, CSV_OP_SORT_DIRECTION, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"降順"));
		::SendDlgItemMessageW(window, CSV_OP_DELIMITER, CB_SETCURSEL, 0, 0);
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
	if (message == WM_CTLCOLORLISTBOX) {
		HDC dc = reinterpret_cast<HDC>(wParam);
		::SetTextColor(dc, ::GetSysColor(COLOR_WINDOWTEXT));
		::SetBkColor(dc, ::GetSysColor(COLOR_WINDOW));
		::SetBkMode(dc, OPAQUE);
		return reinterpret_cast<LRESULT>(::GetSysColorBrush(COLOR_WINDOW));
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
		if (HFONT tabFont = reinterpret_cast<HFONT>(::RemovePropW(window, CSV_OPERATIONS_TAB_FONT_PROPERTY)))
			::DeleteObject(tabFont);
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
		CLogicInt nIdx = pcView->LineColumnToIndex( pcLayout, pcCaret->GetCaretLayoutPos().GetX2() );
		if( nIdx < nLineLen ){
			if( nIdx < nLineLen - (pcLayout->GetLayoutEol().GetLen()?1:0) ){
				// 一時的に表示方法の設定を変更する
				CommonSetting_Statusbar sStatusbar;
				sStatusbar.m_bDispUniInSjis		= false;
				sStatusbar.m_bDispUniInJis		= false;
				sStatusbar.m_bDispUniInEuc		= false;
				sStatusbar.m_bDispUtf8Codepoint	= false;
				sStatusbar.m_bDispSPCodepoint	= false;

				WCHAR szMsg[128];
				WCHAR szCode[CODE_CODEMAX][32];
				wchar_t szChar[3];
				int nCharChars = CNativeW::GetSizeOfChar( pLine, nLineLen, nIdx );
				memcpy(szChar, &pLine[nIdx], nCharChars * sizeof(wchar_t));
				szChar[nCharChars] = L'\0';
				for( int i = 0; i < CODE_CODEMAX; i++ ){
					if( i == CODE_SJIS || i == CODE_JIS || i == CODE_EUC || i == CODE_LATIN1 || i == CODE_UNICODE || i == CODE_UTF8 || i == CODE_CESU8 ){
						//auto_sprintf( szCaretChar, L"%04x", );
						//任意の文字コードからUnicodeへ変換する		2008/6/9 Uchi
						CCodeBase* pCode = CCodeFactory::CreateCodeBase((ECodeType)i, false);
						EConvertResult ret = pCode->UnicodeToHex(&pLine[nIdx], nLineLen - nIdx, szCode[i], &sStatusbar);
						delete pCode;
						if (ret != RESULT_COMPLETE) {
							// うまくコードが取れなかった
							wcscpy(szCode[i], L"-");
						}
					}
				}
				// コードポイント部（サロゲートペアも）
				WCHAR szCodeCP[32];
				sStatusbar.m_bDispSPCodepoint = true;
				CCodeBase* pCode = CCodeFactory::CreateCodeBase(CODE_UNICODE, false);
				EConvertResult ret = pCode->UnicodeToHex(&pLine[nIdx], nLineLen - nIdx, szCodeCP, &sStatusbar);
				delete pCode;
				if (ret != RESULT_COMPLETE) {
					// うまくコードが取れなかった
					wcscpy(szCodeCP, L"-");
				}

				// メッセージボックス表示
				auto_sprintf(szMsg, LS(STR_ERR_DLGEDITWND13),
					szChar, szCodeCP, szCode[CODE_SJIS], szCode[CODE_JIS], szCode[CODE_EUC], szCode[CODE_LATIN1], szCode[CODE_UNICODE], szCode[CODE_UTF8], szCode[CODE_CESU8]);
				::MessageBox( hWnd, szMsg, GSTR_APPNAME, MB_OK );
			}
		}
	}
}

/*!
 * 編集ウインドウのアドレスを取得します。
 */
CEditWnd* GetEditWndPtr() noexcept
{
	return CEditWnd::getInstance();
}

/*!
 * 編集ウインドウの参照を取得します。
 *
 * 編集ウインドウの生存期間ははエディタプロセスと同じなので、
 * ほとんどの場合、このグローバル関数を使ってアクセスできます。
 *
 * @throws CEditWndが生成されていない
 */
CEditWnd& GetEditWnd()
{
	auto pcEditWnd = GetEditWndPtr();
	if (!pcEditWnd) {
		throw std::domain_error("CEditWnd is not initialized");
	}
	return *pcEditWnd;
}

CViewFont* GetViewFont(bool isMiniMap)
{
	return GetEditWnd().GetViewFont(isMiniMap);
}

//	/* メッセージループ */
//	DWORD MessageLoop_Thread( DWORD pCEditWndObject );

LRESULT CALLBACK CEditWndProc(
	HWND	hwnd,	// handle of window
	UINT	uMsg,	// message identifier
	WPARAM	wParam,	// first message parameter
	LPARAM	lParam 	// second message parameter
)
{
	CEditWnd* pcWnd = ( CEditWnd* )::GetWindowLongPtr( hwnd, GWLP_USERDATA );
	if( pcWnd ){
		return pcWnd->DispatchEvent( hwnd, uMsg, wParam, lParam );
	}
	return ::DefWindowProc( hwnd, uMsg, wParam, lParam );
}

CEditWnd::CEditWnd()
{
	m_bCurlSyntaxRuntimeEnabled = curlsyntax::IsRealtimeEnabled();
	const auto& csvSettings = csvtable::GetUserSettings();
	m_chCSVDelimiter = csvSettings.delimiter;
	m_bCSVAutoDetectDelimiter = csvSettings.autoDetectDelimiter;
	m_bCSVHasHeader = csvSettings.hasHeader;
	m_nCurlSyntaxErrorListHeight = curlsyntax::GetErrorListHeight();
	const auto& cTypeConfig = GetEditDoc().m_cDocType.GetDocumentAttribute();
	auto& cLayoutMgr = GetEditDoc().m_cLayoutMgr;
	cLayoutMgr.SetLayoutInfo( true, false, cTypeConfig,
		cLayoutMgr.GetTabSpaceKetas(), cLayoutMgr.m_tsvInfo.m_nTsvMode,
		cLayoutMgr.GetMaxLineKetas(), CLayoutXInt(-1), &GetLogfont() );

	// [0] - [3] まで作成・初期化していたものを[0]だけ作る。ほかは分割されるまで何もしない
	m_pcEditViewArr[0] = std::make_unique<CEditView>();
	m_pcEditView = m_pcEditViewArr[0].get();
}

CEditWnd::~CEditWnd()
{
	::KillTimer(m_hWnd, IDT_CSV_TABLE_SNAPSHOT);
	::KillTimer(m_hWnd, IDT_CSV_FONT_SYNC);
	if (m_hwndCSVTable && ::IsWindow(m_hwndCSVTable)) {
		::SendMessageW(m_hwndCSVTable, WM_SETFONT,
			reinterpret_cast<WPARAM>(::GetStockObject(DEFAULT_GUI_FONT)), FALSE);
	}
	m_hCSVTableFont = FontHolder(nullptr);
	m_pCSVTableSnapshotScanLine = nullptr;
	m_nCSVTableSnapshotLineOffset = 0;
	m_strCSVTableSnapshotText.clear();
	::KillTimer(m_hWnd, IDT_REALTIME_FILTER_SCAN);
	if (m_pRealtimeFilterService) {
		m_pRealtimeFilterService->Cancel();
		m_pRealtimeFilterService.reset();
	}
	if (m_hwndRealtimeFilterBar) {
		::DestroyWindow(m_hwndRealtimeFilterBar);
		m_hwndRealtimeFilterBar = nullptr;
	}
	if (m_hwndCurlSyntaxTooltip) ::DestroyWindow(m_hwndCurlSyntaxTooltip);
	::KillTimer(m_hWnd, IDT_CURL_SYNTAX);
	if (m_pCurlSyntaxCheckService) m_pCurlSyntaxCheckService->Cancel();
	if (m_pCSVTableParseService) {
		m_pCSVTableParseService->Cancel();
		m_pCSVTableParseService.reset(); // Join before destroying the result mailbox.
	}
	if (m_pCSVTableQueryService) {
		m_pCSVTableQueryService->Cancel();
		m_pCSVTableQueryService.reset();
	}
	if (m_pCSVValidationService) {
		m_pCSVValidationService->Cancel();
		m_pCSVValidationService.reset();
	}
	{
		std::lock_guard<std::mutex> lock(m_curlSyntaxMailboxMutex);
		m_curlSyntaxMailbox.reset();
	}
	{
		std::lock_guard<std::mutex> lock(m_csvTableMailboxMutex);
		m_csvTableMailbox.reset();
	}
	{
		std::lock_guard<std::mutex> lock(m_csvTableQueryMailboxMutex);
		m_csvTableQueryMailbox.reset();
	}
	{
		std::lock_guard<std::mutex> lock(m_csvValidationMailboxMutex);
		m_csvValidationMailbox.reset();
	}
	CMacroFactory::resetInstance();
	CColorStrategyPool::resetInstance();
	CFigureManager::resetInstance();

	delete[] m_pszLastCaption;

	m_hWnd = nullptr;
}

bool CEditWnd::IsCurlSyntaxDocument() const
{
	const CEditDoc* document = GetDocument();
	if (!document) return false;
	std::wstring typeName = document->m_cDocType.GetDocumentAttribute().m_szTypeName;
	std::transform(typeName.begin(), typeName.end(), typeName.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
	if (typeName.find(L"curl") != std::wstring::npos) return true;
	const LPCWSTR extension = document->m_cDocFile.GetFilePathClass().GetExt(true);
	return extension && (_wcsicmp(extension, L"scurl") == 0
		|| _wcsicmp(extension, L"dcurl") == 0
		|| _wcsicmp(extension, L"curl") == 0
		|| _wcsicmp(extension, L"mcurl") == 0
		|| _wcsicmp(extension, L"xcurl") == 0);
}

void CEditWnd::NotifyCurlSyntaxContentChanged(CEditDoc* document)
{
	if (!document) return;
	++document->m_uCurlSyntaxVersion;
	++document->m_uCurlSyntaxDiagnosticsGeneration;
	document->m_bCurlSyntaxResultStale = true;
	document->m_vCurlSyntaxDiagnostics.clear();
	if (document == GetDocument() && (m_bCSVValidationListActive || m_bCSVValidationHasResult)) {
		m_bCSVValidationStale = true;
		m_uCSVValidationPendingOffset = static_cast<std::size_t>(-1);
		if (m_pCSVValidationService) m_pCSVValidationService->Cancel();
	}
	RefreshCurlSyntaxErrorList();
	if (document != GetDocument()) return;
	if (m_bCSVTableMode && !m_bCSVFastTableEditInProgress) ScheduleCSVTableParse();
	if (m_bRealtimeFilterMode && !m_bRealtimeFilterDocumentLoading) InvalidateRealtimeFilterResults();
	HideCurlSyntaxTooltip();
	::KillTimer(GetHwnd(), IDT_CURL_SYNTAX);
	if (m_pCurlSyntaxCheckService) m_pCurlSyntaxCheckService->Cancel();
	if (curlsyntax::IsRealtimeEnabled() && IsCurlSyntaxDocument() && GetHwnd()) {
		::SetTimer(GetHwnd(), IDT_CURL_SYNTAX, 500, nullptr);
	}
}

void CEditWnd::ToggleRealtimeFilter()
{
	if (m_bRealtimeFilterMode) {
		// Reopening the criteria window must preserve both the current criteria
		// and the already-applied source view.
		if (m_hwndRealtimeFilterBar && ::IsWindow(m_hwndRealtimeFilterBar)) {
			::ShowWindow(m_hwndRealtimeFilterBar, SW_SHOW);
			::SetWindowPos(m_hwndRealtimeFilterBar, HWND_TOP, 0, 0, 0, 0,
				SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
			::SetFocus(m_hwndRealtimeFilterInclude);
			m_cToolbar.UpdateToolbar();
		}
		return;
	}
	if (m_bCSVTableMode) {
		SendStatusMessage(L"CSV テーブル表示を終了してからフィルターを開いてください。");
		return;
	}
	if (!enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::RealtimeFilter)) return;
	if (!GetDocument() || !m_cSplitterWnd.GetHwnd()) return;
	if (!m_hwndRealtimeFilterBar) {
		auto destroyFilterControls = [this]() {
			if (m_hwndRealtimeFilterBar) ::DestroyWindow(m_hwndRealtimeFilterBar);
			m_hwndRealtimeFilterBar = nullptr;
			m_hwndRealtimeFilterInclude = m_hwndRealtimeFilterExclude = nullptr;
			m_hwndRealtimeFilterLogic = m_hwndRealtimeFilterCase = m_hwndRealtimeFilterRegex = nullptr;
			m_hwndRealtimeFilterContext = m_hwndRealtimeFilterStats = m_hwndRealtimeFilterAutoScroll = nullptr;
			m_hwndRealtimeFilterCancel = m_hwndRealtimeFilterRun = nullptr;
		};
		HINSTANCE instance = CEditApp::getInstance()->GetAppInstance();
		m_hwndRealtimeFilterBar = ::CreateDialogParamW(instance, MAKEINTRESOURCEW(IDD_REALTIME_FILTER),
			GetHwnd(), RealtimeFilterDialogProc, reinterpret_cast<LPARAM>(GetHwnd()));
		if (!m_hwndRealtimeFilterBar) {
			SendStatusMessage(L"フィルター画面を作成できませんでした。");
			return;
		}
		m_hwndRealtimeFilterInclude = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_INCLUDE);
		m_hwndRealtimeFilterExclude = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_EXCLUDE);
		m_hwndRealtimeFilterLogic = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_LOGIC);
		m_hwndRealtimeFilterCase = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_CASE);
		m_hwndRealtimeFilterRegex = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_REGEX);
		m_hwndRealtimeFilterContext = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_CONTEXT);
		m_hwndRealtimeFilterStats = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_STATS);
		m_hwndRealtimeFilterAutoScroll = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_AUTOSCROLL);
		m_hwndRealtimeFilterCancel = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_CANCEL);
		m_hwndRealtimeFilterRun = ::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_RUN);
		if (!m_hwndRealtimeFilterInclude || !m_hwndRealtimeFilterExclude ||
			!m_hwndRealtimeFilterLogic || !m_hwndRealtimeFilterCase || !m_hwndRealtimeFilterRegex ||
			!m_hwndRealtimeFilterContext || !m_hwndRealtimeFilterStats || !m_hwndRealtimeFilterAutoScroll ||
			!m_hwndRealtimeFilterCancel || !m_hwndRealtimeFilterRun ||
			!::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_CLEAR) ||
			!::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_MARK) ||
			!::GetDlgItem(m_hwndRealtimeFilterBar, IDC_REALTIME_FILTER_CLOSE)) {
			destroyFilterControls();
			SendStatusMessage(L"リアルタイムフィルターの画面を作成できませんでした。");
			return;
		}
		::SendMessageW(m_hwndRealtimeFilterInclude, EM_SETCUEBANNER, TRUE,
			reinterpret_cast<LPARAM>(L"複数語句は , 区切りで入力"));
		::SendMessageW(m_hwndRealtimeFilterExclude, EM_SETCUEBANNER, TRUE,
			reinterpret_cast<LPARAM>(L"除外語句も「,」で区切って入力"));
		::SendMessageW(m_hwndRealtimeFilterLogic, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"すべての語句に一致"));
		::SendMessageW(m_hwndRealtimeFilterLogic, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"いずれかの語句に一致"));
		::SendMessageW(m_hwndRealtimeFilterLogic, CB_SETCURSEL, 0, 0);
		for (const wchar_t* value : { L"0", L"3", L"5", L"10" }) {
			::SendMessageW(m_hwndRealtimeFilterContext, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(value));
		}
		::SendMessageW(m_hwndRealtimeFilterContext, CB_SETCURSEL, 0, 0);
		::SetWindowTextW(m_hwndRealtimeFilterStats,
			L"複数語句は , 区切りで入力。［検索実行］で絞り込みます。");
		INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_LISTVIEW_CLASSES };
		::InitCommonControlsEx(&controls);
		m_hwndRealtimeFilterList = ::CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
			WS_CHILD | WS_CLIPSIBLINGS | LVS_REPORT | LVS_OWNERDATA | LVS_NOCOLUMNHEADER | LVS_SHOWSELALWAYS,
			0, 0, 0, 0, GetHwnd(), nullptr, instance, nullptr);
		if (!m_hwndRealtimeFilterList) {
			destroyFilterControls();
			SendStatusMessage(L"フィルター結果一覧を作成できませんでした。");
			return;
		}
		ListView_SetExtendedListViewStyle(m_hwndRealtimeFilterList,
			LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP | LVS_EX_FULLROWSELECT);
		LVCOLUMNW column{};
		column.mask = LVCF_TEXT | LVCF_WIDTH;
		column.pszText = const_cast<LPWSTR>(L"フィルター結果");
		column.cx = DpiScaleX(1200);
		ListView_InsertColumn(m_hwndRealtimeFilterList, 0, &column);
		::SendMessageW(m_hwndRealtimeFilterList, WM_SETFONT,
			reinterpret_cast<WPARAM>(::GetStockObject(DEFAULT_GUI_FONT)), FALSE);
		DarkMode::setChildCtrlsTheme(m_hwndRealtimeFilterBar);
		DarkMode::setChildCtrlsSubclassAndTheme(m_hwndRealtimeFilterBar);
	}
	m_bRealtimeFilterMode = true;
	m_bRealtimeFilterButtonOn = true;
	::ShowWindow(m_hwndRealtimeFilterBar, SW_SHOW);
	if (m_hwndRealtimeFilterList) ::ShowWindow(m_hwndRealtimeFilterList, SW_HIDE);
	for (int id = IDC_REALTIME_FILTER_INCLUDE_LABEL; id <= IDC_REALTIME_FILTER_MARK; ++id) {
		if (HWND control = ::GetDlgItem(m_hwndRealtimeFilterBar, id)) ::ShowWindow(control, SW_SHOW);
	}
	if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
	RECT ownerRect{};
	::GetWindowRect(GetHwnd(), &ownerRect);
	RECT dialogRect{};
	::GetWindowRect(m_hwndRealtimeFilterBar, &dialogRect);
	const int dialogWidth = dialogRect.right - dialogRect.left;
	const int dialogHeight = dialogRect.bottom - dialogRect.top;
	int x = ownerRect.left + DpiScaleX(80);
	int y = ownerRect.top + DpiScaleY(80);
	if (HWND findDialog = m_cDlgFind.GetHwnd(); findDialog && ::IsWindow(findDialog)) {
		RECT findRect{};
		if (::GetWindowRect(findDialog, &findRect)) { x = findRect.left; y = findRect.top; }
	}
	const int ownerLeft = static_cast<int>(ownerRect.left);
	const int ownerRight = static_cast<int>(ownerRect.right);
	const int ownerTop = static_cast<int>(ownerRect.top);
	const int ownerBottom = static_cast<int>(ownerRect.bottom);
	x = std::max(ownerLeft, std::min(ownerRight - dialogWidth, x));
	y = std::max(ownerTop, std::min(ownerBottom - dialogHeight, y));
	::SetWindowPos(m_hwndRealtimeFilterBar, HWND_TOP, x, y, dialogWidth, dialogHeight, SWP_SHOWWINDOW);
	::SetFocus(m_hwndRealtimeFilterInclude);
	InvalidateRealtimeFilterResults();
	m_cToolbar.UpdateToolbar();
}

bool CEditWnd::IsRealtimeFilterEnabled() const noexcept
{
	return m_bRealtimeFilterButtonOn;
}

void CEditWnd::NotifyRealtimeFilterDocumentLoading(CEditDoc* document)
{
	if (document != GetDocument()) return;
	if (m_bCSVTableMode) {
		::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
		m_pCSVTableSnapshotScanLine = nullptr;
		m_nCSVTableSnapshotLineOffset = 0;
		m_strCSVTableSnapshotText.clear();
		++m_uCSVTableParseRequestGeneration;
		m_bCSVTableParseInFlight = false;
		FinishCSVCellEdit(false);
		++m_uCSVQueryGeneration;
		m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
		m_nCSVSortPendingSourceRow = -1;
		m_uCSVValidationPendingOffset = static_cast<std::size_t>(-1);
		if (m_pCSVTableParseService) m_pCSVTableParseService->Cancel();
		if (m_pCSVTableQueryService) m_pCSVTableQueryService->Cancel();
		if (m_pCSVValidationService) m_pCSVValidationService->Cancel();
		m_csvTableModel.reset();
		++m_uCSVTableModelGeneration;
		m_csvTableSnapshot.reset();
		m_uCSVTableSnapshotDocumentIdentity = 0;
		m_uCSVTableScanDocumentIdentity = 0;
		m_vCSVTableViewRows.clear();
		m_bCSVTableViewOrderIdentity = true;
		m_bCSVValidationStale = true;
		m_bCSVValidationHasResult = false;
		m_vCSVValidationDiagnostics.clear();
		if (m_hwndCSVTable) {
			ListView_SetItemCountEx(m_hwndCSVTable, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
			::InvalidateRect(m_hwndCSVTable, nullptr, TRUE);
		}
		RefreshCurlSyntaxErrorList();
	} else {
		// A document replacement invalidates cached line pointers and snapshots
		// even when the CSV table view is currently hidden.
		::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
		m_pCSVTableSnapshotScanLine = nullptr;
		m_nCSVTableSnapshotLineOffset = 0;
		m_strCSVTableSnapshotText.clear();
		++m_uCSVTableParseRequestGeneration;
		m_bCSVTableParseInFlight = false;
		if (m_pCSVTableParseService) m_pCSVTableParseService->Cancel();
		m_csvTableModel.reset();
		m_csvTableSnapshot.reset();
		m_uCSVTableSnapshotDocumentIdentity = 0;
		m_uCSVTableScanDocumentIdentity = 0;
		++m_uCSVTableModelGeneration;
	}
	if (!m_bRealtimeFilterMode) return;
	// Preserve the current query and options across an external reload.
	// Keep the values outside the controls so a dialog reset cannot lose them.
	auto readFilterText = [](HWND edit) {
		if (!edit || !::IsWindow(edit)) return std::wstring{};
		const int length = ::GetWindowTextLengthW(edit);
		std::wstring value(static_cast<std::size_t>(std::max(0, length)) + 1, L'\0');
		::GetWindowTextW(edit, value.data(), length + 1);
		value.resize(static_cast<std::size_t>(std::max(0, length)));
		return value;
	};
	m_strRealtimeFilterReloadInclude = readFilterText(m_hwndRealtimeFilterInclude);
	m_strRealtimeFilterReloadExclude = readFilterText(m_hwndRealtimeFilterExclude);
	m_nRealtimeFilterReloadLogic = m_hwndRealtimeFilterLogic
		? static_cast<int>(::SendMessageW(m_hwndRealtimeFilterLogic, CB_GETCURSEL, 0, 0)) : 0;
	m_nRealtimeFilterReloadContext = m_hwndRealtimeFilterContext
		? static_cast<int>(::SendMessageW(m_hwndRealtimeFilterContext, CB_GETCURSEL, 0, 0)) : 0;
	m_bRealtimeFilterReloadCaseSensitive = m_hwndRealtimeFilterCase &&
		::SendMessageW(m_hwndRealtimeFilterCase, BM_GETCHECK, 0, 0) == BST_CHECKED;
	m_bRealtimeFilterReloadRegex = m_hwndRealtimeFilterRegex &&
		::SendMessageW(m_hwndRealtimeFilterRegex, BM_GETCHECK, 0, 0) == BST_CHECKED;
	m_bRealtimeFilterReloadAutoScroll = m_hwndRealtimeFilterAutoScroll &&
		::SendMessageW(m_hwndRealtimeFilterAutoScroll, BM_GETCHECK, 0, 0) == BST_CHECKED;
	m_bRealtimeFilterRestoreConditionsAfterLoad = true;
	m_bRealtimeFilterDocumentLoading = true;
	::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
	if (m_pRealtimeFilterService) m_pRealtimeFilterService->Cancel();
	++m_uRealtimeFilterToken;
	m_bRealtimeFilterAppendCachePending = m_bRealtimeFilterScanComplete &&
		document->m_uCurlSyntaxVersion == m_uRealtimeFilterDocumentVersion &&
		m_vRealtimeFilterLineFingerprints.size() == m_vRealtimeFilterLineIndex.size();
	if (m_bRealtimeFilterAppendCachePending) {
		m_vRealtimeFilterAppendCacheFingerprints = std::move(m_vRealtimeFilterLineFingerprints);
		m_vRealtimeFilterAppendCacheMatches = std::move(m_vRealtimeFilterMatches);
	} else {
		m_vRealtimeFilterAppendCacheFingerprints.clear();
		m_vRealtimeFilterAppendCacheMatches.clear();
	}
	m_bRealtimeFilterBatchInFlight = false;
	m_bRealtimeFilterHasPendingBatch = false;
	m_bRealtimeFilterScanComplete = false;
	m_bRealtimeFilterScanActive = false;
	if (m_hwndRealtimeFilterRun) {
		::EnableWindow(m_hwndRealtimeFilterRun, FALSE);
		::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
	}
	if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
	m_bRealtimeFilterAppendCacheActive = false;
	m_pRealtimeFilterScanLine = nullptr;
	m_vRealtimeFilterPendingBatch.clear();
	m_vRealtimeFilterLineIndex.clear();
	m_vRealtimeFilterLineFingerprints.clear();
	m_vRealtimeFilterMatches.clear();
	m_vRealtimeFilterVisibleRanges.clear();
	const bool wasFiltered = GetDocument() && GetDocument()->m_cLayoutMgr.IsRealtimeFilterActive();
	if (GetDocument()) GetDocument()->m_cLayoutMgr.SetRealtimeFilterVisibleRanges({}, false);
	if (wasFiltered) {
		GetActiveView().Redraw();
		GetActiveView().AdjustScrollBars();
	}
	if (m_hwndRealtimeFilterList) {
		ListView_SetItemCountEx(m_hwndRealtimeFilterList, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
		::InvalidateRect(m_hwndRealtimeFilterList, nullptr, TRUE);
	}
	if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, L"文書を読み込み中…");
}

void CEditWnd::NotifyRealtimeFilterDocumentLoadFinished(CEditDoc* document)
{
	if (document != GetDocument()) return;
	if (m_bCSVTableMode) ScheduleCSVTableParse();
	if (m_bRealtimeFilterMode && m_bRealtimeFilterRestoreConditionsAfterLoad) {
		// Restore while the loading guard is active so control notifications do
		// not clear the append fingerprint cache before it can be validated.
		if (m_hwndRealtimeFilterInclude && ::IsWindow(m_hwndRealtimeFilterInclude))
			::SetWindowTextW(m_hwndRealtimeFilterInclude, m_strRealtimeFilterReloadInclude.c_str());
		if (m_hwndRealtimeFilterExclude && ::IsWindow(m_hwndRealtimeFilterExclude))
			::SetWindowTextW(m_hwndRealtimeFilterExclude, m_strRealtimeFilterReloadExclude.c_str());
		if (m_hwndRealtimeFilterLogic && ::IsWindow(m_hwndRealtimeFilterLogic))
			::SendMessageW(m_hwndRealtimeFilterLogic, CB_SETCURSEL, m_nRealtimeFilterReloadLogic, 0);
		if (m_hwndRealtimeFilterContext && ::IsWindow(m_hwndRealtimeFilterContext))
			::SendMessageW(m_hwndRealtimeFilterContext, CB_SETCURSEL, m_nRealtimeFilterReloadContext, 0);
		if (m_hwndRealtimeFilterCase && ::IsWindow(m_hwndRealtimeFilterCase))
			::SendMessageW(m_hwndRealtimeFilterCase, BM_SETCHECK,
				m_bRealtimeFilterReloadCaseSensitive ? BST_CHECKED : BST_UNCHECKED, 0);
		if (m_hwndRealtimeFilterRegex && ::IsWindow(m_hwndRealtimeFilterRegex))
			::SendMessageW(m_hwndRealtimeFilterRegex, BM_SETCHECK,
				m_bRealtimeFilterReloadRegex ? BST_CHECKED : BST_UNCHECKED, 0);
		if (m_hwndRealtimeFilterAutoScroll && ::IsWindow(m_hwndRealtimeFilterAutoScroll))
			::SendMessageW(m_hwndRealtimeFilterAutoScroll, BM_SETCHECK,
				m_bRealtimeFilterReloadAutoScroll ? BST_CHECKED : BST_UNCHECKED, 0);
		m_bRealtimeFilterAutoScroll = m_bRealtimeFilterReloadAutoScroll;
		m_bRealtimeFilterRestoreConditionsAfterLoad = false;
	}
	// Add Start 2026-12-11 Codex: Resume an existing filter after external reload.
	// A completed result supplies the prefix cache; changed or truncated content
	// is detected by ContinueRealtimeFilterScan and safely triggers a full scan.
	const bool resumeFilterAfterReload = m_bRealtimeFilterMode && m_bRealtimeFilterAppendCachePending;
	// Add End 2026-12-11 Codex
	m_bRealtimeFilterDocumentLoading = false;
	InvalidateRealtimeFilterResults(m_bRealtimeFilterAppendCachePending);
	// Add Start 2026-12-11 Codex: Do not require another manual search after a reload.
	if (resumeFilterAfterReload) StartRealtimeFilterScan();
	// Add End 2026-12-11 Codex
}

void CEditWnd::CloseRealtimeFilter(bool refreshLayout)
{
	if (!m_bRealtimeFilterMode) return;
	m_bRealtimeFilterMode = false;
	m_bRealtimeFilterButtonOn = false;
	m_bRealtimeFilterDocumentLoading = false;
	m_bRealtimeFilterRestoreConditionsAfterLoad = false;
	m_bRealtimeFilterScanActive = false;
	::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
	if (m_pRealtimeFilterService) m_pRealtimeFilterService->Cancel();
	++m_uRealtimeFilterToken;
	m_bRealtimeFilterBatchInFlight = false;
	m_bRealtimeFilterHasPendingBatch = false;
	m_pRealtimeFilterScanLine = nullptr;
	m_vRealtimeFilterPendingBatch.clear();
	m_vRealtimeFilterLineIndex.clear();
	m_vRealtimeFilterLineFingerprints.clear();
	m_vRealtimeFilterMatches.clear();
	m_vRealtimeFilterVisibleRanges.clear();
	if (GetDocument()) GetDocument()->m_cLayoutMgr.SetRealtimeFilterVisibleRanges({}, false);
	m_vRealtimeFilterAppendCacheFingerprints.clear();
	m_vRealtimeFilterAppendCacheMatches.clear();
	m_bRealtimeFilterAppendCachePending = false;
	m_bRealtimeFilterAppendCacheActive = false;
	if (m_hwndRealtimeFilterBar) ::ShowWindow(m_hwndRealtimeFilterBar, SW_HIDE);
	for (int id = IDC_REALTIME_FILTER_INCLUDE_LABEL; id <= IDC_REALTIME_FILTER_MARK; ++id) {
		if (HWND control = ::GetDlgItem(m_hwndRealtimeFilterBar, id)) ::ShowWindow(control, SW_HIDE);
	}
	if (m_hwndRealtimeFilterList) {
		ListView_SetItemCountEx(m_hwndRealtimeFilterList, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
		::ShowWindow(m_hwndRealtimeFilterList, SW_HIDE);
	}
	if (m_cSplitterWnd.GetHwnd()) ::ShowWindow(m_cSplitterWnd.GetHwnd(), SW_SHOW);
	if (refreshLayout) {
		RECT client{};
		::GetClientRect(GetHwnd(), &client);
		OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
		GetActiveView().SetFocus();
		GetActiveView().AdjustScrollBars();
	}
	m_cToolbar.UpdateToolbar();
}

void CEditWnd::InvalidateRealtimeFilterResults(bool keepAppendCache)
{
	if (!m_bRealtimeFilterMode) return;
	if (!keepAppendCache) {
		m_vRealtimeFilterAppendCacheFingerprints.clear();
		m_vRealtimeFilterAppendCacheMatches.clear();
		m_bRealtimeFilterAppendCachePending = false;
		m_bRealtimeFilterAppendCacheActive = false;
	}
	::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
	if (m_pRealtimeFilterService) m_pRealtimeFilterService->Cancel();
	++m_uRealtimeFilterToken;
	m_bRealtimeFilterBatchInFlight = false;
	m_bRealtimeFilterHasPendingBatch = false;
	m_bRealtimeFilterScanComplete = false;
	m_pRealtimeFilterScanLine = nullptr;
	m_vRealtimeFilterPendingBatch.clear();
	m_vRealtimeFilterLineIndex.clear();
	m_vRealtimeFilterLineFingerprints.clear();
	m_vRealtimeFilterMatches.clear();
	m_vRealtimeFilterVisibleRanges.clear();
	const bool wasFiltered = GetDocument() && GetDocument()->m_cLayoutMgr.IsRealtimeFilterActive();
	if (GetDocument()) GetDocument()->m_cLayoutMgr.SetRealtimeFilterVisibleRanges({}, false);
	if (wasFiltered) {
		GetActiveView().Redraw();
		GetActiveView().AdjustScrollBars();
	}
	if (m_hwndRealtimeFilterList) {
		ListView_SetItemCountEx(m_hwndRealtimeFilterList, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
		::InvalidateRect(m_hwndRealtimeFilterList, nullptr, TRUE);
	}
	m_bRealtimeFilterScanActive = false;
	if (m_hwndRealtimeFilterRun) {
		::EnableWindow(m_hwndRealtimeFilterRun, !m_bRealtimeFilterDocumentLoading);
		::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
	}
	if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
	if (m_hwndRealtimeFilterStats) {
		::SetWindowTextW(m_hwndRealtimeFilterStats, m_bRealtimeFilterDocumentLoading
			? L"文書を読み込み中…" : L"条件を設定して［検索実行］を押してください。");
	}
	m_cToolbar.UpdateToolbar();
	// Filtering is deliberately manual: edits only invalidate the result and
	// restore all source rows. The worker starts from the Search button only.
}

void CEditWnd::ContinueRealtimeFilterScan()
{
	if (!m_bRealtimeFilterMode || !GetDocument() || !m_pRealtimeFilterService) return;
	if (GetDocument()->m_uCurlSyntaxVersion != m_uRealtimeFilterDocumentVersion) {
		InvalidateRealtimeFilterResults();
		return;
	}
	if (m_bRealtimeFilterBatchInFlight) return;
	if (!m_bRealtimeFilterHasPendingBatch) {
		std::vector<textfilter::Line> batch;
		const auto started = std::chrono::steady_clock::now();
		try {
			while (m_pRealtimeFilterScanLine && batch.size() < 2048 &&
				std::chrono::steady_clock::now() - started < std::chrono::milliseconds(4)) {
				const CDocLine* line = m_pRealtimeFilterScanLine;
				const std::size_t lineNumber = m_vRealtimeFilterLineIndex.size();
				const CLogicInt lineLength = line->GetLengthWithoutEOL();
				const std::wstring_view lineText(line->GetPtr(),
					lineLength > CLogicInt(0) ? static_cast<std::size_t>(lineLength) : 0u);
				const std::uint64_t fingerprint = textfilter::FingerprintLine(lineText, line->GetEol().IsValid());
				if (m_bRealtimeFilterAppendCacheActive &&
					lineNumber < m_vRealtimeFilterAppendCacheFingerprints.size() &&
					fingerprint != m_vRealtimeFilterAppendCacheFingerprints[lineNumber]) {
					// The reloaded document was edited or truncated, not merely appended.
					// No batch was sent while validating the old prefix, so restarting at
					// line zero is safe and produces a complete result set.
					m_bRealtimeFilterAppendCacheActive = false;
					m_bRealtimeFilterAppendCachePending = false;
					m_vRealtimeFilterAppendCacheFingerprints.clear();
					m_vRealtimeFilterAppendCacheMatches.clear();
					m_vRealtimeFilterLineIndex.clear();
					m_vRealtimeFilterLineFingerprints.clear();
					m_vRealtimeFilterMatches.clear();
					m_nRealtimeFilterScannedLines = 0;
					m_pRealtimeFilterScanLine = GetDocument()->m_cDocLineMgr.GetDocLineTop();
					::SetTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN, 1, nullptr);
					return;
				}

				m_vRealtimeFilterLineIndex.push_back(line);
				m_vRealtimeFilterLineFingerprints.push_back(fingerprint);
				m_pRealtimeFilterScanLine = line->GetNextLine();

				if (m_bRealtimeFilterAppendCacheActive &&
					lineNumber < m_vRealtimeFilterAppendCacheFingerprints.size()) {
					// Prefix line already validated; reuse its previous match result.
					++m_nRealtimeFilterScannedLines;
					continue;
				}
				if (m_bRealtimeFilterAppendCacheActive) {
					// The entire old document matched by fingerprint. Keep its matches,
					// then send only newly appended lines to the worker.
					m_vRealtimeFilterMatches = std::move(m_vRealtimeFilterAppendCacheMatches);
					m_vRealtimeFilterAppendCacheFingerprints.clear();
					m_vRealtimeFilterAppendCacheMatches.clear();
					m_bRealtimeFilterAppendCacheActive = false;
					m_bRealtimeFilterAppendCachePending = false;
				}
				batch.push_back({ lineNumber, std::wstring(lineText) });
			}
		} catch (...) {
			::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
			m_pRealtimeFilterService->Cancel();
			m_bRealtimeFilterScanActive = false;
			m_bRealtimeFilterScanComplete = false;
			m_bRealtimeFilterBatchInFlight = false;
			m_bRealtimeFilterHasPendingBatch = false;
			if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
			if (m_hwndRealtimeFilterRun) {
				::EnableWindow(m_hwndRealtimeFilterRun, TRUE);
				::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
			}
			if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, L"メモリ不足でフィルターを中断しました。");
			SendStatusMessage(L"メモリ不足でフィルターを中断しました。");
			return;
		}
		if (m_bRealtimeFilterAppendCacheActive && !m_pRealtimeFilterScanLine) {
			if (m_vRealtimeFilterLineIndex.size() < m_vRealtimeFilterAppendCacheFingerprints.size()) {
				// A shorter reload is not an append. Restart with a full scan.
				m_bRealtimeFilterAppendCacheActive = false;
				m_bRealtimeFilterAppendCachePending = false;
				m_vRealtimeFilterAppendCacheFingerprints.clear();
				m_vRealtimeFilterAppendCacheMatches.clear();
				m_vRealtimeFilterLineIndex.clear();
				m_vRealtimeFilterLineFingerprints.clear();
				m_vRealtimeFilterMatches.clear();
				m_nRealtimeFilterScannedLines = 0;
				m_pRealtimeFilterScanLine = GetDocument()->m_cDocLineMgr.GetDocLineTop();
				::SetTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN, 1, nullptr);
				return;
			}
			// Exact same content after reload: reuse every match and publish an
			// empty final batch so the UI can finish normally.
			m_vRealtimeFilterMatches = std::move(m_vRealtimeFilterAppendCacheMatches);
			m_vRealtimeFilterAppendCacheFingerprints.clear();
			m_vRealtimeFilterAppendCacheMatches.clear();
			m_bRealtimeFilterAppendCacheActive = false;
			m_bRealtimeFilterAppendCachePending = false;
		}
		if (batch.empty() && m_pRealtimeFilterScanLine && m_bRealtimeFilterAppendCacheActive) {
			const std::wstring progress = L"一致 " + std::to_wstring(m_vRealtimeFilterAppendCacheMatches.size()) +
				L" 行 / 確認済み " + std::to_wstring(m_nRealtimeFilterScannedLines) + L" / 全 " +
				std::to_wstring(m_nRealtimeFilterTotalLines) + L" 行";
			if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, progress.c_str());
			::SetTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN, 1, nullptr);
			return;
		}
		m_vRealtimeFilterPendingBatch = std::move(batch);
		m_bRealtimeFilterPendingBatchFinal = m_pRealtimeFilterScanLine == nullptr;
		m_bRealtimeFilterHasPendingBatch = true;
	}
	if (m_pRealtimeFilterService->Submit(m_uRealtimeFilterToken,
		std::move(m_vRealtimeFilterPendingBatch), m_bRealtimeFilterPendingBatchFinal)) {
		m_vRealtimeFilterPendingBatch.clear();
		m_bRealtimeFilterHasPendingBatch = false;
		m_bRealtimeFilterBatchInFlight = true;
		if (m_bRealtimeFilterPendingBatchFinal) ::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
	} else {
		::SetTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN, 10, nullptr);
	}
}

void CEditWnd::AcceptRealtimeFilterResult()
{
	std::optional<textfilter::BatchResult> result;
	{
		std::lock_guard<std::mutex> lock(m_realtimeFilterMailboxMutex);
		result.swap(m_realtimeFilterMailbox);
	}
	if (!result || !m_bRealtimeFilterMode || !GetDocument() ||
		result->requestToken != m_uRealtimeFilterToken ||
		result->documentVersion != GetDocument()->m_uCurlSyntaxVersion) return;
	m_bRealtimeFilterBatchInFlight = false;
	if (result->failed) {
		m_bRealtimeFilterScanComplete = false;
		m_bRealtimeFilterScanActive = false;
		if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
		if (m_hwndRealtimeFilterRun) ::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
		::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
		if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, result->error.c_str());
		SendStatusMessage(result->error.c_str());
		return;
	}
	const std::size_t previouslyScannedLines = m_nRealtimeFilterScannedLines;
	m_nRealtimeFilterScannedLines += result->scannedLines;
	try {
		m_vRealtimeFilterMatches.insert(m_vRealtimeFilterMatches.end(),
			result->matchingLines.begin(), result->matchingLines.end());
	} catch (...) {
		m_bRealtimeFilterScanComplete = false;
		m_bRealtimeFilterScanActive = false;
		if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
		if (m_hwndRealtimeFilterRun) ::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
		::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
		if (m_pRealtimeFilterService) m_pRealtimeFilterService->Cancel();
		if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, L"結果を保存できるメモリがありません。");
		SendStatusMessage(L"結果を保存できるメモリがありません。");
		return;
	}
	m_bRealtimeFilterScanComplete = result->finalBatch;
	m_bRealtimeFilterScanActive = !result->finalBatch;
	if (m_bRealtimeFilterScanActive) {
		if (m_hwndRealtimeFilterRun) ::ShowWindow(m_hwndRealtimeFilterRun, SW_HIDE);
		if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_SHOW);
	} else {
		if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
		if (m_hwndRealtimeFilterRun) ::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
		// Restore focus after hiding the focused Cancel button so the criteria
		// remain editable and can be run again immediately.
		if (m_hwndRealtimeFilterBar && ::IsWindowVisible(m_hwndRealtimeFilterBar) &&
			m_hwndRealtimeFilterInclude && ::IsWindowEnabled(m_hwndRealtimeFilterInclude)) {
			::SetFocus(m_hwndRealtimeFilterInclude);
		}
	}
	try {
		const std::size_t contextRows = GetRealtimeFilterContextRows(m_hwndRealtimeFilterContext);
		m_vRealtimeFilterVisibleRanges = textfilter::BuildVisibleRanges(m_vRealtimeFilterMatches,
			m_nRealtimeFilterTotalLines, contextRows);
	} catch (...) {
		m_vRealtimeFilterVisibleRanges.clear();
		m_bRealtimeFilterScanComplete = false;
		m_bRealtimeFilterScanActive = false;
		if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
		if (m_hwndRealtimeFilterRun) ::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
		::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
		if (m_pRealtimeFilterService) m_pRealtimeFilterService->Cancel();
		ListView_SetItemCountEx(m_hwndRealtimeFilterList, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
		::InvalidateRect(m_hwndRealtimeFilterList, nullptr, TRUE);
		if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, L"表示範囲を作成できるメモリがありません。");
		SendStatusMessage(L"表示範囲を作成できるメモリがありません。");
		return;
	}
	const std::size_t visible = textfilter::CountVisibleLines(m_vRealtimeFilterVisibleRanges);
	const std::size_t publishQuantum = std::max<std::size_t>(1000, m_nRealtimeFilterTotalLines / 10);
	const bool publishSourceView = result->finalBatch ||
		m_nRealtimeFilterScannedLines / publishQuantum > previouslyScannedLines / publishQuantum;
	if (publishSourceView) {
		std::vector<std::pair<std::size_t, std::size_t>> displayRanges;
		try {
			displayRanges.reserve(m_vRealtimeFilterVisibleRanges.size());
			for (const auto& range : m_vRealtimeFilterVisibleRanges) displayRanges.emplace_back(range.first, range.last);
			GetDocument()->m_cLayoutMgr.SetRealtimeFilterVisibleRanges(displayRanges, true);
		} catch (...) {
			GetDocument()->m_cLayoutMgr.SetRealtimeFilterVisibleRanges({}, false);
			SendStatusMessage(L"フィルター表示範囲を適用できるメモリがありません。");
		}
		m_cToolbar.UpdateToolbar();
		GetActiveView().Redraw();
		GetActiveView().AdjustScrollBars();
	}
	ListView_SetItemCountEx(m_hwndRealtimeFilterList,
		static_cast<int>(std::min<std::size_t>(visible, static_cast<std::size_t>(std::numeric_limits<int>::max()))),
		LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
	::InvalidateRect(m_hwndRealtimeFilterList, nullptr, TRUE);
	if (result->finalBatch && m_bRealtimeFilterAutoScroll &&
		!m_vRealtimeFilterMatches.empty() && visible > 0) {
		// Navigate the editor itself; the legacy result ListView is intentionally
		// hidden and therefore cannot provide visible auto-scroll behavior.
		const std::size_t targetLine = m_vRealtimeFilterMatches.back();
		if (targetLine < m_vRealtimeFilterLineIndex.size() &&
			targetLine <= static_cast<std::size_t>(std::numeric_limits<Int>::max())) {
			CLayoutPoint targetPosition;
			GetDocument()->m_cLayoutMgr.LogicToLayout(
				CLogicPoint(CLogicInt(0), CLogicInt(static_cast<Int>(targetLine))),
				&targetPosition, CLayoutInt(0), false);
			GetActiveView().ScrollAtV(targetPosition.y);
		}
	}
	if (result->finalBatch) {
		const std::wstring stats = L"一致 " + std::to_wstring(m_vRealtimeFilterMatches.size()) +
			L" 行 / 表示 " + std::to_wstring(visible) + L" 行 / 全 " +
			std::to_wstring(m_vRealtimeFilterLineIndex.size()) + L" 行";
		if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, stats.c_str());
	} else {
		const std::wstring progress = L"一致 " + std::to_wstring(m_vRealtimeFilterMatches.size()) +
			L" 行 / 表示 " + std::to_wstring(visible) + L" 行 / 確認済み " +
			std::to_wstring(m_nRealtimeFilterScannedLines) + L" / 全 " +
			std::to_wstring(m_nRealtimeFilterTotalLines) + L" 行";
		if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, progress.c_str());
		::SetTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN, 1, nullptr);
	}
}

void CEditWnd::UpdateRealtimeFilterLayout()
{
	if (!m_bRealtimeFilterMode || !m_hwndRealtimeFilterList || !m_cSplitterWnd.GetHwnd()) return;
	::ShowWindow(m_hwndRealtimeFilterList, SW_HIDE);
}

void CEditWnd::ClearRealtimeFilterConditions()
{
	m_bRealtimeFilterButtonOn = false;
	if (m_hwndRealtimeFilterInclude) ::SetWindowTextW(m_hwndRealtimeFilterInclude, L"");
	if (m_hwndRealtimeFilterExclude) ::SetWindowTextW(m_hwndRealtimeFilterExclude, L"");
	if (m_hwndRealtimeFilterLogic) ::SendMessageW(m_hwndRealtimeFilterLogic, CB_SETCURSEL, 0, 0);
	if (m_hwndRealtimeFilterCase) ::SendMessageW(m_hwndRealtimeFilterCase, BM_SETCHECK, BST_UNCHECKED, 0);
	if (m_hwndRealtimeFilterRegex) ::SendMessageW(m_hwndRealtimeFilterRegex, BM_SETCHECK, BST_UNCHECKED, 0);
	if (m_hwndRealtimeFilterContext) ::SendMessageW(m_hwndRealtimeFilterContext, CB_SETCURSEL, 0, 0);
	InvalidateRealtimeFilterResults();
}

void CEditWnd::StartRealtimeFilterScan()
{
	if (!m_bRealtimeFilterMode || m_bRealtimeFilterDocumentLoading || !GetDocument() || m_bRealtimeFilterScanActive) return;
	m_bRealtimeFilterScanActive = true;
	if (m_hwndRealtimeFilterRun) ::ShowWindow(m_hwndRealtimeFilterRun, SW_HIDE);
	if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_SHOW);
	if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, L"検索中…");
	try {
		if (!m_pRealtimeFilterService) m_pRealtimeFilterService = std::make_unique<textfilter::Service>();
		textfilter::Options options;
		auto readTerms = [](HWND edit) {
			const int length = ::GetWindowTextLengthW(edit);
			std::wstring value(static_cast<std::size_t>(std::max(0, length)) + 1, L'\0');
			::GetWindowTextW(edit, value.data(), length + 1);
			value.resize(static_cast<std::size_t>(std::max(0, length)));
			return textfilter::ParseTerms(value);
		};
		options.includeTerms = readTerms(m_hwndRealtimeFilterInclude);
		options.excludeTerms = readTerms(m_hwndRealtimeFilterExclude);
		if (options.includeTerms.empty() && options.excludeTerms.empty()) {
			ClearRealtimeFilterConditions();
			return;
		}
		m_bRealtimeFilterButtonOn = true;
		m_cToolbar.UpdateToolbar();
		options.logic = ::SendMessageW(m_hwndRealtimeFilterLogic, CB_GETCURSEL, 0, 0) == 1
			? textfilter::Logic::Or : textfilter::Logic::And;
		options.caseSensitive = ::SendMessageW(m_hwndRealtimeFilterCase, BM_GETCHECK, 0, 0) == BST_CHECKED;
		options.regularExpression = ::SendMessageW(m_hwndRealtimeFilterRegex, BM_GETCHECK, 0, 0) == BST_CHECKED;
		options.regexDllPath = GetDllShareData().m_Common.m_sSearch.m_szRegexpLib;
		options.contextRows = GetRealtimeFilterContextRows(m_hwndRealtimeFilterContext);
		m_uRealtimeFilterDocumentVersion = GetDocument()->m_uCurlSyntaxVersion;
		m_nRealtimeFilterTotalLines = static_cast<std::size_t>(std::max<CLogicInt>(0, GetDocument()->m_cDocLineMgr.GetLineCount()));
		m_nRealtimeFilterScannedLines = 0;
		m_pRealtimeFilterScanLine = GetDocument()->m_cDocLineMgr.GetDocLineTop();
		m_vRealtimeFilterLineIndex.clear();
		m_vRealtimeFilterLineFingerprints.clear();
		m_vRealtimeFilterMatches.clear();
		m_vRealtimeFilterVisibleRanges.clear();
		m_bRealtimeFilterAppendCacheActive = m_bRealtimeFilterAppendCachePending;
		m_bRealtimeFilterBatchInFlight = false;
		m_bRealtimeFilterHasPendingBatch = false;
		m_bRealtimeFilterScanComplete = false;
		const std::uint64_t token = m_uRealtimeFilterToken;
		const HWND resultWindow = GetHwnd();
		m_pRealtimeFilterService->Begin(token, m_uRealtimeFilterDocumentVersion, std::move(options),
			[this, resultWindow](textfilter::BatchResult result) {
				{
					std::lock_guard<std::mutex> lock(m_realtimeFilterMailboxMutex);
					m_realtimeFilterMailbox = std::move(result);
				}
				if (!::PostMessage(resultWindow, MYWM_REALTIME_FILTER_RESULT, 0, 0)) {
					std::lock_guard<std::mutex> lock(m_realtimeFilterMailboxMutex);
					m_realtimeFilterMailbox.reset();
				}
			});
		::SetTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN, 1, nullptr);
	} catch (...) {
		m_bRealtimeFilterScanActive = false;
		if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
		if (m_hwndRealtimeFilterRun) ::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
		if (m_hwndRealtimeFilterStats) ::SetWindowTextW(m_hwndRealtimeFilterStats, L"フィルターを開始できませんでした。");
		SendStatusMessage(L"フィルターを開始できませんでした。");
	}
}

void CEditWnd::ToggleCSVTableMode()
{
	if (m_bCSVTableMode) {
		::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
		FinishCSVCellEdit(true);
		m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
		m_nCSVSortPendingSourceRow = -1;
		m_uCSVValidationPendingOffset = static_cast<std::size_t>(-1);
		::KillTimer(GetHwnd(), IDT_CSV_SELECTION_STATS);
		m_bCSVTableMode = false;
		m_nCSVSelectedColumn = -1;
		++m_uCSVQueryGeneration;
		if (m_pCSVTableQueryService) m_pCSVTableQueryService->Cancel();
		if (m_pCSVValidationService) m_pCSVValidationService->Cancel();
		m_bCSVValidationListActive = false;
		m_bCSVValidationStale = false;
		m_bCSVValidationHasResult = false;
		m_vCSVValidationDiagnostics.clear();
		RefreshCurlSyntaxErrorList();
		if (m_hwndCSVTable) ::ShowWindow(m_hwndCSVTable, SW_HIDE);
		if (m_cSplitterWnd.GetHwnd()) ::ShowWindow(m_cSplitterWnd.GetHwnd(), SW_SHOW);
		m_vCSVTableViewRows.clear();
		m_bCSVTableViewOrderIdentity = true;
		GetActiveView().SetFocus();
		m_cToolbar.UpdateToolbar();
		RefreshCSVOperationsDialog();
		return;
	}
	if (!enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CSVTable)) return;
	if (!GetDocument() || !m_cSplitterWnd.GetHwnd()) return;
	if (!m_hwndCSVTable) {
		INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_LISTVIEW_CLASSES };
		::InitCommonControlsEx(&controls);
		m_hwndCSVTable = ::CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
			WS_CHILD | WS_CLIPSIBLINGS | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS,
			0, 0, 0, 0, GetHwnd(), nullptr, CEditApp::getInstance()->GetAppInstance(), nullptr);
		if (!m_hwndCSVTable) {
			SendStatusMessage(L"CSVテーブルを作成できませんでした。");
			return;
		}
		::SetWindowSubclass(m_hwndCSVTable, &CEditWnd::CSVTableProc, 1, reinterpret_cast<DWORD_PTR>(this));
		ListView_SetExtendedListViewStyle(m_hwndCSVTable,
			LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
		::SendMessage(m_hwndCSVTable, WM_SETFONT,
			reinterpret_cast<WPARAM>(::GetStockObject(DEFAULT_GUI_FONT)), FALSE);
	}
	m_bCSVTableMode = true;
	m_nCSVSelectedColumn = -1;
	UpdateCSVTableFont();
	::ShowWindow(m_cSplitterWnd.GetHwnd(), SW_HIDE);
	::ShowWindow(m_hwndCSVTable, SW_SHOW);
	UpdateCSVTableLayout();
	::SetFocus(m_hwndCSVTable);
	ScheduleCSVTableParse();
	m_cToolbar.UpdateToolbar();
	RefreshCSVOperationsDialog();
}

void CEditWnd::RunCSVCheck()
{
	if (!enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CSVTable)) return;
	if (!m_bCSVTableMode) {
		SendStatusMessage(L"CSVテーブル表示に切り替えてから CSV チェックを実行してください。");
		return;
	}
	if (m_bCSVValidationListActive && m_bCurlSyntaxErrorListVisible) {
		m_bCSVValidationListActive = false;
		m_bCurlSyntaxErrorListVisible = false;
		// A pending validation result is no longer needed once the panel is
		// closed. Cancel it so a fast second click starts a fresh, visible run.
		if (m_bCSVValidationStale && m_pCSVValidationService) m_pCSVValidationService->Cancel();
		if (m_hwndCurlSyntaxErrorSummary) ::ShowWindow(m_hwndCurlSyntaxErrorSummary, SW_HIDE);
		if (m_hwndCurlSyntaxErrorList) ::ShowWindow(m_hwndCurlSyntaxErrorList, SW_HIDE);
		RECT client{};
		::GetClientRect(GetHwnd(), &client);
		OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
		return;
	}
	const CEditDoc* currentDocument = GetDocument();
	if (!m_bCSVValidationListActive && m_bCSVValidationHasResult && !m_bCSVValidationStale &&
		currentDocument && m_uCSVValidationVersion == currentDocument->m_uCurlSyntaxVersion) {
		m_bCSVValidationListActive = true;
		CreateCurlSyntaxErrorList();
		if (!m_hwndCurlSyntaxErrorList) return;
		m_bCurlSyntaxErrorListVisible = true;
		if (m_hwndCurlSyntaxErrorSummary) ::ShowWindow(m_hwndCurlSyntaxErrorSummary, SW_SHOW);
		::ShowWindow(m_hwndCurlSyntaxErrorList, SW_SHOW);
		RefreshCurlSyntaxErrorList();
		RECT client{};
		::GetClientRect(GetHwnd(), &client);
		OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
		return;
	}
	if (!m_csvTableSnapshot || !GetDocument() ||
		m_csvTableSnapshot->DocumentVersion() != GetDocument()->m_uCurlSyntaxVersion) {
		SendStatusMessage(L"CSV テーブルの解析が完了してから実行してください。");
		return;
	}
	try {
		if (!m_pCSVValidationService) m_pCSVValidationService = std::make_unique<csvtable::CSVValidationService>();
	} catch (...) {
		SendStatusMessage(L"CSV チェックを開始できませんでした。");
		return;
	}
	m_bCSVValidationListActive = true;
	m_bCSVValidationStale = true;
	CreateCurlSyntaxErrorList();
	if (!m_hwndCurlSyntaxErrorList) return;
	m_bCurlSyntaxErrorListVisible = true;
	if (m_hwndCurlSyntaxErrorSummary) ::ShowWindow(m_hwndCurlSyntaxErrorSummary, SW_SHOW);
	::ShowWindow(m_hwndCurlSyntaxErrorList, SW_SHOW);
	RefreshCurlSyntaxErrorList();
	RECT client{};
	::GetClientRect(GetHwnd(), &client);
	OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
	CEditDoc* document = GetDocument();
	const std::uint64_t documentId = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(document));
	const HWND resultWindow = GetHwnd();
	try {
		csvtable::ValidationOptions options;
		options.hasHeader = m_bCSVHasHeader;
		m_pCSVValidationService->Schedule(documentId, m_csvTableSnapshot, std::move(options),
			[this, resultWindow](csvtable::ValidationResult result) {
				{
					std::lock_guard<std::mutex> lock(m_csvValidationMailboxMutex);
					m_csvValidationMailbox = std::move(result);
				}
				if (!::PostMessage(resultWindow, MYWM_CSV_VALIDATION_RESULT, 0, 0)) {
					std::lock_guard<std::mutex> lock(m_csvValidationMailboxMutex);
					m_csvValidationMailbox.reset();
				}
			});
	} catch (...) {
		m_bCSVValidationStale = false;
		SendStatusMessage(L"CSV チェック要求を作成できませんでした。");
	}
}

void CEditWnd::AcceptCSVValidationResult()
{
	std::optional<csvtable::ValidationResult> result;
	{
		std::lock_guard<std::mutex> lock(m_csvValidationMailboxMutex);
		result.swap(m_csvValidationMailbox);
	}
	if (!m_bCSVTableMode || !m_bCSVValidationListActive || !result) return;
	const CEditDoc* document = GetDocument();
	const std::uint64_t documentId = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(document));
	if (!document || result->documentId != documentId ||
		result->documentVersion != document->m_uCurlSyntaxVersion || !m_csvTableSnapshot ||
		result->documentVersion != m_csvTableSnapshot->DocumentVersion()) return;
	if (result->failed) {
		m_bCSVValidationStale = false;
		m_bCSVValidationHasResult = false;
		m_vCSVValidationDiagnostics.clear();
		SendStatusMessage(L"CSV チェックに失敗しました。");
	} else {
		m_bCSVValidationStale = false;
		m_bCSVValidationHasResult = true;
		m_uCSVValidationVersion = result->documentVersion;
		m_vCSVValidationDiagnostics = std::move(result->diagnostics);
	}
	RefreshCurlSyntaxErrorList();
	RefreshCSVOperationsDialog();
}

void CEditWnd::SetCSVDelimiter(wchar_t delimiter, bool autoDetect)
{
	if (delimiter == L'"' || delimiter == L'\r' || delimiter == L'\n' || delimiter == L'\0') return;
	m_chCSVDelimiter = delimiter;
	m_bCSVAutoDetectDelimiter = autoDetect;
	auto& settings = csvtable::GetUserSettings();
	settings.delimiter = delimiter;
	settings.autoDetectDelimiter = autoDetect;
	const HWND tray = GetDllShareData().m_sHandles.m_hwndTray;
	if (::IsWindow(tray)) {
		::PostMessageW(tray, MYWM_SAVE_ENHANCEMENT_SETTINGS,
			static_cast<WPARAM>(enhancementtoolbar::GetVisibilityMask()),
			static_cast<LPARAM>(enhancementtoolbar::GetEnabledMask()));
	}
	if (m_bCSVValidationListActive || m_bCSVValidationHasResult) {
		m_bCSVValidationStale = true;
		if (m_pCSVValidationService) m_pCSVValidationService->Cancel();
		RefreshCurlSyntaxErrorList();
	}
	if (m_bCSVTableMode) ScheduleCSVTableParse();
	RefreshCSVOperationsDialog();
}

void CEditWnd::ToggleCSVHeader()
{
	m_bCSVHasHeader = !m_bCSVHasHeader;
	csvtable::GetUserSettings().hasHeader = m_bCSVHasHeader;
	if (!m_bCSVTableMode || !m_csvTableSnapshot) return;
	if (m_bCSVValidationListActive || m_bCSVValidationHasResult) {
		m_bCSVValidationStale = true;
		if (m_pCSVValidationService) m_pCSVValidationService->Cancel();
		RefreshCurlSyntaxErrorList();
	}
	try {
		m_csvTableModel = std::make_unique<csvtable::CSVTableModel>(m_csvTableSnapshot, m_bCSVHasHeader);
		++m_uCSVTableModelGeneration;
	} catch (...) {
		m_bCSVHasHeader = !m_bCSVHasHeader;
		csvtable::GetUserSettings().hasHeader = m_bCSVHasHeader;
		SendStatusMessage(L"CSV のヘッダー設定を切り替えられませんでした。");
		return;
	}
	m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
	PopulateCSVTableColumns();
	ScheduleCSVTableQuery();
}

void CEditWnd::ScheduleCSVTableParse()
{
	if (!m_bCSVTableMode || !GetDocument()) return;
	m_nCSVOptimisticSourceRow = m_nCSVOptimisticSubItem = -1;
	m_strCSVOptimisticCellValue.clear();
	const CEditDoc* document = GetDocument();
	const std::uint64_t documentVersion = document->m_uCurlSyntaxVersion;
	const std::uintptr_t documentIdentity = reinterpret_cast<std::uintptr_t>(document);
	csvtable::ParseOptions options;
	options.delimiter = m_chCSVDelimiter;
	options.autoDetectDelimiter = m_bCSVAutoDetectDelimiter;

	// A paused scan or worker parse already owns this exact document version.
	// Resume it instead of restarting the source walk.
	if (m_uCSVTableSnapshotVersion == documentVersion &&
		m_uCSVTableScanDocumentIdentity == documentIdentity) {
		if (m_bCSVTableParseInFlight) {
			RefreshCSVOperationsDialog();
			return;
		}
		if (m_pCSVTableSnapshotScanLine) {
			if (!::SetTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT, CSV_SNAPSHOT_TIMER_INTERVAL_MS, nullptr)) {
				SendStatusMessage(L"CSV データの読み込みを継続できませんでした。");
			}
			RefreshCSVOperationsDialog();
			return;
		}
	}

	const bool cachedSourceIsCurrent = m_csvTableSnapshot &&
		m_uCSVTableSnapshotDocumentIdentity == documentIdentity &&
		m_csvTableSnapshot->DocumentVersion() == documentVersion;
	if (cachedSourceIsCurrent) {
		const csvtable::ParseOptions cachedOptions = m_csvTableSnapshot->Options();
		const bool parseOptionsMatch = cachedOptions.autoDetectDelimiter == options.autoDetectDelimiter &&
			(options.autoDetectDelimiter || cachedOptions.delimiter == options.delimiter);
		::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
		++m_uCSVQueryGeneration;
		if (m_pCSVTableQueryService) m_pCSVTableQueryService->Cancel();
		m_vCSVTableViewRows.clear();
		m_bCSVTableViewOrderIdentity = true;
		if (m_hwndCSVTable) ListView_SetItemCountEx(m_hwndCSVTable, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
		if (parseOptionsMatch) {
			if (!m_csvTableModel || m_csvTableModel->HasHeader() != m_bCSVHasHeader) {
				try {
					m_csvTableModel = std::make_unique<csvtable::CSVTableModel>(m_csvTableSnapshot, m_bCSVHasHeader);
					++m_uCSVTableModelGeneration;
					PopulateCSVTableColumns();
				} catch (...) {
					m_csvTableModel.reset();
					++m_uCSVTableModelGeneration;
					SendStatusMessage(L"CSV テーブルを再利用できませんでした。");
					RefreshCSVOperationsDialog();
					return;
				}
			}
			if (m_bCSVTableMode && m_csvTableModel) ScheduleCSVTableQuery();
			RefreshCSVOperationsDialog();
			return;
		}

		m_csvTableModel.reset();
		++m_uCSVTableModelGeneration;
		m_uCSVTableSnapshotVersion = documentVersion;
		m_uCSVTableScanDocumentIdentity = documentIdentity;
		m_strCSVTableSnapshotText.clear();
		m_pCSVTableSnapshotScanLine = nullptr;
		m_nCSVTableSnapshotLineOffset = 0;
		SubmitCSVTableParseSnapshot(m_csvTableSnapshot);
		RefreshCSVOperationsDialog();
		return;
	}

	::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
	++m_uCSVQueryGeneration;
	if (m_pCSVTableQueryService) m_pCSVTableQueryService->Cancel();
	if (m_pCSVTableParseService) m_pCSVTableParseService->Cancel();
	++m_uCSVTableParseRequestGeneration;
	m_bCSVTableParseInFlight = false;
	m_csvTableModel.reset();
	++m_uCSVTableModelGeneration;
	m_csvTableSnapshot.reset();
	m_uCSVTableSnapshotDocumentIdentity = 0;
	m_vCSVTableViewRows.clear();
	m_bCSVTableViewOrderIdentity = true;
	if (m_hwndCSVTable) ListView_SetItemCountEx(m_hwndCSVTable, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
	m_uCSVTableSnapshotVersion = documentVersion;
	m_uCSVTableScanDocumentIdentity = documentIdentity;
	m_pCSVTableSnapshotScanLine = document->m_cDocLineMgr.GetDocLineTop();
	m_nCSVTableSnapshotLineOffset = 0;
	m_strCSVTableSnapshotText.clear();
	if (!m_pCSVTableSnapshotScanLine) {
		SubmitCSVTableParseSnapshot();
		RefreshCSVOperationsDialog();
		return;
	}
	if (!::SetTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT, CSV_SNAPSHOT_TIMER_INTERVAL_MS, nullptr)) {
		m_pCSVTableSnapshotScanLine = nullptr;
		SendStatusMessage(L"CSV データの読み込みを開始できませんでした。");
	}
	RefreshCSVOperationsDialog();
}

void CEditWnd::ContinueCSVTableSnapshot()
{
	if (!m_bCSVTableMode || !GetDocument()) {
		::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
		m_pCSVTableSnapshotScanLine = nullptr;
		m_nCSVTableSnapshotLineOffset = 0;
		m_strCSVTableSnapshotText.clear();
		return;
	}
	if (GetDocument()->m_uCurlSyntaxVersion != m_uCSVTableSnapshotVersion) {
		ScheduleCSVTableParse();
		return;
	}
	const auto started = std::chrono::steady_clock::now();
	std::size_t processedLines = 0;
	try {
		while (m_pCSVTableSnapshotScanLine && processedLines < 2048 &&
			std::chrono::steady_clock::now() - started < CSV_SNAPSHOT_UI_BUDGET) {
			const CDocLine* line = m_pCSVTableSnapshotScanLine;
			const int lineLength = static_cast<int>(line->GetLengthWithEOL());
			if (lineLength < 0 || !csvtable::snapshot::AppendNextChunk(
				m_strCSVTableSnapshotText,
				line->GetPtr(),
				static_cast<std::size_t>(lineLength),
				m_nCSVTableSnapshotLineOffset,
				32768,
				static_cast<std::size_t>(std::numeric_limits<int>::max()))) {
				::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
				m_pCSVTableSnapshotScanLine = nullptr;
				m_nCSVTableSnapshotLineOffset = 0;
				m_strCSVTableSnapshotText.clear();
				if (m_pCSVTableParseService) m_pCSVTableParseService->Cancel();
				SendStatusMessage(L"文書が大きすぎるため CSV テーブル表示にできません。");
				return;
			}
			const std::size_t totalLineLength = static_cast<std::size_t>(lineLength);
			if (m_nCSVTableSnapshotLineOffset >= totalLineLength) {
				m_pCSVTableSnapshotScanLine = line->GetNextLine();
				m_nCSVTableSnapshotLineOffset = 0;
				++processedLines;
			}
		}
	} catch (...) {
		::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
		m_pCSVTableSnapshotScanLine = nullptr;
		m_nCSVTableSnapshotLineOffset = 0;
		m_strCSVTableSnapshotText.clear();
		if (m_pCSVTableParseService) m_pCSVTableParseService->Cancel();
		SendStatusMessage(L"CSV テーブル用のメモリを確保できませんでした。");
		return;
	}
	if (m_pCSVTableSnapshotScanLine) {
		if (!::SetTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT, CSV_SNAPSHOT_TIMER_INTERVAL_MS, nullptr)) {
			m_pCSVTableSnapshotScanLine = nullptr;
			m_nCSVTableSnapshotLineOffset = 0;
			m_strCSVTableSnapshotText.clear();
			if (m_pCSVTableParseService) m_pCSVTableParseService->Cancel();
			SendStatusMessage(L"CSV データの読み込みを継続できませんでした。");
		}
		return;
	}
	::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
	m_nCSVTableSnapshotLineOffset = 0;
	SubmitCSVTableParseSnapshot();
}

void CEditWnd::SubmitCSVTableParseSnapshot()
{
	SubmitCSVTableParseSnapshot({});
}

void CEditWnd::SubmitCSVTableParseSnapshot(std::shared_ptr<const csvtable::CSVTableSnapshot> sourceSnapshot)
{
	if (!m_bCSVTableMode || !GetDocument()) return;
	if (GetDocument()->m_uCurlSyntaxVersion != m_uCSVTableSnapshotVersion) {
		ScheduleCSVTableParse();
		return;
	}
	try {
		if (!m_pCSVTableParseService) m_pCSVTableParseService = std::make_unique<csvtable::CSVTableParseService>();
	} catch (...) {
		m_bCSVTableParseInFlight = false;
		m_strCSVTableSnapshotText.clear();
		SendStatusMessage(L"CSV テーブル解析を開始できませんでした。");
		return;
	}
	std::wstring text;
	if (!sourceSnapshot) text.swap(m_strCSVTableSnapshotText);
	csvtable::ParseOptions options;
	options.delimiter = m_chCSVDelimiter;
	options.autoDetectDelimiter = m_bCSVAutoDetectDelimiter;
	const std::uint64_t documentId = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(GetDocument()));
	const std::uint64_t version = m_uCSVTableSnapshotVersion;
	const std::uint64_t requestGeneration = ++m_uCSVTableParseRequestGeneration;
	const HWND resultWindow = GetHwnd();
	try {
		auto completion = [this, resultWindow, requestGeneration](csvtable::TableParseResult result) {
				{
					std::lock_guard<std::mutex> lock(m_csvTableMailboxMutex);
					m_csvTableMailbox = CSVTableParseMailboxItem{ requestGeneration, std::move(result) };
				}
				if (!::PostMessage(resultWindow, MYWM_CSV_TABLE_PARSE_RESULT, 0, 0)) {
					std::lock_guard<std::mutex> lock(m_csvTableMailboxMutex);
					m_csvTableMailbox.reset();
				}
			};
		m_bCSVTableParseInFlight = true;
		if (sourceSnapshot) {
			m_pCSVTableParseService->ScheduleFromSnapshot(documentId, version, std::move(sourceSnapshot),
				options, std::move(completion), true);
		} else {
			m_pCSVTableParseService->Schedule(documentId, version, std::move(text),
				options, std::move(completion), true);
		}
	} catch (...) {
		m_bCSVTableParseInFlight = false;
		SendStatusMessage(L"CSV テーブル解析要求を作成できませんでした。");
	}
}

void CEditWnd::ScheduleCSVTablePatchedSnapshot(const csvtable::TextEditPatch& patch,
	std::size_t sourceRow, std::size_t dataColumn, std::wstring value)
{
	if (!m_bCSVTableMode || !GetDocument() || !m_csvTableSnapshot || !patch.valid) return;
	const CEditDoc* document = GetDocument();
	const std::uint64_t documentVersion = document->m_uCurlSyntaxVersion;
	const std::uint64_t documentId = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(document));
	m_nCSVOptimisticSourceRow = static_cast<int>(sourceRow);
	m_nCSVOptimisticSubItem = static_cast<int>(dataColumn + 1);
	m_strCSVOptimisticCellValue = std::move(value);
	int displayRow = -1;
	if (m_bCSVTableViewOrderIdentity) {
		displayRow = static_cast<int>(sourceRow);
	} else {
		const auto visible = std::find(m_vCSVTableViewRows.begin(), m_vCSVTableViewRows.end(), sourceRow);
		if (visible != m_vCSVTableViewRows.end())
			displayRow = static_cast<int>(visible - m_vCSVTableViewRows.begin());
	}
	if (displayRow >= 0) ListView_RedrawItems(m_hwndCSVTable, displayRow, displayRow);
	::KillTimer(GetHwnd(), IDT_CSV_TABLE_SNAPSHOT);
	++m_uCSVQueryGeneration;
	if (m_pCSVTableQueryService) m_pCSVTableQueryService->Cancel();
	if (m_pCSVTableParseService) m_pCSVTableParseService->Cancel();
	++m_uCSVTableParseRequestGeneration;
	m_bCSVTableParseInFlight = false;
	m_pCSVTableSnapshotScanLine = nullptr;
	m_nCSVTableSnapshotLineOffset = 0;
	m_strCSVTableSnapshotText.clear();
	m_uCSVTableSnapshotVersion = documentVersion;
	m_uCSVTableScanDocumentIdentity = reinterpret_cast<std::uintptr_t>(document);
	try {
		if (!m_pCSVTableParseService) m_pCSVTableParseService = std::make_unique<csvtable::CSVTableParseService>();
		csvtable::ParseOptions options;
		options.delimiter = m_chCSVDelimiter;
		options.autoDetectDelimiter = m_bCSVAutoDetectDelimiter;
		const std::uint64_t requestGeneration = ++m_uCSVTableParseRequestGeneration;
		const HWND resultWindow = GetHwnd();
		auto completion = [this, resultWindow, requestGeneration](csvtable::TableParseResult result) {
			{
				std::lock_guard<std::mutex> lock(m_csvTableMailboxMutex);
				m_csvTableMailbox = CSVTableParseMailboxItem{ requestGeneration, std::move(result) };
			}
			if (!::PostMessage(resultWindow, MYWM_CSV_TABLE_PARSE_RESULT, 0, 0)) {
				std::lock_guard<std::mutex> lock(m_csvTableMailboxMutex);
				m_csvTableMailbox.reset();
			}
		};
		m_bCSVTableParseInFlight = true;
		m_pCSVTableParseService->SchedulePatchedFromSnapshot(documentId, documentVersion,
			m_csvTableSnapshot, patch, options, std::move(completion), true);
		SendStatusMessage(L"CSV セルを更新しています。");
		RefreshCSVOperationsDialog();
	} catch (...) {
		m_bCSVTableParseInFlight = false;
		SendStatusMessage(L"セル更新後の CSV 再解析を開始できませんでした。");
		ScheduleCSVTableParse();
	}
}

void CEditWnd::AcceptCSVTableParseResult()
{
	std::optional<CSVTableParseMailboxItem> mailbox;
	{
		std::lock_guard<std::mutex> lock(m_csvTableMailboxMutex);
		mailbox.swap(m_csvTableMailbox);
	}
	if (!mailbox || mailbox->requestGeneration != m_uCSVTableParseRequestGeneration) return;
	csvtable::TableParseResult result = std::move(mailbox->result);
	m_bCSVTableParseInFlight = false;
	m_nCSVOptimisticSourceRow = m_nCSVOptimisticSubItem = -1;
	m_strCSVOptimisticCellValue.clear();
	const CEditDoc* document = GetDocument();
	const std::uint64_t documentId = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(document));
	if (!document || result.documentId != documentId || result.documentVersion != document->m_uCurlSyntaxVersion) {
		if (m_bCSVTableMode) ScheduleCSVTableParse();
		return;
	}
	if (result.failed || !result.snapshot) {
		m_csvTableModel.reset();
		++m_uCSVTableModelGeneration;
		m_csvTableSnapshot.reset();
		m_uCSVTableSnapshotDocumentIdentity = 0;
		if (m_hwndCSVTable) ListView_SetItemCountEx(m_hwndCSVTable, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
		SendStatusMessage(L"CSV テーブルの解析に失敗しました。テキスト表示へ戻してください。");
		RefreshCSVOperationsDialog();
		return;
	}
	try {
		const std::size_t previousRowCount = m_csvTableModel
			? m_csvTableModel->RowCount() : static_cast<std::size_t>(-1);
		m_csvTableSnapshot = std::move(result.snapshot);
		m_uCSVTableSnapshotDocumentIdentity = documentId;
		m_uCSVTableSnapshotVersion = document->m_uCurlSyntaxVersion;
		m_uCSVTableScanDocumentIdentity = documentId;
		const csvtable::ParseOptions parsedOptions = m_csvTableSnapshot->Options();
		if (parsedOptions.autoDetectDelimiter != m_bCSVAutoDetectDelimiter ||
			(!m_bCSVAutoDetectDelimiter && parsedOptions.delimiter != m_chCSVDelimiter)) {
			m_csvTableModel.reset();
			++m_uCSVTableModelGeneration;
			if (m_bCSVTableMode) ScheduleCSVTableParse();
			else RefreshCSVOperationsDialog();
			return;
		}
		m_csvTableModel = std::make_unique<csvtable::CSVTableModel>(m_csvTableSnapshot, m_bCSVHasHeader);
		++m_uCSVTableModelGeneration;
		const auto previousFilterCount = m_vCSVFilters.size();
		m_vCSVFilters.erase(std::remove_if(m_vCSVFilters.begin(), m_vCSVFilters.end(),
			[this](const csvtable::Filter& filter) { return filter.column >= m_csvTableModel->ColumnCount(); }),
			m_vCSVFilters.end());
		if (previousFilterCount != m_vCSVFilters.size()) {
			SendStatusMessage(L"列構成が変わったため、一部の CSV フィルターを解除しました。");
		}
		m_vCSVSortKeys.erase(std::remove_if(m_vCSVSortKeys.begin(), m_vCSVSortKeys.end(),
			[this](const csvtable::SortKey& key) { return key.column >= m_csvTableModel->ColumnCount(); }),
			m_vCSVSortKeys.end());
		PopulateCSVTableColumns(previousRowCount == m_csvTableModel->RowCount());
	} catch (...) {
		m_csvTableModel.reset();
		++m_uCSVTableModelGeneration;
		m_csvTableSnapshot.reset();
		m_uCSVTableSnapshotDocumentIdentity = 0;
		if (m_hwndCSVTable) ListView_SetItemCountEx(m_hwndCSVTable, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
		SendStatusMessage(L"CSV テーブルの表示用メモリを確保できませんでした。テキスト表示へ戻してください。");
		RefreshCSVOperationsDialog();
		return;
	}
	const auto errorCount = m_csvTableSnapshot->Parsed().errors.size();
	if (errorCount != 0) {
		const std::wstring message = L"CSV 構文エラー " + std::to_wstring(errorCount) + L" 件。原文は保持されています。";
		SendStatusMessage(message.c_str());
	}
	if (!m_bCSVTableMode) {
		RefreshCSVOperationsDialog();
		return;
	}
	if (!m_vCSVSortKeys.empty() || !m_vCSVFilters.empty()) {
		ScheduleCSVTableQuery();
	} else if (m_nCSVPendingEditRow >= 0 && m_nCSVPendingEditColumn > 0) {
		const int row = m_nCSVPendingEditRow;
		const int column = m_nCSVPendingEditColumn;
		m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
		BeginCSVCellEdit(row, column);
	}
	RefreshCSVOperationsDialog();
}

void CEditWnd::ScheduleCSVTableQuery()
{
	if (!m_bCSVTableMode || !m_csvTableModel || !m_csvTableSnapshot || !GetDocument()) return;
	const std::uint64_t requestToken = ++m_uCSVQueryGeneration;
	if (m_vCSVSortKeys.empty() && m_vCSVFilters.empty()) {
		if (m_pCSVTableQueryService) m_pCSVTableQueryService->Cancel();
		const int changedSourceRow = m_nCSVSortPendingSourceRow;
		const int desiredRowCount = static_cast<int>(m_csvTableModel->RowCount());
		const bool redrawSingleEditedRow = m_bCSVTableViewOrderIdentity && changedSourceRow >= 0 &&
			changedSourceRow < desiredRowCount && ListView_GetItemCount(m_hwndCSVTable) == desiredRowCount;
		m_vCSVTableViewRows.clear();
		m_bCSVTableViewOrderIdentity = true;
		if (ListView_GetItemCount(m_hwndCSVTable) != desiredRowCount) {
			ListView_SetItemCountEx(m_hwndCSVTable, desiredRowCount, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
		}
		UpdateCSVSortIndicator();
		if (redrawSingleEditedRow) ListView_RedrawItems(m_hwndCSVTable, changedSourceRow, changedSourceRow);
		else ::InvalidateRect(m_hwndCSVTable, nullptr, FALSE);
		SendStatusMessage((L"表示件数 " + std::to_wstring(m_csvTableModel->RowCount()) +
			L" 件 / 全件数 " + std::to_wstring(m_csvTableModel->RowCount()) + L" 件").c_str());
		if (m_nCSVSortPendingSourceRow >= 0) {
			const int row = m_nCSVSortPendingSourceRow;
			m_nCSVSortPendingSourceRow = -1;
			if (static_cast<std::size_t>(row) < m_csvTableModel->RowCount()) {
				ListView_SetItemState(m_hwndCSVTable, row, LVIS_FOCUSED | LVIS_SELECTED,
					LVIS_FOCUSED | LVIS_SELECTED);
				ListView_EnsureVisible(m_hwndCSVTable, row, FALSE);
			}
		}
		if (m_nCSVPendingEditRow >= 0 && m_nCSVPendingEditColumn > 0) {
			const int row = m_nCSVPendingEditRow;
			const int column = m_nCSVPendingEditColumn;
			m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
			BeginCSVCellEdit(row, column);
		}
		return;
	}
	try {
		if (!m_pCSVTableQueryService) m_pCSVTableQueryService = std::make_unique<csvtable::CSVTableQueryService>();
	} catch (...) {
		SendStatusMessage(L"CSV の並べ替え／絞り込みを開始できませんでした。");
		return;
	}
	const std::vector<csvtable::SortKey> sortKeys = m_vCSVSortKeys;
	const CEditDoc* document = GetDocument();
	const std::uint64_t documentId = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(document));
	const std::uint64_t version = m_csvTableModel->DocumentVersion();
	const HWND resultWindow = GetHwnd();
	try {
		m_pCSVTableQueryService->Schedule(documentId, version, m_csvTableSnapshot, m_bCSVHasHeader,
			m_vCSVFilters, m_csvFilterLogic, std::move(sortKeys),
			[this, resultWindow, requestToken](csvtable::TableQueryResult result) {
				result.requestToken = requestToken;
				{
					std::lock_guard<std::mutex> lock(m_csvTableQueryMailboxMutex);
					m_csvTableQueryMailbox = std::move(result);
				}
				if (!::PostMessage(resultWindow, MYWM_CSV_TABLE_QUERY_RESULT, 0, 0)) {
					std::lock_guard<std::mutex> lock(m_csvTableQueryMailboxMutex);
					m_csvTableQueryMailbox.reset();
				}
			});
	} catch (...) {
		SendStatusMessage(L"CSV の並べ替え／絞り込み要求を作成できませんでした。");
	}
}

void CEditWnd::AcceptCSVTableQueryResult()
{
	std::optional<csvtable::TableQueryResult> result;
	{
		std::lock_guard<std::mutex> lock(m_csvTableQueryMailboxMutex);
		result.swap(m_csvTableQueryMailbox);
	}
	if (!m_bCSVTableMode || !result) return;
	const CEditDoc* document = GetDocument();
	const std::uint64_t documentId = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(document));
	if (!document || result->requestToken != m_uCSVQueryGeneration ||
		result->documentId != documentId || !m_csvTableModel ||
		result->documentVersion != document->m_uCurlSyntaxVersion ||
		result->documentVersion != m_csvTableModel->DocumentVersion()) return;
	if (result->failed) {
		m_nCSVSortPendingSourceRow = -1;
		m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
		m_uCSVValidationPendingOffset = static_cast<std::size_t>(-1);
		SendStatusMessage(L"CSV の並べ替えに失敗しました。表示順は変更していません。");
		return;
	}
	if (result->viewOrder.invalidFilter != static_cast<std::size_t>(-1)) {
		m_nCSVSortPendingSourceRow = -1;
		m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
		m_uCSVValidationPendingOffset = static_cast<std::size_t>(-1);
		SendStatusMessage(L"CSV の正規表現または数値フィルター条件を確認してください。");
		return;
	}
	m_bCSVTableViewOrderIdentity = result->viewOrder.identity;
	m_vCSVTableViewRows = std::move(result->viewOrder.rows);
	bool invalidRows = !m_bCSVTableViewOrderIdentity &&
		m_vCSVTableViewRows.size() > m_csvTableModel->RowCount();
	if (!m_bCSVTableViewOrderIdentity && !invalidRows) {
		invalidRows = std::any_of(m_vCSVTableViewRows.begin(), m_vCSVTableViewRows.end(),
			[this](std::size_t row) { return row >= m_csvTableModel->RowCount(); });
	}
	if (invalidRows) {
		m_vCSVTableViewRows.clear();
		m_bCSVTableViewOrderIdentity = true;
		SendStatusMessage(L"CSV の表示順を適用できませんでした。元の順序を表示します。");
	}
	const std::size_t displayCount = m_bCSVTableViewOrderIdentity
		? m_csvTableModel->RowCount() : m_vCSVTableViewRows.size();
	ListView_SetItemCountEx(m_hwndCSVTable, static_cast<int>(displayCount),
		LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
	UpdateCSVSortIndicator();
	::InvalidateRect(m_hwndCSVTable, nullptr, TRUE);
	SendStatusMessage((L"表示件数 " + std::to_wstring(displayCount) + L" 件 / 全件数 " +
		std::to_wstring(m_csvTableModel->RowCount()) + L" 件").c_str());
	RefreshCSVOperationsDialog();
	if (m_nCSVSortPendingSourceRow >= 0) {
		const std::size_t sourceRow = static_cast<std::size_t>(m_nCSVSortPendingSourceRow);
		m_nCSVSortPendingSourceRow = -1;
		int displayRow = -1;
		if (m_bCSVTableViewOrderIdentity) {
			displayRow = static_cast<int>(sourceRow);
		} else {
			const auto it = std::find(m_vCSVTableViewRows.begin(), m_vCSVTableViewRows.end(), sourceRow);
			if (it != m_vCSVTableViewRows.end()) displayRow = static_cast<int>(it - m_vCSVTableViewRows.begin());
		}
		ListView_SetItemState(m_hwndCSVTable, -1, 0, LVIS_FOCUSED | LVIS_SELECTED);
		if (displayRow >= 0) {
			ListView_SetItemState(m_hwndCSVTable, displayRow, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
			ListView_EnsureVisible(m_hwndCSVTable, displayRow, FALSE);
		}
	}
	if (m_nCSVPendingEditRow >= 0 && m_nCSVPendingEditColumn > 0) {
		const std::size_t sourceRow = static_cast<std::size_t>(m_nCSVPendingEditRow);
		int displayRow = -1;
		if (m_bCSVTableViewOrderIdentity) {
			displayRow = static_cast<int>(sourceRow);
		} else {
			const auto it = std::find(m_vCSVTableViewRows.begin(), m_vCSVTableViewRows.end(), sourceRow);
			if (it != m_vCSVTableViewRows.end()) displayRow = static_cast<int>(it - m_vCSVTableViewRows.begin());
		}
		const int column = m_nCSVPendingEditColumn;
		m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
		if (displayRow >= 0) {
			ListView_SetItemState(m_hwndCSVTable, displayRow, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
			ListView_EnsureVisible(m_hwndCSVTable, displayRow, FALSE);
			BeginCSVCellEdit(displayRow, column);
		}
	}
	if (m_uCSVValidationPendingOffset != static_cast<std::size_t>(-1)) {
		const std::size_t textOffset = m_uCSVValidationPendingOffset;
		m_uCSVValidationPendingOffset = static_cast<std::size_t>(-1);
		GoToCSVValidationDiagnostic(textOffset);
	}
}

void CEditWnd::ShowCSVFilterMenu(std::size_t column, POINT screenPoint)
{
	if (!m_bCSVTableMode || !m_csvTableModel || column >= m_csvTableModel->ColumnCount()) return;
	enum : UINT {
		FilterContains = 1, FilterNotContains, FilterEquals, FilterStarts, FilterEnds,
		FilterRegex, FilterNumberGreater, FilterNumberLess, FilterNumberEqual,
		FilterEmpty, FilterNonEmpty, FilterClearColumn, FilterClearAll, FilterToggleLogic,
		SortString, SortNumeric, SortDate, SortNatural, SortRemoveColumn, SortClearAll
	};
	HMENU menu = ::CreatePopupMenu();
	if (!menu) return;
	const std::wstring title = m_csvTableModel->ColumnTitle(column);
	const std::wstring titleLine = L"列「" + title + L"」";
	::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, titleLine.c_str());
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING, FilterContains, L"次を含む...");
	::AppendMenuW(menu, MF_STRING, FilterNotContains, L"次を含まない...");
	::AppendMenuW(menu, MF_STRING, FilterEquals, L"完全一致...");
	::AppendMenuW(menu, MF_STRING, FilterStarts, L"次で始まる...");
	::AppendMenuW(menu, MF_STRING, FilterEnds, L"次で終わる...");
	::AppendMenuW(menu, MF_STRING, FilterRegex, L"正規表現...");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING, FilterNumberGreater, L"数値が次より大きい...");
	::AppendMenuW(menu, MF_STRING, FilterNumberLess, L"数値が次より小さい...");
	::AppendMenuW(menu, MF_STRING, FilterNumberEqual, L"数値が次と等しい...");
	::AppendMenuW(menu, MF_STRING, FilterEmpty, L"空欄");
	::AppendMenuW(menu, MF_STRING, FilterNonEmpty, L"空欄以外");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING, FilterClearColumn, L"この列の条件を解除");
	::AppendMenuW(menu, MF_STRING, FilterClearAll, L"すべての条件を解除");
	::AppendMenuW(menu, MF_STRING, FilterToggleLogic,
		m_csvFilterLogic == csvtable::FilterLogic::Or
			? L"複数条件を AND で結合" : L"複数条件を OR で結合");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"並べ替え");
	::AppendMenuW(menu, MF_STRING, SortString, L"文字列の昇順で並べ替え");
	::AppendMenuW(menu, MF_STRING, SortNumeric, L"数値の昇順で並べ替え");
	::AppendMenuW(menu, MF_STRING, SortDate, L"日付の昇順で並べ替え");
	::AppendMenuW(menu, MF_STRING, SortNatural, L"自然順の昇順で並べ替え");
	::AppendMenuW(menu, MF_STRING, SortRemoveColumn, L"この列を並べ替え条件から外す");
	::AppendMenuW(menu, MF_STRING, SortClearAll, L"並べ替えを解除");
	const auto existing = std::find_if(m_vCSVFilters.begin(), m_vCSVFilters.end(),
		[column](const csvtable::Filter& filter) { return filter.column == column; });
	::EnableMenuItem(menu, FilterClearColumn, MF_BYCOMMAND |
		(existing == m_vCSVFilters.end() ? MF_GRAYED : MF_ENABLED));
	::EnableMenuItem(menu, FilterClearAll, MF_BYCOMMAND |
		(m_vCSVFilters.empty() ? MF_GRAYED : MF_ENABLED));
	::CheckMenuItem(menu, FilterToggleLogic, MF_BYCOMMAND |
		(m_csvFilterLogic == csvtable::FilterLogic::Or ? MF_CHECKED : MF_UNCHECKED));
	const UINT command = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
		screenPoint.x, screenPoint.y, 0, GetHwnd(), nullptr);
	::DestroyMenu(menu);
	if (command >= SortString && command <= SortClearAll) {
		if (command == SortClearAll) {
			m_vCSVSortKeys.clear();
		} else if (command == SortRemoveColumn) {
			m_vCSVSortKeys.erase(std::remove_if(m_vCSVSortKeys.begin(), m_vCSVSortKeys.end(),
				[column](const csvtable::SortKey& key) { return key.column == column; }), m_vCSVSortKeys.end());
		} else {
			const csvtable::SortKind kind = command == SortNumeric ? csvtable::SortKind::Numeric
				: command == SortDate ? csvtable::SortKind::Date
				: command == SortNatural ? csvtable::SortKind::Natural : csvtable::SortKind::String;
			auto key = std::find_if(m_vCSVSortKeys.begin(), m_vCSVSortKeys.end(),
				[column](const csvtable::SortKey& item) { return item.column == column; });
			if (key == m_vCSVSortKeys.end()) {
				m_vCSVSortKeys.insert(m_vCSVSortKeys.begin(), { column, kind, false });
			} else {
				csvtable::SortKey updated = *key;
				updated.kind = kind;
				updated.descending = false;
				m_vCSVSortKeys.erase(key);
				m_vCSVSortKeys.insert(m_vCSVSortKeys.begin(), updated);
			}
		}
		const int focusedRow = ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_FOCUSED);
		m_nCSVSortPendingSourceRow = focusedRow >= 0
			? static_cast<int>(CSVSourceRow(static_cast<std::size_t>(focusedRow))) : -1;
		m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
		UpdateCSVSortIndicator();
		ScheduleCSVTableQuery();
		return;
	}

	csvtable::Filter filter;
	filter.column = column;
	bool needsValue = true;
	switch (command) {
	case FilterContains: filter.op = csvtable::FilterOperator::Contains; break;
	case FilterNotContains: filter.op = csvtable::FilterOperator::NotContains; break;
	case FilterEquals: filter.op = csvtable::FilterOperator::Equals; break;
	case FilterStarts: filter.op = csvtable::FilterOperator::StartsWith; break;
	case FilterEnds: filter.op = csvtable::FilterOperator::EndsWith; break;
	case FilterRegex: filter.op = csvtable::FilterOperator::Regex; break;
	case FilterNumberGreater: filter.op = csvtable::FilterOperator::NumberGreater; break;
	case FilterNumberLess: filter.op = csvtable::FilterOperator::NumberLess; break;
	case FilterNumberEqual: filter.op = csvtable::FilterOperator::NumberEqual; break;
	case FilterEmpty: filter.op = csvtable::FilterOperator::Empty; needsValue = false; break;
	case FilterNonEmpty: filter.op = csvtable::FilterOperator::NonEmpty; needsValue = false; break;
	case FilterClearColumn:
		m_vCSVFilters.erase(std::remove_if(m_vCSVFilters.begin(), m_vCSVFilters.end(),
			[column](const csvtable::Filter& item) { return item.column == column; }), m_vCSVFilters.end());
		break;
	case FilterClearAll:
		m_vCSVFilters.clear();
		break;
	case FilterToggleLogic:
		m_csvFilterLogic = m_csvFilterLogic == csvtable::FilterLogic::And
			? csvtable::FilterLogic::Or : csvtable::FilterLogic::And;
		break;
	default:
		return;
	}
	if (needsValue && command != FilterClearColumn && command != FilterClearAll &&
		command != FilterToggleLogic) {
		WCHAR value[512]{};
		if (existing != m_vCSVFilters.end()) {
			wcsncpy_s(value, existing->value.c_str(), _TRUNCATE);
		}
		CDlgInput1 dialog;
		if (!dialog.DoModal(CEditApp::getInstance()->GetAppInstance(), GetHwnd(),
			L"CSVフィルター", L"フィルター値を入力してください。",
			_countof(value) - 1, value)) return;
		filter.value = value;
		m_vCSVFilters.erase(std::remove_if(m_vCSVFilters.begin(), m_vCSVFilters.end(),
			[column](const csvtable::Filter& item) { return item.column == column; }), m_vCSVFilters.end());
		m_vCSVFilters.push_back(std::move(filter));
	} else if (!needsValue) {
		m_vCSVFilters.erase(std::remove_if(m_vCSVFilters.begin(), m_vCSVFilters.end(),
			[column](const csvtable::Filter& item) { return item.column == column; }), m_vCSVFilters.end());
		m_vCSVFilters.push_back(std::move(filter));
	}
	const int focusedRow = ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_FOCUSED);
	m_nCSVSortPendingSourceRow = focusedRow >= 0
		? static_cast<int>(CSVSourceRow(static_cast<std::size_t>(focusedRow))) : -1;
	m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
	ScheduleCSVTableQuery();
	SendStatusMessage((L"CSV フィルター: " + std::to_wstring(m_vCSVFilters.size()) + L" 列").c_str());
}

void CEditWnd::ShowCSVColumnMenuForCurrentColumn()
{
	if (!m_bCSVTableMode || !m_csvTableModel || m_csvTableModel->ColumnCount() == 0) {
		SendStatusMessage(L"CSV テーブル表示に切り替えてください。");
		return;
	}
	const int column = std::clamp(m_nCSVCurrentColumn, 1,
		static_cast<int>(m_csvTableModel->ColumnCount())) - 1;
	POINT screenPoint{};
	::GetCursorPos(&screenPoint);
	ShowCSVFilterMenu(static_cast<std::size_t>(column), screenPoint);
}

void CEditWnd::UpdateCSVSelectionStatistics()
{
	if (!m_bCSVTableMode || !m_hwndCSVTable || !m_csvTableModel || m_nCSVCurrentColumn <= 0) return;
	if (m_nCSVSelectedColumn > 0) {
		const std::size_t displayCount = m_bCSVTableViewOrderIdentity
			? m_csvTableModel->RowCount() : m_vCSVTableViewRows.size();
		SendStatusMessage((L"列全体を選択 " + std::to_wstring(displayCount) + L" 件 / 全件数 " +
			std::to_wstring(m_csvTableModel->RowCount()) + L" 件").c_str());
		return;
	}
	const int selectedCount = ListView_GetSelectedCount(m_hwndCSVTable);
	if (selectedCount <= 0) {
		const std::size_t displayCount = m_bCSVTableViewOrderIdentity
			? m_csvTableModel->RowCount() : m_vCSVTableViewRows.size();
		SendStatusMessage((L"表示件数 " + std::to_wstring(displayCount) + L" 件 / 全件数 " +
			std::to_wstring(m_csvTableModel->RowCount()) + L" 件").c_str());
		return;
	}
	std::vector<csvtable::CellPosition> cells;
	try {
		cells.reserve(static_cast<std::size_t>(selectedCount));
		for (int displayRow = ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_SELECTED);
			displayRow >= 0;
			displayRow = ListView_GetNextItem(m_hwndCSVTable, displayRow, LVNI_SELECTED)) {
			const std::size_t sourceRow = CSVSourceRow(static_cast<std::size_t>(displayRow));
			if (sourceRow < m_csvTableModel->RowCount()) {
				cells.push_back({ sourceRow, static_cast<std::size_t>(m_nCSVCurrentColumn - 1) });
			}
		}
		const csvtable::StatisticsResult result = csvtable::CalculateStatistics(*m_csvTableModel, cells);
		std::wstring message = L"選択 " + std::to_wstring(result.selectedCount) + L" 件 / 数値 " +
			std::to_wstring(result.numericCount) + L" 件";
		if (result.sum) {
			message += L" / 合計 " + std::to_wstring(*result.sum) + L" / 平均 " +
				std::to_wstring(*result.average) + L" / 最大 " + std::to_wstring(*result.maximum) +
				L" / 最小 " + std::to_wstring(*result.minimum);
		}
		SendStatusMessage(message.c_str());
	} catch (...) {
		SendStatusMessage(L"選択範囲の CSV 統計を計算できませんでした。");
	}
}

bool CEditWnd::CopyCSVTableSelection()
{
	if (!m_bCSVTableMode || !m_hwndCSVTable || !m_csvTableModel) return false;
	std::vector<std::pair<int, int>> rowRanges;
	int firstColumn = 1;
	int lastColumn = static_cast<int>(m_csvTableModel->ColumnCount());
	if (m_bCSVCellRangeActive && m_nCSVCellAnchorRow >= 0 && m_nCSVCellCurrentRow >= 0) {
		rowRanges.emplace_back(std::min(m_nCSVCellAnchorRow, m_nCSVCellCurrentRow),
			std::max(m_nCSVCellAnchorRow, m_nCSVCellCurrentRow));
		firstColumn = std::max(1, std::min(m_nCSVCellAnchorColumn, m_nCSVCellCurrentColumn));
		lastColumn = std::min(lastColumn, std::max(m_nCSVCellAnchorColumn, m_nCSVCellCurrentColumn));
	} else if (m_nCSVSelectedColumn > 0) {
		const int rows = ListView_GetItemCount(m_hwndCSVTable);
		if (rows > 0) rowRanges.emplace_back(0, rows - 1);
		firstColumn = lastColumn = m_nCSVSelectedColumn;
	} else {
		for (int row = ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_SELECTED); row >= 0;
			row = ListView_GetNextItem(m_hwndCSVTable, row, LVNI_SELECTED)) rowRanges.emplace_back(row, row);
	}
	if (rowRanges.empty() || firstColumn > lastColumn) return false;
	std::wstring copied;
	bool firstOutputRow = true;
	try {
		for (const auto& rows : rowRanges) {
			for (int displayRow = rows.first; displayRow <= rows.second; ++displayRow) {
				const std::size_t sourceRow = CSVSourceRow(static_cast<std::size_t>(displayRow));
				if (sourceRow >= m_csvTableModel->RowCount()) continue;
				if (!firstOutputRow) copied.append(L"\r\n");
				firstOutputRow = false;
				for (int column = firstColumn; column <= lastColumn; ++column) {
					if (column > firstColumn) copied.push_back(L'\t');
					const std::wstring value = m_csvTableModel->CellSourceText(sourceRow,
						static_cast<std::size_t>(column - 1));
					const auto field = csvtable::SerializeField(value, L'\t');
					copied.append(field ? *field : value);
				}
			}
		}
	} catch (...) {
		SendStatusMessage(L"CSV 選択範囲をコピーできませんでした。");
		return false;
	}
	if (firstOutputRow) return false;
	return GetActiveView().MySetClipboardData(copied.data(), copied.size(), false);
}

bool CEditWnd::ApplyCSVEditBatch(csvtable::TextEditBatch patches, int pendingEditRow, int pendingEditColumn)
{
	FinishCSVCellEdit(true);
	CEditDoc* document = GetDocument();
	if (!m_bCSVTableMode || !document || !m_csvTableModel || !m_csvTableSnapshot ||
		m_csvTableModel->DocumentVersion() != document->m_uCurlSyntaxVersion) {
		SendStatusMessage(L"CSV テーブルの状態が更新されました。再度操作してください。");
		return false;
	}
	if (patches.empty()) {
		SendStatusMessage(L"この CSV では指定した行または列を変更できませんでした。");
		return false;
	}
	const std::wstring_view source = m_csvTableSnapshot->Text();
	std::sort(patches.begin(), patches.end(), [](const auto& lhs, const auto& rhs) {
		return lhs.begin < rhs.begin;
	});
	std::size_t previousEnd = 0;
	for (const auto& patch : patches) {
		if (!patch.valid || patch.documentVersion != m_csvTableModel->DocumentVersion() ||
			patch.begin > source.size() || patch.deleteLength > source.size() - patch.begin ||
			patch.begin < previousEnd || patch.replacement.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
			SendStatusMessage(L"CSV の編集範囲を安全に特定できませんでした。");
			return false;
		}
		previousEnd = patch.begin + patch.deleteLength;
	}
	if (patches.size() > 1) {
		if (source.size() > CSV_BATCH_EDIT_MAX_SOURCE_CHARS || patches.size() > CSV_BATCH_EDIT_MAX_RECORDS) {
			SendStatusMessage(L"大きな CSV では複数行一括編集を中止しました。原文を保護するためテキスト表示で編集してください。");
			return false;
		}
		try {
			const std::size_t begin = patches.front().begin;
			const std::size_t end = patches.back().begin + patches.back().deleteLength;
			std::wstring replacement;
			replacement.reserve(end - begin);
			std::size_t cursor = begin;
			for (const auto& patch : patches) {
				replacement.append(source.substr(cursor, patch.begin - cursor));
				replacement.append(patch.replacement);
				cursor = patch.begin + patch.deleteLength;
			}
			replacement.append(source.substr(cursor, end - cursor));
			csvtable::TextEditPatch merged;
			merged.begin = begin;
			merged.deleteLength = end - begin;
			merged.replacement = std::move(replacement);
			merged.valid = true;
			merged.documentVersion = m_csvTableModel->DocumentVersion();
			patches.assign(1, std::move(merged));
		} catch (...) {
			SendStatusMessage(L"CSV の一括編集用メモリを確保できませんでした。");
			return false;
		}
	}
	const auto& patch = patches.front();
	const std::uint64_t documentVersionBeforeEdit = document->m_uCurlSyntaxVersion;
	CLogicPoint logicFrom, logicTo;
	if (!CSVOffsetToLogicPoint(patch.begin, &logicFrom) ||
		!CSVOffsetToLogicPoint(patch.begin + patch.deleteLength, &logicTo)) {
		SendStatusMessage(L"CSV の編集位置を文書上で特定できませんでした。");
		return false;
	}
	try {
		CEditView& view = GetActiveView();
		view.GetSelectionInfo().DisableSelectArea(false);
		view.GetSelectionInfo().CancelMouseSelecting();
		if (pendingEditRow >= 0 && pendingEditColumn > 0) {
			m_nCSVPendingEditRow = pendingEditRow;
			m_nCSVPendingEditColumn = pendingEditColumn;
		}
		m_bCSVFastTableEditInProgress = true;
		const CLogicRange logicRange(logicFrom, logicTo);
		view.GetCommander().Command_INSTEXT(false, patch.replacement.c_str(),
			static_cast<ptrdiff_t>(patch.replacement.size()), true, false, true, &logicRange);
		m_bCSVFastTableEditInProgress = false;
		if (document->m_uCurlSyntaxVersion == documentVersionBeforeEdit) {
			m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
			SendStatusMessage(L"CSV の編集が文書に反映されませんでした。");
			return false;
		}
		if (pendingEditRow >= 0 && pendingEditColumn > 0) {
			ScheduleCSVTablePatchedSnapshot(patch,
				static_cast<std::size_t>(pendingEditRow),
				static_cast<std::size_t>(pendingEditColumn - 1), std::wstring{});
		}
		return true;
	} catch (...) {
		m_bCSVFastTableEditInProgress = false;
		m_nCSVPendingEditRow = m_nCSVPendingEditColumn = -1;
		SendStatusMessage(L"CSV の編集を適用できませんでした。文書内容を確認してください。");
		return false;
	}
}

void CEditWnd::ShowCSVTableContextMenu(POINT screenPoint, int displayRow, int subItem)
{
	if (!m_bCSVTableMode || !m_csvTableModel) return;
	enum : UINT {
		InsertRowAbove = 1, InsertRowBelow, AppendRow, DeleteRow,
		InsertColumnLeft, InsertColumnRight, AppendColumn, DeleteColumn
	};
	HMENU menu = ::CreatePopupMenu();
	if (!menu) return;
	const auto& parsed = m_csvTableSnapshot->Parsed();
	const bool canEditColumns = !parsed.records.empty() && parsed.records.size() <= CSV_BATCH_EDIT_MAX_RECORDS &&
		m_csvTableSnapshot->Text().size() <= CSV_BATCH_EDIT_MAX_SOURCE_CHARS &&
		std::none_of(parsed.records.begin(), parsed.records.end(), [](const csvtable::Record& record) {
			return record.malformed;
		});
	const std::size_t sourceRow = displayRow >= 0 ? CSVSourceRow(static_cast<std::size_t>(displayRow))
		: static_cast<std::size_t>(-1);
	const bool hasSelectedRow = sourceRow < m_csvTableModel->RowCount();
	const int column = subItem > 0 ? subItem - 1 : m_nCSVCurrentColumn - 1;
	const bool hasSelectedColumn = subItem > 0 && column >= 0 &&
		static_cast<std::size_t>(column) < m_csvTableModel->ColumnCount();
	::AppendMenuW(menu, MF_STRING | (hasSelectedRow ? 0 : MF_GRAYED), InsertRowAbove, L"選択行の上に行を挿入");
	::AppendMenuW(menu, MF_STRING | (hasSelectedRow ? 0 : MF_GRAYED), InsertRowBelow, L"選択行の下に行を挿入");
	::AppendMenuW(menu, MF_STRING, AppendRow, L"末尾に行を追加");
	::AppendMenuW(menu, MF_STRING | (hasSelectedRow ? 0 : MF_GRAYED), DeleteRow, L"この行を削除");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING | (canEditColumns && hasSelectedColumn ? 0 : MF_GRAYED),
		InsertColumnLeft, L"選択列の左に列を挿入");
	::AppendMenuW(menu, MF_STRING | (canEditColumns && hasSelectedColumn ? 0 : MF_GRAYED),
		InsertColumnRight, L"選択列の右に列を挿入");
	::AppendMenuW(menu, MF_STRING | (canEditColumns ? 0 : MF_GRAYED), AppendColumn,
		canEditColumns ? L"末尾に列を追加" : L"末尾に列を追加（大きい CSV／不正行では無効）");
	::AppendMenuW(menu, MF_STRING | (canEditColumns ? 0 : MF_GRAYED), DeleteColumn,
		canEditColumns ? L"選択列を削除" : L"選択列を削除（大きい CSV／不正行では無効）");
	::EnableMenuItem(menu, DeleteRow, MF_BYCOMMAND |
		(hasSelectedRow ? MF_ENABLED : MF_GRAYED));
	::EnableMenuItem(menu, DeleteColumn, MF_BYCOMMAND |
		(canEditColumns && hasSelectedColumn ? MF_ENABLED : MF_GRAYED));
	const UINT command = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
		screenPoint.x, screenPoint.y, 0, GetHwnd(), nullptr);
	::DestroyMenu(menu);
	if (command == 0) return;
	if (subItem > 0) m_nCSVCurrentColumn = subItem;
	if (command == InsertRowAbove || command == InsertRowBelow || command == AppendRow) {
		const std::size_t newRow = command == AppendRow ? m_csvTableModel->RowCount()
			: sourceRow + (command == InsertRowBelow ? 1u : 0u);
		ApplyCSVEditBatch({ m_csvTableModel->PrepareInsertRow(newRow) }, static_cast<int>(newRow), 1);
	} else if (command == DeleteRow && sourceRow < m_csvTableModel->RowCount()) {
		ApplyCSVEditBatch({ m_csvTableModel->PrepareDeleteRow(sourceRow) });
	} else if ((command == InsertColumnLeft || command == InsertColumnRight || command == AppendColumn) &&
		canEditColumns) {
		const std::size_t insertColumn = command == AppendColumn
			? m_csvTableModel->ColumnCount()
			: static_cast<std::size_t>(column + (command == InsertColumnRight ? 1 : 0));
		m_nCSVCurrentColumn = static_cast<int>(insertColumn + 1);
		const std::size_t editRow = hasSelectedRow ? sourceRow : 0;
		ApplyCSVEditBatch(m_csvTableModel->PrepareInsertColumn(insertColumn),
			static_cast<int>(editRow), static_cast<int>(insertColumn + 1));
	} else if (command == DeleteColumn && canEditColumns && column >= 0 &&
		static_cast<std::size_t>(column) < m_csvTableModel->ColumnCount()) {
		if (ApplyCSVEditBatch(m_csvTableModel->PrepareDeleteColumn(static_cast<std::size_t>(column)))) {
			const int currentColumn = m_nCSVCurrentColumn - 1;
			m_nCSVCurrentColumn = (currentColumn > column ? currentColumn - 1
				: currentColumn == column ? std::max(0, column - 1) : currentColumn) + 1;
		}
	}
}

void CEditWnd::ShowCSVTableEditMenu()
{
	if (!m_bCSVTableMode || !m_hwndCSVTable) {
		SendStatusMessage(L"CSV テーブル表示に切り替えてください。");
		return;
	}
	int displayRow = ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_FOCUSED);
	if (displayRow < 0) displayRow = ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_SELECTED);
	POINT screenPoint{};
	::GetCursorPos(&screenPoint);
	ShowCSVTableContextMenu(screenPoint, displayRow, m_nCSVCurrentColumn);
}

std::size_t CEditWnd::CSVSourceRow(std::size_t displayRow) const noexcept
{
	if (m_bCSVTableViewOrderIdentity) return displayRow;
	return displayRow < m_vCSVTableViewRows.size()
		? m_vCSVTableViewRows[displayRow]
		: static_cast<std::size_t>(-1);
}

void CEditWnd::UpdateCSVSortIndicator()
{
	if (!m_hwndCSVTable) return;
	HWND header = ListView_GetHeader(m_hwndCSVTable);
	if (!header) return;
	const int count = Header_GetItemCount(header);
	for (int index = 0; index < count; ++index) {
		HDITEMW item{};
		item.mask = HDI_FORMAT;
		if (!::SendMessageW(header, HDM_GETITEMW, index, reinterpret_cast<LPARAM>(&item))) continue;
		item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
		const auto sort = std::find_if(m_vCSVSortKeys.begin(), m_vCSVSortKeys.end(),
			[index](const csvtable::SortKey& key) { return key.column + 1 == static_cast<std::size_t>(index); });
		if (sort != m_vCSVSortKeys.end()) item.fmt |= sort->descending ? HDF_SORTDOWN : HDF_SORTUP;
		::SendMessageW(header, HDM_SETITEMW, index, reinterpret_cast<LPARAM>(&item));
	}
}

void CEditWnd::PopulateCSVTableColumns(bool preserveExistingRows)
{
	if (!m_hwndCSVTable || !m_csvTableModel) return;
	const std::size_t columns = m_csvTableModel->ColumnCount();
	const std::size_t rows = m_csvTableModel->RowCount();
	if (columns >= static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
		rows > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
		SendStatusMessage(L"行数または列数が多すぎるため CSV テーブル表示にできません。");
		return;
	}
	HWND header = ListView_GetHeader(m_hwndCSVTable);
	int count = header ? Header_GetItemCount(header) : 0;
	bool sameSchema = preserveExistingRows && count == static_cast<int>(columns + 1);
	if (sameSchema) {
		std::vector<std::wstring> expectedTitles;
		try {
			expectedTitles.reserve(columns + 1);
			expectedTitles.emplace_back(L"#");
			for (std::size_t index = 0; index < columns; ++index)
				expectedTitles.push_back(L"列" + std::to_wstring(index + 1));
		} catch (...) {
			sameSchema = false;
		}
		for (int index = 0; sameSchema && index < count; ++index) {
			WCHAR currentTitle[512]{};
			LVCOLUMNW current{};
			current.mask = LVCF_TEXT;
			current.pszText = currentTitle;
			current.cchTextMax = static_cast<int>(std::size(currentTitle));
			if (!ListView_GetColumn(m_hwndCSVTable, index, &current) ||
				expectedTitles[static_cast<std::size_t>(index)] != currentTitle) {
				sameSchema = false;
			}
		}
	}
	if (sameSchema) {
		UpdateCSVSortIndicator();
		return;
	}
	ListView_SetItemCountEx(m_hwndCSVTable, 0, LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
	while (count-- > 0) ListView_DeleteColumn(m_hwndCSVTable, count);
	std::wstring title = L"#";
	LVCOLUMNW column{};
	column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
	column.pszText = title.data();
	column.cx = DpiScaleX(58);
	column.iSubItem = 0;
	ListView_InsertColumn(m_hwndCSVTable, 0, &column);
	for (std::size_t index = 0; index < columns; ++index) {
		title = L"列" + std::to_wstring(index + 1);
		column.pszText = title.data();
		const auto& savedWidths = csvtable::GetUserSettings().columnWidths;
		const int savedWidth = index < savedWidths.size() && savedWidths[index] >= 24
			? savedWidths[index] : 140;
		column.cx = DpiScaleX(savedWidth);
		column.iSubItem = static_cast<int>(index + 1);
		ListView_InsertColumn(m_hwndCSVTable, static_cast<int>(index + 1), &column);
	}
	ListView_SetItemCountEx(m_hwndCSVTable, static_cast<int>(rows), LVSICF_NOINVALIDATEALL | LVSICF_NOSCROLL);
	m_vCSVTableViewRows.clear();
	m_bCSVTableViewOrderIdentity = true;
	UpdateCSVSortIndicator();
	::InvalidateRect(m_hwndCSVTable, nullptr, TRUE);
}

void CEditWnd::AutoSizeCSVTableColumns()
{
	if (!m_bCSVTableMode || !m_hwndCSVTable || !m_csvTableModel || !m_csvTableSnapshot) {
		SendStatusMessage(L"CSV テーブル表示に切り替えてください。");
		return;
	}
	HDC dc = ::GetDC(m_hwndCSVTable);
	if (!dc) {
		SendStatusMessage(L"列幅を自動調整できませんでした。");
		return;
	}
	HFONT font = reinterpret_cast<HFONT>(::SendMessageW(m_hwndCSVTable, WM_GETFONT, 0, 0));
	HGDIOBJ previousFont = font ? ::SelectObject(dc, font) : nullptr;
	const auto measure = [dc](std::wstring_view value) {
		LONG total = 0;
		// Keep GDI calls bounded while measuring every character, including long cells.
		for (std::size_t offset = 0; offset < value.size();) {
			const std::size_t length = std::min<std::size_t>(value.size() - offset, 1024);
			SIZE size{};
			if (!::GetTextExtentPoint32W(dc, value.data() + offset, static_cast<int>(length), &size)) return LONG(0);
			if (size.cx > LONG_MAX - total) return LONG_MAX;
			total += size.cx;
			offset += length;
		}
		return total;
	};
	auto& widths = csvtable::GetUserSettings().columnWidths;
	const std::size_t columnCount = m_csvTableModel->ColumnCount();
	const std::size_t rowCount = m_csvTableModel->RowCount();
	try {
		if (widths.size() < columnCount) widths.resize(columnCount, 0);
		for (std::size_t columnIndex = 0; columnIndex < columnCount; ++columnIndex) {
			std::wstring title = m_csvTableModel->ColumnTitle(columnIndex);
			std::replace(title.begin(), title.end(), L'\r', L' ');
			std::replace(title.begin(), title.end(), L'\n', L' ');
			LONG widthPixels = measure(title);
			for (std::size_t row = 0; row < rowCount; ++row) {
				std::wstring value = m_csvTableModel->CellSourceText(row, columnIndex);
				std::replace(value.begin(), value.end(), L'\r', L' ');
				std::replace(value.begin(), value.end(), L'\n', L' ');
				widthPixels = std::max(widthPixels, measure(value));
			}
			const LONG desired = widthPixels > LONG_MAX - DpiScaleX(36)
				? LONG_MAX : widthPixels + DpiScaleX(36);
			const int width = static_cast<int>(std::clamp<LONG>(DpiUnscaleX(desired), 40L, 32767L));
			widths[columnIndex] = width;
			ListView_SetColumnWidth(m_hwndCSVTable, static_cast<int>(columnIndex + 1), DpiScaleX(width));
		}
	} catch (...) {
		if (previousFont && previousFont != HGDI_ERROR) ::SelectObject(dc, previousFont);
		::ReleaseDC(m_hwndCSVTable, dc);
		SendStatusMessage(L"列幅の計算中にメモリを確保できませんでした。");
		return;
	}
	if (previousFont && previousFont != HGDI_ERROR) ::SelectObject(dc, previousFont);
	::ReleaseDC(m_hwndCSVTable, dc);
	SendStatusMessage((L"全 " + std::to_wstring(rowCount) + L" 件を確認して列幅を調整しました。").c_str());
}

void CEditWnd::ShowCSVOperationsDialog(bool focusDelimiterSettings)
{
	if (m_hwndCSVOperationsDialog && ::IsWindow(m_hwndCSVOperationsDialog)) {
		if (focusDelimiterSettings) {
			::SendDlgItemMessageW(m_hwndCSVOperationsDialog, CSV_OP_TABS, TCM_SETCURSEL, 1, 0);
			LayoutCSVOperationsWindow(m_hwndCSVOperationsDialog);
		}
		RefreshCSVOperationsDialog();
		::ShowWindow(m_hwndCSVOperationsDialog, SW_SHOWNORMAL);
		::SetForegroundWindow(m_hwndCSVOperationsDialog);
		return;
	}
	const HINSTANCE instance = CEditApp::getInstance()->GetAppInstance();
	WNDCLASSEXW windowClass{ sizeof(windowClass) };
	windowClass.lpfnWndProc = CSVOperationsWindowProc;
	windowClass.hInstance = instance;
	windowClass.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
	windowClass.hbrBackground = ::GetSysColorBrush(COLOR_BTNFACE);
	windowClass.lpszClassName = CSV_OPERATIONS_WINDOW_CLASS;
	if (!::RegisterClassExW(&windowClass) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
		SendStatusMessage(L"CSV 操作ダイアログを作成できませんでした。");
		return;
	}
	RECT ownerRect{};
	::GetWindowRect(GetHwnd(), &ownerRect);
	const int width = (std::max)(520, static_cast<int>(DpiScaleX(540)));
	const int height = (std::max)(390, static_cast<int>(DpiScaleY(410)));
	const LONG x = std::clamp<LONG>(ownerRect.left + DpiScaleX(80), 0L,
		static_cast<LONG>((std::max)(0, ::GetSystemMetrics(SM_CXSCREEN) - width)));
	const LONG y = std::clamp<LONG>(ownerRect.top + DpiScaleY(80), 0L,
		static_cast<LONG>((std::max)(0, ::GetSystemMetrics(SM_CYSCREEN) - height)));
	m_hwndCSVOperationsDialog = ::CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_WINDOWEDGE,
		CSV_OPERATIONS_WINDOW_CLASS, L"CSV 操作", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
		x, y, width, height, GetHwnd(), nullptr, instance, this);
	if (!m_hwndCSVOperationsDialog) {
		SendStatusMessage(L"CSV 操作ダイアログを作成できませんでした。");
		return;
	}
	if (focusDelimiterSettings) {
		::SendDlgItemMessageW(m_hwndCSVOperationsDialog, CSV_OP_TABS, TCM_SETCURSEL, 1, 0);
		LayoutCSVOperationsWindow(m_hwndCSVOperationsDialog);
	}
	RefreshCSVOperationsDialog();
	::ShowWindow(m_hwndCSVOperationsDialog, SW_SHOWNORMAL);
	::SetForegroundWindow(m_hwndCSVOperationsDialog);
}

void CEditWnd::RefreshCSVOperationsDialog()
{
	HWND window = m_hwndCSVOperationsDialog;
	if (!window || !::IsWindow(window)) return;
	auto setText = [window](int id, const std::wstring& text) {
		if (HWND control = ::GetDlgItem(window, id)) ::SetWindowTextW(control, text.c_str());
	};
	const std::wstring tableStatus = !m_bCSVTableMode
		? L"テーブル表示はオフです。切り替え後、解析が完了すると表を操作できます。"
		: !m_csvTableModel ? L"CSV を解析しています。完了後に列と行の操作が使えます。"
		: L"行数: " + std::to_wstring(m_csvTableModel->RowCount()) + L"　列数: " +
			std::to_wstring(m_csvTableModel->ColumnCount()) + L"　セルをダブルクリックまたは F2 キーで編集できます。";
	setText(CSV_OP_TABLE_TOGGLE, m_bCSVTableMode ? L"CSV テーブル表示を終了する" : L"CSV テーブル表示に切り替える");
	setText(CSV_OP_TABLE_STATUS, tableStatus);
	const int delimiterSelection = m_chCSVDelimiter == L'\t' ? 1
		: m_chCSVDelimiter == L';' ? 2
		: m_chCSVDelimiter == L'|' ? 3 : 0;
	::SendDlgItemMessageW(window, CSV_OP_DELIMITER, CB_SETCURSEL, delimiterSelection, 0);
	setText(CSV_OP_CHECK_STATUS, !m_bCSVTableMode ? L"先にテーブル表示へ切り替えてください。"
		: m_bCSVValidationStale ? L"チェックを実行しています。"
		: m_bCSVValidationHasResult ? L"検出項目: " + std::to_wstring(m_vCSVValidationDiagnostics.size()) + L" 件"
		: L"CSV の行ごとの列数などを検査します。");
	setText(CSV_OP_FILTER_STATUS, L"設定中の列条件: " + std::to_wstring(m_vCSVFilters.size()) + L"　結合: " +
		(m_csvFilterLogic == csvtable::FilterLogic::And ? L"AND" : L"OR"));
	setText(CSV_OP_SORT_STATUS, L"設定中の並べ替え列: " + std::to_wstring(m_vCSVSortKeys.size()));
	setText(CSV_OP_EDIT_STATUS, m_bCSVTableMode && m_csvTableModel
		? L"行・列番号は 1 から指定します。フィルター中でも元データ行を基準に編集します。"
		: L"編集には CSV テーブルの解析完了が必要です。");
	::SendDlgItemMessageW(window, CSV_OP_HEADER, BM_SETCHECK,
		m_bCSVHasHeader ? BST_CHECKED : BST_UNCHECKED, 0);
	auto fillColumns = [this, window](int controlId) {
		HWND combo = ::GetDlgItem(window, controlId);
		if (!combo) return;
		::SendMessageW(combo, CB_RESETCONTENT, 0, 0);
		if (!m_csvTableModel) {
			::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"（テーブル解析待ち）"));
			::SendMessageW(combo, CB_SETCURSEL, 0, 0);
			return;
		}
		if (m_csvTableModel->ColumnCount() == 0) {
			::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"（列がありません）"));
			::SendMessageW(combo, CB_SETCURSEL, 0, 0);
			return;
		}
		for (std::size_t index = 0; index < m_csvTableModel->ColumnCount(); ++index) {
			std::wstring label = std::to_wstring(index + 1) + L": " + m_csvTableModel->ColumnTitle(index);
			const LRESULT item = ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
			if (item != CB_ERR && item != CB_ERRSPACE)
				::SendMessageW(combo, CB_SETITEMDATA, item, static_cast<LPARAM>(index));
		}
		const std::size_t wanted = static_cast<std::size_t>(std::max(0, m_nCSVCurrentColumn - 1));
		const std::size_t current = std::min(wanted, m_csvTableModel->ColumnCount() - 1);
		::SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(current), 0);
	};
	// Column labels only change with a new model; update the selected item below
	// on every refresh without rebuilding both potentially large lists.
	if (!m_bCSVOperationsColumnsInitialized ||
		m_uCSVOperationsColumnsGeneration != m_uCSVTableModelGeneration) {
		fillColumns(CSV_OP_FILTER_COLUMN);
		fillColumns(CSV_OP_SORT_COLUMN);
		m_uCSVOperationsColumnsGeneration = m_uCSVTableModelGeneration;
		m_bCSVOperationsColumnsInitialized = true;
	}
	if (m_csvTableModel && m_csvTableModel->ColumnCount() != 0) {
		const std::size_t filterColumn = static_cast<std::size_t>(std::max(0, m_nCSVCurrentColumn - 1));
		const std::size_t selectedColumn = std::min(filterColumn, m_csvTableModel->ColumnCount() - 1);
		::SendDlgItemMessageW(window, CSV_OP_FILTER_COLUMN, CB_SETCURSEL,
			static_cast<WPARAM>(selectedColumn), 0);
		::SendDlgItemMessageW(window, CSV_OP_SORT_COLUMN, CB_SETCURSEL,
			static_cast<WPARAM>(selectedColumn), 0);
		const auto filter = std::find_if(m_vCSVFilters.begin(), m_vCSVFilters.end(),
			[filterColumn](const csvtable::Filter& item) { return item.column == filterColumn; });
		if (filter != m_vCSVFilters.end()) {
			::SendDlgItemMessageW(window, CSV_OP_FILTER_OPERATOR, CB_SETCURSEL, static_cast<WPARAM>(filter->op), 0);
			::SetDlgItemTextW(window, CSV_OP_FILTER_VALUE, filter->value.c_str());
		} else {
			::SendDlgItemMessageW(window, CSV_OP_FILTER_OPERATOR, CB_SETCURSEL, 0, 0);
			::SetDlgItemTextW(window, CSV_OP_FILTER_VALUE, L"");
		}
		const auto sort = std::find_if(m_vCSVSortKeys.begin(), m_vCSVSortKeys.end(),
			[filterColumn](const csvtable::SortKey& item) { return item.column == filterColumn; });
		if (sort != m_vCSVSortKeys.end()) {
			::SendDlgItemMessageW(window, CSV_OP_SORT_KIND, CB_SETCURSEL, static_cast<WPARAM>(sort->kind), 0);
			::SendDlgItemMessageW(window, CSV_OP_SORT_DIRECTION, CB_SETCURSEL, sort->descending ? 1 : 0, 0);
		}
	}
	if (HWND logic = ::GetDlgItem(window, CSV_OP_FILTER_LOGIC))
		::SendMessageW(logic, CB_SETCURSEL, m_csvFilterLogic == csvtable::FilterLogic::And ? 0 : 1, 0);
	const LRESULT filterOperator = ::SendDlgItemMessageW(window, CSV_OP_FILTER_OPERATOR, CB_GETCURSEL, 0, 0);
	::EnableWindow(::GetDlgItem(window, CSV_OP_FILTER_VALUE),
		filterOperator != static_cast<LRESULT>(csvtable::FilterOperator::Empty) &&
		filterOperator != static_cast<LRESULT>(csvtable::FilterOperator::NonEmpty));
	const bool hasColumns = m_bCSVTableMode && m_csvTableModel && m_csvTableModel->ColumnCount() != 0;
	::EnableWindow(::GetDlgItem(window, CSV_OP_FILTER_APPLY), hasColumns);
	::EnableWindow(::GetDlgItem(window, CSV_OP_SORT_APPLY), hasColumns);
	::EnableWindow(::GetDlgItem(window, CSV_OP_CHECK_RUN), m_bCSVTableMode);
	::EnableWindow(::GetDlgItem(window, CSV_OP_AUTOSIZE), m_bCSVTableMode && m_csvTableModel != nullptr);
}

void CEditWnd::HandleCSVOperationsCommand(WORD command)
{
	if (!m_hwndCSVOperationsDialog || !::IsWindow(m_hwndCSVOperationsDialog)) return;
	HWND window = m_hwndCSVOperationsDialog;
	auto setStatus = [window](int id, const std::wstring& text) {
		::SetWindowTextW(::GetDlgItem(window, id), text.c_str());
	};
	auto selectedColumn = [window](int id, std::size_t* column) {
		const LRESULT selected = ::SendDlgItemMessageW(window, id, CB_GETCURSEL, 0, 0);
		if (selected == CB_ERR) return false;
		const LRESULT data = ::SendDlgItemMessageW(window, id, CB_GETITEMDATA, selected, 0);
		if (data == CB_ERR || data < 0) return false;
		*column = static_cast<std::size_t>(data);
		return true;
	};
	auto readIndex = [window](int id, std::size_t* index) {
		wchar_t text[32]{};
		const int length = ::GetDlgItemTextW(window, id, text, static_cast<int>(std::size(text)));
		if (length <= 0) return false;
		wchar_t* end = nullptr;
		const unsigned long long value = std::wcstoull(text, &end, 10);
		if (end == text || *end != L'\0' || value == 0 || value > std::numeric_limits<std::size_t>::max()) return false;
		*index = static_cast<std::size_t>(value - 1);
		return true;
	};
	if (command == CSV_OP_TABLE_TOGGLE) {
		ToggleCSVTableMode();
		RefreshCSVOperationsDialog();
		return;
	}
	if (command == CSV_OP_DELIMITER) {
		const LRESULT selection = ::SendDlgItemMessageW(window, CSV_OP_DELIMITER, CB_GETCURSEL, 0, 0);
		static constexpr wchar_t delimiters[] = { L',', L'\t', L';', L'|' };
		if (selection >= 0 && selection < static_cast<LRESULT>(std::size(delimiters)))
			SetCSVDelimiter(delimiters[selection], false);
		return;
	}
	if (command == CSV_OP_FILTER_COLUMN || command == CSV_OP_SORT_COLUMN) {
		std::size_t column = 0;
		if (selectedColumn(command, &column)) {
			m_nCSVCurrentColumn = static_cast<int>(column + 1);
			RefreshCSVOperationsDialog();
		}
		return;
	}
	if (command == CSV_OP_FILTER_OPERATOR) {
		const LRESULT operation = ::SendDlgItemMessageW(window, CSV_OP_FILTER_OPERATOR, CB_GETCURSEL, 0, 0);
		::EnableWindow(::GetDlgItem(window, CSV_OP_FILTER_VALUE),
			operation != static_cast<LRESULT>(csvtable::FilterOperator::Empty) &&
			operation != static_cast<LRESULT>(csvtable::FilterOperator::NonEmpty));
		return;
	}
	if (command == CSV_OP_FILTER_LOGIC) {
		m_csvFilterLogic = ::SendDlgItemMessageW(window, CSV_OP_FILTER_LOGIC, CB_GETCURSEL, 0, 0) == 1
			? csvtable::FilterLogic::Or : csvtable::FilterLogic::And;
		ScheduleCSVTableQuery();
		RefreshCSVOperationsDialog();
		return;
	}
	if (command == CSV_OP_HEADER) {
		ToggleCSVHeader();
		RefreshCSVOperationsDialog();
		return;
	}
	if (command == CSV_OP_AUTOSIZE) {
		AutoSizeCSVTableColumns();
		return;
	}
	if (command == CSV_OP_CHECK_RUN) {
		RunCSVCheck();
		RefreshCSVOperationsDialog();
		return;
	}
	if (command == CSV_OP_FILTER_APPLY || command == CSV_OP_FILTER_CLEAR_COLUMN || command == CSV_OP_FILTER_CLEAR_ALL) {
		if (!m_bCSVTableMode || !m_csvTableModel || m_csvTableModel->ColumnCount() == 0) {
			setStatus(CSV_OP_FILTER_STATUS, L"先にテーブル表示へ切り替え、解析完了を待ってください。");
			return;
		}
		std::size_t column = 0;
		if (!selectedColumn(CSV_OP_FILTER_COLUMN, &column)) return;
		m_nCSVCurrentColumn = static_cast<int>(column + 1);
		if (command == CSV_OP_FILTER_CLEAR_ALL) m_vCSVFilters.clear();
		else if (command == CSV_OP_FILTER_CLEAR_COLUMN)
			m_vCSVFilters.erase(std::remove_if(m_vCSVFilters.begin(), m_vCSVFilters.end(),
				[column](const csvtable::Filter& filter) { return filter.column == column; }), m_vCSVFilters.end());
		if (command == CSV_OP_FILTER_APPLY) {
			const LRESULT operation = ::SendDlgItemMessageW(window, CSV_OP_FILTER_OPERATOR, CB_GETCURSEL, 0, 0);
			if (operation == CB_ERR || operation > static_cast<LRESULT>(csvtable::FilterOperator::NonEmpty)) return;
			csvtable::Filter filter;
			filter.column = column;
			filter.op = static_cast<csvtable::FilterOperator>(operation);
			wchar_t value[2048]{};
			::GetDlgItemTextW(window, CSV_OP_FILTER_VALUE, value, static_cast<int>(std::size(value)));
			filter.value = value;
			if (filter.op == csvtable::FilterOperator::Regex) {
				try { std::wregex validate(filter.value); }
				catch (const std::regex_error&) {
					setStatus(CSV_OP_FILTER_STATUS, L"正規表現が正しくありません。条件は変更していません。");
					return;
				}
			}
			m_vCSVFilters.erase(std::remove_if(m_vCSVFilters.begin(), m_vCSVFilters.end(),
				[column](const csvtable::Filter& item) { return item.column == column; }), m_vCSVFilters.end());
			m_vCSVFilters.push_back(std::move(filter));
			m_csvFilterLogic = ::SendDlgItemMessageW(window, CSV_OP_FILTER_LOGIC, CB_GETCURSEL, 0, 0) == 1
				? csvtable::FilterLogic::Or : csvtable::FilterLogic::And;
		}
		const int focused = m_hwndCSVTable ? ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_FOCUSED) : -1;
		m_nCSVSortPendingSourceRow = focused >= 0 ? static_cast<int>(CSVSourceRow(static_cast<std::size_t>(focused))) : -1;
		ScheduleCSVTableQuery();
		RefreshCSVOperationsDialog();
		return;
	}
	if (command == CSV_OP_SORT_APPLY || command == CSV_OP_SORT_REMOVE || command == CSV_OP_SORT_CLEAR_ALL) {
		if (!m_bCSVTableMode || !m_csvTableModel || m_csvTableModel->ColumnCount() == 0) {
			setStatus(CSV_OP_SORT_STATUS, L"先にテーブル表示へ切り替え、解析完了を待ってください。");
			return;
		}
		if (command == CSV_OP_SORT_CLEAR_ALL) m_vCSVSortKeys.clear();
		else {
			std::size_t column = 0;
			if (!selectedColumn(CSV_OP_SORT_COLUMN, &column)) return;
			m_nCSVCurrentColumn = static_cast<int>(column + 1);
			auto key = std::find_if(m_vCSVSortKeys.begin(), m_vCSVSortKeys.end(),
				[column](const csvtable::SortKey& item) { return item.column == column; });
			if (command == CSV_OP_SORT_REMOVE) {
				if (key != m_vCSVSortKeys.end()) m_vCSVSortKeys.erase(key);
			} else {
				const LRESULT kind = ::SendDlgItemMessageW(window, CSV_OP_SORT_KIND, CB_GETCURSEL, 0, 0);
				const LRESULT direction = ::SendDlgItemMessageW(window, CSV_OP_SORT_DIRECTION, CB_GETCURSEL, 0, 0);
				const csvtable::SortKind sortKind = kind == 1 ? csvtable::SortKind::Numeric
					: kind == 2 ? csvtable::SortKind::Date : kind == 3 ? csvtable::SortKind::Natural : csvtable::SortKind::String;
				const csvtable::SortKey updated{ column, sortKind, direction == 1 };
				if (key == m_vCSVSortKeys.end()) m_vCSVSortKeys.insert(m_vCSVSortKeys.begin(), updated);
				else { m_vCSVSortKeys.erase(key); m_vCSVSortKeys.insert(m_vCSVSortKeys.begin(), updated); }
			}
		}
		const int focused = m_hwndCSVTable ? ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_FOCUSED) : -1;
		m_nCSVSortPendingSourceRow = focused >= 0 ? static_cast<int>(CSVSourceRow(static_cast<std::size_t>(focused))) : -1;
		UpdateCSVSortIndicator();
		ScheduleCSVTableQuery();
		RefreshCSVOperationsDialog();
		return;
	}
	const bool rowCommand = command >= CSV_OP_INSERT_ROW_ABOVE && command <= CSV_OP_DELETE_ROW;
	const bool columnCommand = command >= CSV_OP_INSERT_COLUMN_LEFT && command <= CSV_OP_DELETE_COLUMN;
	if (rowCommand || columnCommand) {
		if (!m_bCSVTableMode || !m_csvTableModel || !m_csvTableSnapshot) {
			setStatus(CSV_OP_EDIT_STATUS, L"先にテーブル表示へ切り替え、解析完了を待ってください。");
			return;
		}
		std::size_t row = 0, column = 0;
		const std::size_t rowCount = m_csvTableModel->RowCount();
		const std::size_t columnCount = m_csvTableModel->ColumnCount();
		bool applied = false;
		if (rowCommand) {
			if (command == CSV_OP_APPEND_ROW) {
				applied = ApplyCSVEditBatch({ m_csvTableModel->PrepareInsertRow(rowCount) }, static_cast<int>(rowCount), 1);
			} else if (readIndex(CSV_OP_EDIT_ROW, &row) &&
				(command == CSV_OP_INSERT_ROW_ABOVE ? row <= rowCount : row < rowCount)) {
				if (command == CSV_OP_INSERT_ROW_BELOW) ++row;
				if (command == CSV_OP_DELETE_ROW) applied = ApplyCSVEditBatch({ m_csvTableModel->PrepareDeleteRow(row) });
				else applied = ApplyCSVEditBatch({ m_csvTableModel->PrepareInsertRow(row) }, static_cast<int>(row), 1);
			}
		} else {
			const auto& records = m_csvTableSnapshot->Parsed().records;
			const bool canEditColumns = !records.empty() && records.size() <= CSV_BATCH_EDIT_MAX_RECORDS &&
				m_csvTableSnapshot->Text().size() <= CSV_BATCH_EDIT_MAX_SOURCE_CHARS &&
				std::none_of(records.begin(), records.end(), [](const csvtable::Record& record) { return record.malformed; });
			if (canEditColumns && command == CSV_OP_APPEND_COLUMN) {
				m_nCSVCurrentColumn = static_cast<int>(columnCount + 1);
				const int focusedRow = m_hwndCSVTable
					? ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_FOCUSED) : -1;
				const std::size_t editRow = focusedRow >= 0
					? CSVSourceRow(static_cast<std::size_t>(focusedRow)) : 0;
				applied = ApplyCSVEditBatch(m_csvTableModel->PrepareInsertColumn(columnCount),
					static_cast<int>(editRow), static_cast<int>(columnCount + 1));
			} else if (canEditColumns && readIndex(CSV_OP_EDIT_COLUMN, &column) &&
				(command == CSV_OP_INSERT_COLUMN_LEFT ? column <= columnCount : column < columnCount)) {
				if (command == CSV_OP_INSERT_COLUMN_RIGHT) ++column;
				if (command == CSV_OP_DELETE_COLUMN) {
					applied = ApplyCSVEditBatch(m_csvTableModel->PrepareDeleteColumn(column));
					if (applied) {
						const int currentColumn = m_nCSVCurrentColumn - 1;
						m_nCSVCurrentColumn = (currentColumn > static_cast<int>(column) ? currentColumn - 1
							: currentColumn == static_cast<int>(column) ? std::max(0, static_cast<int>(column) - 1)
							: currentColumn) + 1;
					}
				} else {
					m_nCSVCurrentColumn = static_cast<int>(column + 1);
					const int focusedRow = m_hwndCSVTable
						? ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_FOCUSED) : -1;
					const std::size_t editRow = focusedRow >= 0
						? CSVSourceRow(static_cast<std::size_t>(focusedRow)) : 0;
					applied = ApplyCSVEditBatch(m_csvTableModel->PrepareInsertColumn(column),
						static_cast<int>(editRow), static_cast<int>(column + 1));
				}
			}
		}
		if (!applied) setStatus(CSV_OP_EDIT_STATUS, L"指定した位置を確認してください。列編集は不正行や大きな CSV では利用できません。");
		else setStatus(CSV_OP_EDIT_STATUS, L"編集を原文へ適用しました。テーブルを更新しています。");
		return;
	}
}

bool CEditWnd::CSVOffsetToLogicPoint(std::size_t offset, CLogicPoint* point) const
{
	const CEditDoc* document = GetDocument();
	if (!document || !point || offset > static_cast<std::size_t>(std::numeric_limits<int>::max())) return false;
	std::size_t consumed = 0;
	int lineNumber = 0;
	const CDocLine* lastLine = nullptr;
	for (const CDocLine* line = document->m_cDocLineMgr.GetDocLineTop(); line; line = line->GetNextLine()) {
		lastLine = line;
		const int length = static_cast<int>(line->GetLengthWithEOL());
		if (length < 0) return false;
		if (offset < consumed + static_cast<std::size_t>(length)) {
			*point = CLogicPoint(static_cast<int>(offset - consumed), lineNumber);
			return true;
		}
		consumed += static_cast<std::size_t>(length);
		++lineNumber;
	}
	if (!lastLine || offset != consumed || lineNumber == 0) return false;
	*point = CLogicPoint(static_cast<int>(lastLine->GetLengthWithEOL()), lineNumber - 1);
	return true;
}

void CEditWnd::BeginCSVCellEdit(int row, int column)
{
	if (!m_bCSVTableMode || !m_hwndCSVTable || row < 0 || column < 1) return;
	FinishCSVCellEdit(true);
	if (!m_csvTableModel || !m_csvTableSnapshot) return;
	if (!GetDocument() || m_csvTableModel->DocumentVersion() != GetDocument()->m_uCurlSyntaxVersion) return;
	const std::size_t dataColumn = static_cast<std::size_t>(column - 1);
	const std::size_t dataRow = CSVSourceRow(static_cast<std::size_t>(row));
	if (dataRow >= m_csvTableModel->RowCount() || dataColumn >= m_csvTableModel->ColumnCount()) return;
	const std::size_t recordIndex = m_csvTableModel->RecordIndexForRow(dataRow);
	const auto& parsed = m_csvTableSnapshot->Parsed();
	if (recordIndex >= parsed.records.size()) return;
	const csvtable::Field* field = parsed.FieldAt(parsed.records[recordIndex], dataColumn);
	if ((field && field->malformed) || (!field && parsed.records[recordIndex].malformed)) {
		SendStatusMessage(L"不正な CSV フィールドは表形式では編集できません。テキスト表示で修正してください。");
		return;
	}
	RECT rect{};
	if (!ListView_GetSubItemRect(m_hwndCSVTable, row, column, LVIR_BOUNDS, &rect)) return;
	std::wstring value;
	try {
		value = m_csvTableModel->CellSourceText(dataRow, dataColumn);
	} catch (...) {
		SendStatusMessage(L"セル編集用のメモリを確保できませんでした。");
		return;
	}
	const bool multiline = value.find_first_of(L"\r\n") != std::wstring::npos;
	if (multiline) {
		RECT client{};
		::GetClientRect(m_hwndCSVTable, &client);
		rect.bottom = std::min<LONG>(rect.bottom + DpiScaleY(80), client.bottom);
	}
	DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL;
	if (multiline) editStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL;
	HWND edit = ::CreateWindowExW(0, L"EDIT", value.c_str(), editStyle,
		rect.left, rect.top, std::max<LONG>(1, rect.right - rect.left), std::max<LONG>(1, rect.bottom - rect.top),
		m_hwndCSVTable, nullptr, CEditApp::getInstance()->GetAppInstance(), nullptr);
	if (!edit) {
		SendStatusMessage(L"セル編集欄を作成できませんでした。");
		return;
	}
	m_hwndCSVCellEdit = edit;
	m_nCSVEditingRow = row;
	m_nCSVEditingColumn = column;
	::SendMessageW(edit, EM_SETLIMITTEXT, static_cast<WPARAM>(std::numeric_limits<int>::max()), 0);
	::SendMessageW(edit, WM_SETFONT, ::SendMessageW(m_hwndCSVTable, WM_GETFONT, 0, 0), FALSE);
	::SetWindowSubclass(edit, &CEditWnd::CSVCellEditProc, 1, reinterpret_cast<DWORD_PTR>(this));
	::SendMessageW(edit, EM_SETSEL, 0, -1);
	::SetFocus(edit);
}

void CEditWnd::FinishCSVCellEdit(bool commit)
{
	if (!m_hwndCSVCellEdit || m_bCSVFinishingCellEdit) return;
	m_bCSVFinishingCellEdit = true;
	HWND edit = m_hwndCSVCellEdit;
	const int row = m_nCSVEditingRow;
	const int column = m_nCSVEditingColumn;
	std::wstring value;
	if (commit) {
		try {
			const int length = ::GetWindowTextLengthW(edit);
			if (length >= 0) {
				value.resize(static_cast<std::size_t>(length) + 1);
				::GetWindowTextW(edit, value.data(), length + 1);
				value.resize(static_cast<std::size_t>(length));
			}
		} catch (...) {
			commit = false;
			SendStatusMessage(L"セル編集結果を確保できませんでした。変更を取り消しました。");
		}
	}
	TraceCSVCellEdit(commit ? L"finish-commit" : L"finish-cancel", row, column, value.size(),
		GetDocument() ? GetDocument()->m_uCurlSyntaxVersion : 0);
	::RemoveWindowSubclass(edit, &CEditWnd::CSVCellEditProc, 1);
	m_hwndCSVCellEdit = nullptr;
	m_nCSVEditingRow = m_nCSVEditingColumn = -1;
	::DestroyWindow(edit);
	if (commit && m_csvTableModel && m_csvTableSnapshot && row >= 0 && column > 0 && GetDocument() &&
		m_csvTableModel->DocumentVersion() == GetDocument()->m_uCurlSyntaxVersion) {
		try {
			const std::size_t dataColumn = static_cast<std::size_t>(column - 1);
			const std::size_t dataRow = CSVSourceRow(static_cast<std::size_t>(row));
			if (dataRow >= m_csvTableModel->RowCount()) {
				SendStatusMessage(L"表示中のセル位置が古いため、編集を適用しませんでした。");
			} else {
				const std::wstring oldValue = m_csvTableModel->CellSourceText(dataRow, dataColumn);
				TraceCSVCellEdit(oldValue.empty() ? L"old-empty" : L"old-nonempty", row, column,
					oldValue.size(), GetDocument()->m_uCurlSyntaxVersion);
				if (value != oldValue) {
					const auto patch = m_csvTableModel->PrepareCellSourceEdit(dataRow, dataColumn, value);
					CLogicPoint logicFrom, logicTo;
					TraceCSVCellEdit(patch.valid ? L"patch-valid" : L"patch-invalid", row, column,
						patch.replacement.size(), GetDocument()->m_uCurlSyntaxVersion);
					if (patch.valid && patch.replacement.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max()) &&
						CSVOffsetToLogicPoint(patch.begin, &logicFrom) &&
						CSVOffsetToLogicPoint(patch.begin + patch.deleteLength, &logicTo)) {
						CEditView& view = GetActiveView();
						const CLogicRange logicRange(logicFrom, logicTo);
						const std::uint64_t versionBeforeEdit = GetDocument()->m_uCurlSyntaxVersion;
						// CSV mode hides the text view; discard any mouse-selection state
						// left behind there before applying this explicit source range.
						view.GetSelectionInfo().DisableSelectArea(false);
						view.GetSelectionInfo().CancelMouseSelecting();
						TraceCSVCellEdit(L"before-command", row, column, patch.replacement.size(), versionBeforeEdit);
						m_bCSVFastTableEditInProgress = true;
						// The text view is hidden in CSV mode, so its layout coordinates
						// can be stale or have zero width. Replace by the source logic range.
						view.GetCommander().Command_INSTEXT(false, patch.replacement.c_str(),
							static_cast<ptrdiff_t>(patch.replacement.size()), true, false, true, &logicRange);
						m_bCSVFastTableEditInProgress = false;
						TraceCSVCellEdit(GetDocument()->m_uCurlSyntaxVersion != versionBeforeEdit
							? L"after-command-changed" : L"after-command-unchanged", row, column,
							patch.replacement.size(), GetDocument()->m_uCurlSyntaxVersion);
						if (GetDocument()->m_uCurlSyntaxVersion != versionBeforeEdit) {
							m_nCSVSortPendingSourceRow = static_cast<int>(dataRow);
							ScheduleCSVTablePatchedSnapshot(patch, dataRow, dataColumn, value);
						} else {
							SendStatusMessage(L"CSV セルの変更が文書に反映されませんでした。");
						}
					} else {
						SendStatusMessage(L"セルの原文範囲を特定できないため、編集を適用しませんでした。");
					}
				}
			}
		} catch (...) {
			m_bCSVFastTableEditInProgress = false;
			SendStatusMessage(L"セル編集を適用できませんでした。テキスト表示へ戻して確認してください。");
		}
	} else if (commit && row >= 0 && column > 0) {
		SendStatusMessage(L"文書が更新されているため、古いセル編集を破棄しました。");
	}
	m_bCSVFinishingCellEdit = false;
}

LRESULT CALLBACK CEditWnd::CSVTableProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
	[[maybe_unused]] UINT_PTR subclassId, DWORD_PTR referenceData)
{
	auto* owner = reinterpret_cast<CEditWnd*>(referenceData);
	if (owner && (message == WM_LBUTTONDOWN ||
		(message == WM_MOUSEMOVE && owner->m_bCSVCellRangeDragging && (wParam & MK_LBUTTON) != 0))) {
		LVHITTESTINFO hit{};
		hit.pt = POINT{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		const int row = ListView_SubItemHitTest(hwnd, &hit);
		if (message == WM_LBUTTONDOWN) {
			owner->m_bCSVCellRangeActive = row >= 0 && hit.iSubItem > 0;
			owner->m_bCSVCellRangeDragging = owner->m_bCSVCellRangeActive;
			if (owner->m_bCSVCellRangeActive) {
				owner->m_nCSVCellAnchorRow = owner->m_nCSVCellCurrentRow = row;
				owner->m_nCSVCellAnchorColumn = owner->m_nCSVCellCurrentColumn = hit.iSubItem;
				owner->m_nCSVSelectedColumn = -1;
				owner->m_nCSVCurrentColumn = hit.iSubItem;
			} else {
				owner->m_nCSVCellAnchorRow = owner->m_nCSVCellAnchorColumn = -1;
				owner->m_nCSVCellCurrentRow = owner->m_nCSVCellCurrentColumn = -1;
			}
		} else if (row >= 0 && hit.iSubItem > 0) {
			owner->m_nCSVCellCurrentRow = row;
			owner->m_nCSVCellCurrentColumn = hit.iSubItem;
			owner->m_nCSVCurrentColumn = hit.iSubItem;
		}
		const LRESULT result = ::DefSubclassProc(hwnd, message, wParam, lParam);
		if (owner->m_bCSVCellRangeActive) {
			ListView_SetItemState(hwnd, -1, 0, LVIS_SELECTED);
			::InvalidateRect(hwnd, nullptr, FALSE);
			::SetTimer(owner->GetHwnd(), IDT_CSV_SELECTION_STATS, 150, nullptr);
		}
		return result;
	}
	if (owner && message == WM_LBUTTONUP && owner->m_bCSVCellRangeDragging) {
		const LRESULT result = ::DefSubclassProc(hwnd, message, wParam, lParam);
		owner->m_bCSVCellRangeDragging = false;
		::InvalidateRect(hwnd, nullptr, FALSE);
		return result;
	}
	if (message == WM_PAINT) {
		RECT invalidRect{};
		const bool paintCSVBands = owner && owner->m_bCSVTableMode &&
			::GetUpdateRect(hwnd, &invalidRect, FALSE) != FALSE;
		if (paintCSVBands) {
			const int firstItem = std::max(0, ListView_GetTopIndex(hwnd));
			const int visibleRows = std::max(1, ListView_GetCountPerPage(hwnd)) + 2;
			const int lastItem = std::min(ListView_GetItemCount(hwnd), firstItem + visibleRows);
			auto& paintText = owner->m_csvTablePaintCellText;
			for (auto cell = paintText.begin(); cell != paintText.end();) {
				if (cell->first.first < firstItem || cell->first.first >= lastItem) {
					cell = paintText.erase(cell);
				} else {
					++cell;
				}
			}
			owner->m_bCSVCollectingPaintCellText = true;
		}
		const LRESULT result = ::DefSubclassProc(hwnd, message, wParam, lParam);
		if (paintCSVBands) {
			owner->m_bCSVCollectingPaintCellText = false;
			if (HDC dc = ::GetDC(hwnd)) {
				owner->PaintCSVTableBands(dc, invalidRect);
				::ReleaseDC(hwnd, dc);
			}
		}
		return result;
	}
	if (message == WM_MOUSEWHEEL && owner && (LOWORD(wParam) & MK_CONTROL) != 0) {
		// WM_MOUSEWHEEL's key-state bits are authoritative for this event. Route
		// Ctrl+wheel through Sakura's configured wheel binding instead of asking
		// GetKeyState later from a synthetic message sent to the hidden editor.
		int keyIndex = _CTRL;
		if ((LOWORD(wParam) & MK_SHIFT) != 0) keyIndex |= _SHIFT;
		if ((::GetKeyState(VK_MENU) & 0x8000) != 0) keyIndex |= _ALT;
		const bool zoomIn = static_cast<short>(HIWORD(wParam)) > 0;
		const int binding = GetDllShareData().m_Common.m_sKeyBind
			.m_pKeyNameArr[zoomIn ? MOUSEFUNCTION_WHEELUP : MOUSEFUNCTION_WHEELDOWN]
			.m_nFuncCodeArr[keyIndex];
		CEditView& view = owner->GetActiveView();
		if (binding == F_SETFONTSIZEUP || binding == F_SETFONTSIZEDOWN) {
			const int delta = static_cast<short>(HIWORD(wParam));
			if (owner->m_nCSVZoomWheelDelta != 0 &&
				((owner->m_nCSVZoomWheelDelta < 0) != (delta < 0))) {
				owner->m_nCSVZoomWheelDelta = 0;
			}
			owner->m_nCSVZoomWheelDelta += delta;
			const int steps = std::abs(owner->m_nCSVZoomWheelDelta) / WHEEL_DELTA;
			if (steps == 0) return 0;
			owner->m_nCSVZoomWheelDelta -= (owner->m_nCSVZoomWheelDelta > 0 ? 1 : -1) * steps * WHEEL_DELTA;
			for (int step = 0; step < steps; ++step) {
				view.GetCommander().HandleCommand(static_cast<EFunctionCode>(binding), true, 0, 0, 0, 0);
			}
			owner->UpdateCSVTableFont();
			return 0;
		}
		HWND viewHwnd = view.GetHwnd();
		if (::IsWindow(viewHwnd)) {
			const LRESULT result = ::SendMessageW(viewHwnd, WM_MOUSEWHEEL, wParam, lParam);
			::SetTimer(owner->GetHwnd(), IDT_CSV_FONT_SYNC, 1, nullptr);
			return result;
		}
	}
	return ::DefSubclassProc(hwnd, message, wParam, lParam);
}

void CEditWnd::PaintCSVTableBands(HDC hdc, const RECT& invalidRect)
{
	if (!hdc || !m_hwndCSVTable || !m_csvTableModel) return;
	HWND header = ListView_GetHeader(m_hwndCSVTable);
	const int columnCount = header ? Header_GetItemCount(header) : 0;
	const int itemCount = ListView_GetItemCount(m_hwndCSVTable);
	if (columnCount <= 1 || itemCount <= 0) return;

	const int firstItem = std::max(0, ListView_GetTopIndex(m_hwndCSVTable));
	const int visibleCount = std::max(1, ListView_GetCountPerPage(m_hwndCSVTable)) + 2;
	const int lastItem = std::min(itemCount, firstItem + visibleCount);
	// Add Start 2026-12-11 Codex: Column horizontal bounds are shared by every visible report row.
	// Cache them once per paint instead of asking the ListView for every cell.
	std::vector<RECT> columnBounds;
	std::vector<bool> haveColumnBounds;
	try {
		columnBounds.resize(static_cast<std::size_t>(columnCount));
		haveColumnBounds.resize(static_cast<std::size_t>(columnCount), false);
		for (int column = 1; column < columnCount; ++column) {
			RECT bounds{};
			if (ListView_GetSubItemRect(m_hwndCSVTable, firstItem, column, LVIR_BOUNDS, &bounds)) {
				columnBounds[static_cast<std::size_t>(column)] = bounds;
				haveColumnBounds[static_cast<std::size_t>(column)] = true;
			}
		}
	} catch (...) {
		columnBounds.clear();
		haveColumnBounds.clear(); // Fall back to the original per-cell query.
	}
	// Add End 2026-12-11 Codex
	const COLORREF textColor = ListView_GetTextColor(m_hwndCSVTable);
	const int savedDC = ::SaveDC(hdc);
	::IntersectClipRect(hdc, invalidRect.left, invalidRect.top, invalidRect.right, invalidRect.bottom);
	if (HFONT font = reinterpret_cast<HFONT>(::SendMessageW(m_hwndCSVTable, WM_GETFONT, 0, 0))) {
		::SelectObject(hdc, font);
	}
	::SetBkMode(hdc, TRANSPARENT);
	::SetTextColor(hdc, textColor);
	HBRUSH stripeBrush = ::CreateSolidBrush(RGB(230, 238, 247));
	HBRUSH cellSelectionBrush = ::CreateSolidBrush(::GetSysColor(COLOR_HIGHLIGHT));
	const COLORREF selectionTextColor = ::GetSysColor(COLOR_HIGHLIGHTTEXT);
	const CEditView& view = GetActiveView();
	const auto* typeData = view.m_pTypeData;
	const COLORREF selectedColumnColor = typeData && typeData->m_ColorInfoArr[COLORIDX_SEARCH].m_bDisp
		? typeData->m_ColorInfoArr[COLORIDX_SEARCH].m_sColorAttr.m_cBACK : RGB(255, 255, 0);
	HBRUSH selectedColumnBrush = ::CreateSolidBrush(selectedColumnColor);
	for (int item = firstItem; item < lastItem; ++item) {
		RECT rowRect{};
		if (!ListView_GetItemRect(m_hwndCSVTable, item, &rowRect, LVIR_BOUNDS)) continue;
		RECT visibleRow{};
		if (!::IntersectRect(&visibleRow, &rowRect, &invalidRect)) continue;
		if ((ListView_GetItemState(m_hwndCSVTable, item, LVIS_SELECTED) & LVIS_SELECTED) != 0) continue;

		for (int subItem = 1; subItem < columnCount; ++subItem) {
			const bool selectedColumn = subItem == m_nCSVSelectedColumn;
			const bool selectedCell = m_bCSVCellRangeActive &&
				item >= std::min(m_nCSVCellAnchorRow, m_nCSVCellCurrentRow) &&
				item <= std::max(m_nCSVCellAnchorRow, m_nCSVCellCurrentRow) &&
				subItem >= std::min(m_nCSVCellAnchorColumn, m_nCSVCellCurrentColumn) &&
				subItem <= std::max(m_nCSVCellAnchorColumn, m_nCSVCellCurrentColumn);
			if (!selectedColumn && !selectedCell && ((subItem - 1) % 2) != 1) continue;
			// Mod Start 2026-12-11 Codex: Reuse the column geometry while retaining a safe fallback.
			// Previous: if (!ListView_GetSubItemRect(m_hwndCSVTable, item, subItem, LVIR_BOUNDS, &cellRect)) continue;
			RECT cellRect{};
			if (columnBounds.empty()) {
				if (!ListView_GetSubItemRect(m_hwndCSVTable, item, subItem, LVIR_BOUNDS, &cellRect)) continue;
			} else {
				if (!haveColumnBounds[static_cast<std::size_t>(subItem)]) continue;
				cellRect = columnBounds[static_cast<std::size_t>(subItem)];
				cellRect.top = rowRect.top;
				cellRect.bottom = rowRect.bottom;
			}
			// Mod End 2026-12-11 Codex
			RECT visibleCell{};
			if (!::IntersectRect(&visibleCell, &cellRect, &invalidRect)) continue;
			RECT fillRect = cellRect;
			fillRect.right = std::max(fillRect.left, fillRect.right - 1);
			fillRect.bottom = std::max(fillRect.top, fillRect.bottom - 1);
			HBRUSH background = selectedCell ? cellSelectionBrush
				: selectedColumn ? selectedColumnBrush : stripeBrush;
			if (background) ::FillRect(hdc, &fillRect, background);

			std::wstring fallbackText;
			const std::wstring* cellText = nullptr;
			const auto cachedText = m_csvTablePaintCellText.find({ item, subItem });
			if (cachedText != m_csvTablePaintCellText.end()) {
				cellText = &cachedText->second;
			} else {
				try {
					const std::size_t sourceRow = CSVSourceRow(static_cast<std::size_t>(item));
					if (sourceRow == static_cast<std::size_t>(m_nCSVOptimisticSourceRow) &&
						subItem == m_nCSVOptimisticSubItem) {
						cellText = &m_strCSVOptimisticCellValue;
					} else if (sourceRow < m_csvTableModel->RowCount()) {
						fallbackText = m_csvTableModel->CellSourceText(sourceRow, static_cast<std::size_t>(subItem - 1));
						std::replace(fallbackText.begin(), fallbackText.end(), L'\r', L' ');
						std::replace(fallbackText.begin(), fallbackText.end(), L'\n', L' ');
						cellText = &fallbackText;
					}
				} catch (...) {
					fallbackText.clear();
				}
			}
			RECT textRect = cellRect;
			textRect.left += 6;
			textRect.right -= 4;
			::SetTextColor(hdc, selectedCell ? selectionTextColor : textColor);
			if (cellText) ::DrawTextW(hdc, cellText->c_str(), -1, &textRect,
				DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
		}
	}
	if (stripeBrush) ::DeleteObject(stripeBrush);
	if (cellSelectionBrush) ::DeleteObject(cellSelectionBrush);
	if (selectedColumnBrush) ::DeleteObject(selectedColumnBrush);
	if (savedDC != 0) ::RestoreDC(hdc, savedDC);
}

LRESULT CALLBACK CEditWnd::CSVCellEditProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
	[[maybe_unused]] UINT_PTR subclassId, DWORD_PTR referenceData)
{
	auto* owner = reinterpret_cast<CEditWnd*>(referenceData);
	if (message == WM_KEYDOWN && owner) {
		if (wParam == VK_ESCAPE) {
			owner->FinishCSVCellEdit(false);
			if (owner->m_hwndCSVTable) ::SetFocus(owner->m_hwndCSVTable);
			return 0;
		}
		if (wParam == VK_RETURN) {
			const bool multiline = (::GetWindowLongPtrW(hwnd, GWL_STYLE) & ES_MULTILINE) != 0;
			const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
			if (!multiline || ctrl) {
				owner->FinishCSVCellEdit(true);
				if (owner->m_hwndCSVTable) ::SetFocus(owner->m_hwndCSVTable);
				return 0;
			}
		}
		if (wParam == VK_TAB) {
			const int row = owner->m_nCSVEditingRow;
			const std::size_t sourceRow = owner->CSVSourceRow(static_cast<std::size_t>(std::max(0, row)));
			const bool backwards = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
			int column = owner->m_nCSVEditingColumn + (backwards ? -1 : 1);
			if (column < 1) column = 1;
			if (owner->m_csvTableModel && column > static_cast<int>(owner->m_csvTableModel->ColumnCount()))
				column = static_cast<int>(owner->m_csvTableModel->ColumnCount());
			const std::uint64_t versionBefore = owner->GetDocument() ? owner->GetDocument()->m_uCurlSyntaxVersion : 0;
			owner->FinishCSVCellEdit(true);
			if (owner->m_hwndCSVTable && column > 0) {
				ListView_SetItemState(owner->m_hwndCSVTable, row, LVIS_FOCUSED | LVIS_SELECTED, LVIS_FOCUSED | LVIS_SELECTED);
				ListView_EnsureVisible(owner->m_hwndCSVTable, row, FALSE);
				owner->m_nCSVCurrentColumn = column;
				if (owner->m_csvTableModel && owner->GetDocument() &&
					owner->m_csvTableModel->DocumentVersion() == owner->GetDocument()->m_uCurlSyntaxVersion) {
					owner->BeginCSVCellEdit(row, column);
				} else if (owner->GetDocument() && owner->GetDocument()->m_uCurlSyntaxVersion != versionBefore) {
					owner->m_nCSVPendingEditRow = static_cast<int>(sourceRow);
					owner->m_nCSVPendingEditColumn = column;
				}
			}
			return 0;
		}
	}
	const LRESULT result = ::DefSubclassProc(hwnd, message, wParam, lParam);
	if (message == WM_KILLFOCUS && owner && !owner->m_bCSVFinishingCellEdit) {
		// Wait for focus to settle before reading and destroying the edit control.
		// A newer edit may close it first; the posted handler checks HWND identity.
		::PostMessageW(owner->GetHwnd(), WM_APP_CSV_FINISH_CELL_EDIT,
			reinterpret_cast<WPARAM>(hwnd), 0);
	}
	return result;
}

void CEditWnd::UpdateCSVTableLayout()
{
	if (!m_bCSVTableMode || !m_hwndCSVTable || !m_cSplitterWnd.GetHwnd()) return;
	RECT rect{};
	if (!::GetWindowRect(m_cSplitterWnd.GetHwnd(), &rect)) return;
	::MapWindowPoints(nullptr, GetHwnd(), reinterpret_cast<POINT*>(&rect), 2);
	::SetWindowPos(m_hwndCSVTable, HWND_TOP, rect.left, rect.top,
		std::max<LONG>(0, rect.right - rect.left), std::max<LONG>(0, rect.bottom - rect.top),
		SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void CEditWnd::InvalidateCSVTableColumn(int subItem)
{
	if (!m_hwndCSVTable || subItem <= 0) return;
	const int topItem = ListView_GetTopIndex(m_hwndCSVTable);
	if (topItem < 0) return;
	RECT columnRect{};
	RECT clientRect{};
	if (!ListView_GetSubItemRect(m_hwndCSVTable, topItem, subItem, LVIR_BOUNDS, &columnRect) ||
		!::GetClientRect(m_hwndCSVTable, &clientRect)) return;
	columnRect.top = clientRect.top;
	columnRect.bottom = clientRect.bottom;
	::InvalidateRect(m_hwndCSVTable, &columnRect, FALSE);
}

void CEditWnd::UpdateCSVTableFont()
{
	if (!m_hwndCSVTable || !GetDocument()) return;
	HFONT font = ::CreateFontIndirectW(&GetLogfont(true));
	if (!font) return;
	::SendMessageW(m_hwndCSVTable, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
	m_hCSVTableFont = FontHolder(font);
	if (m_hwndCSVCellEdit && ::IsWindow(m_hwndCSVCellEdit)) {
		::SendMessageW(m_hwndCSVCellEdit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
	}
}

void CEditWnd::NotifyCurlSyntaxDocumentLoaded()
{
	NotifyCurlSyntaxContentChanged(GetDocument());
}

void CEditWnd::OnCurlSyntaxDocumentTypeChanged()
{
	NotifyCurlSyntaxContentChanged(GetDocument());
	if (!IsCurlSyntaxDocument()) {
		m_bCurlSyntaxErrorListVisible = false;
		if (m_hwndCurlSyntaxErrorSummary) ::ShowWindow(m_hwndCurlSyntaxErrorSummary, SW_HIDE);
		if (m_hwndCurlSyntaxErrorList) ::ShowWindow(m_hwndCurlSyntaxErrorList, SW_HIDE);
		RECT client{};
		::GetClientRect(GetHwnd(), &client);
		OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
	}
	RefreshCurlSyntaxErrorList();
	m_cToolbar.UpdateToolbar();
}

void CEditWnd::SetCurlSyntaxRealtime(bool enabled)
{
	curlsyntax::SetRealtimeEnabled(enabled);
	m_bCurlSyntaxRuntimeEnabled = curlsyntax::IsRealtimeEnabled();
	RefreshCurlSyntaxRealtime();
}

void CEditWnd::RefreshCurlSyntaxRealtime()
{
	if (!curlsyntax::IsRealtimeEnabled()) {
		::KillTimer(GetHwnd(), IDT_CURL_SYNTAX);
		if (m_pCurlSyntaxCheckService) m_pCurlSyntaxCheckService->Cancel();
		if (auto* document = GetDocument()) {
			++document->m_uCurlSyntaxVersion;
			++document->m_uCurlSyntaxDiagnosticsGeneration;
			document->m_bCurlSyntaxResultStale = true;
			document->m_vCurlSyntaxDiagnostics.clear();
		}
		RefreshCurlSyntaxErrorList();
		m_bCurlSyntaxErrorListVisible = false;
		if (m_hwndCurlSyntaxErrorSummary) ::ShowWindow(m_hwndCurlSyntaxErrorSummary, SW_HIDE);
		if (m_hwndCurlSyntaxErrorList) ::ShowWindow(m_hwndCurlSyntaxErrorList, SW_HIDE);
		HideCurlSyntaxTooltip();
		RECT client{};
		::GetClientRect(GetHwnd(), &client);
		OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
		Views_RedrawAll();
		m_cToolbar.UpdateToolbar();
		return;
	}
	if (IsCurlSyntaxDocument()) {
		CEditDoc* document = GetDocument();
		if (document && !document->m_bCurlSyntaxResultStale) {
			if (GetHwnd()) ::SetTimer(GetHwnd(), IDT_CURL_SYNTAX, 500, nullptr);
		} else {
			NotifyCurlSyntaxDocumentLoaded();
			::KillTimer(GetHwnd(), IDT_CURL_SYNTAX);
			RunCurlSyntaxCheck(false);
		}
	}
	m_cToolbar.UpdateToolbar();
}

void CEditWnd::RunCurlSyntaxCheck(bool manual)
{
	CEditDoc* document = GetDocument();
	if (!enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CurlSyntax)
		|| !document || (!manual && !curlsyntax::IsRealtimeEnabled()) || !IsCurlSyntaxDocument()) return;
	std::wstring snapshot;
	for (const CDocLine* line = document->m_cDocLineMgr.GetDocLineTop(); line; line = line->GetNextLine()) {
		const CLogicInt length = line->GetLengthWithEOL();
		if (length > CLogicInt(0)) snapshot.append(line->GetPtr(), static_cast<size_t>(static_cast<int>(length)));
	}
	if (!m_pCurlSyntaxCheckService) m_pCurlSyntaxCheckService = std::make_unique<curlsyntax::CheckService>();
	const HWND resultWindow = GetHwnd();
	m_pCurlSyntaxCheckService->Schedule(document->m_uCurlSyntaxDocumentId,
		document->m_uCurlSyntaxVersion, std::move(snapshot),
		[this, resultWindow](curlsyntax::CheckResult result) {
			{
				std::lock_guard<std::mutex> lock(m_curlSyntaxMailboxMutex);
				m_curlSyntaxMailbox = std::move(result);
			}
			if (!::PostMessage(resultWindow, MYWM_CURL_SYNTAX_RESULT, 0, 0)) {
				std::lock_guard<std::mutex> lock(m_curlSyntaxMailboxMutex);
				m_curlSyntaxMailbox.reset();
			}
		}, true, manual);
}

void CEditWnd::RunCurlSyntaxCheckNow()
{
	RunCurlSyntaxCheck(true);
}

void CEditWnd::AcceptCurlSyntaxResult()
{
	std::optional<curlsyntax::CheckResult> result;
	{
		std::lock_guard<std::mutex> lock(m_curlSyntaxMailboxMutex);
		result.swap(m_curlSyntaxMailbox);
	}
	CEditDoc* document = GetDocument();
	if (!result || !document || (!curlsyntax::IsRealtimeEnabled() && !result->manual) || !IsCurlSyntaxDocument()) return;
	if (result->documentId != document->m_uCurlSyntaxDocumentId
		|| result->version != document->m_uCurlSyntaxVersion) return;
	document->m_vCurlSyntaxDiagnostics = std::move(result->diagnostics);
	++document->m_uCurlSyntaxDiagnosticsGeneration;
	document->m_bCurlSyntaxResultStale = false;
	RefreshCurlSyntaxErrorList();
	if (!document->m_vCurlSyntaxDiagnostics.empty()) {
		CreateCurlSyntaxErrorList();
		m_bCurlSyntaxErrorListVisible = m_hwndCurlSyntaxErrorList != nullptr;
		if (m_bCurlSyntaxErrorListVisible) {
			if (m_hwndCurlSyntaxErrorSummary) ::ShowWindow(m_hwndCurlSyntaxErrorSummary, SW_SHOW);
			::ShowWindow(m_hwndCurlSyntaxErrorList, SW_SHOW);
			RECT client{};
			::GetClientRect(GetHwnd(), &client);
			OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
		}
	} else {
		SendStatusMessage(L"構文チェック完了, エラーはありません。");
	}
	Views_RedrawAll();
}

void CEditWnd::CreateCurlSyntaxErrorList()
{
	if (m_hwndCurlSyntaxErrorList) return;
	INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_LISTVIEW_CLASSES };
	::InitCommonControlsEx(&controls);
	m_hwndCurlSyntaxErrorSummary = ::CreateWindowExW(0, L"STATIC", L"",
		WS_CHILD | SS_LEFT | SS_CENTERIMAGE,
		0, 0, 0, 0, GetHwnd(), nullptr, CEditApp::getInstance()->GetAppInstance(), nullptr);
	m_hwndCurlSyntaxErrorList = ::CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
		WS_CHILD | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
		0, 0, 0, 0, GetHwnd(), nullptr, CEditApp::getInstance()->GetAppInstance(), nullptr);
	if (!m_hwndCurlSyntaxErrorList) {
		if (m_hwndCurlSyntaxErrorSummary) {
			::DestroyWindow(m_hwndCurlSyntaxErrorSummary);
			m_hwndCurlSyntaxErrorSummary = nullptr;
		}
		return;
	}
	if (m_hwndCurlSyntaxErrorSummary) {
		::SendMessageW(m_hwndCurlSyntaxErrorSummary, WM_SETFONT,
			reinterpret_cast<WPARAM>(::GetStockObject(DEFAULT_GUI_FONT)), FALSE);
	}
	::SetWindowSubclass(m_hwndCurlSyntaxErrorList, &CEditWnd::CurlSyntaxErrorListProc, 1, reinterpret_cast<DWORD_PTR>(this));
	ListView_SetExtendedListViewStyle(m_hwndCurlSyntaxErrorList, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
	const wchar_t* titles[] = { L"種別", L"ファイル名", L"行", L"列", L"コード", L"メッセージ" };
	const int widths[] = { 78, 180, 58, 58, 92, 360 };
	for (int i = 0; i < 6; ++i) {
		LVCOLUMNW column{};
		column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
		column.pszText = const_cast<LPWSTR>(titles[i]);
		column.cx = DpiScaleX(widths[i]);
		column.iSubItem = i;
		ListView_InsertColumn(m_hwndCurlSyntaxErrorList, i, &column);
	}
	RefreshCurlSyntaxErrorList();
}

LRESULT CALLBACK CEditWnd::CurlSyntaxErrorListProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
	UINT_PTR subclassId, DWORD_PTR refData)
{
	auto* owner = reinterpret_cast<CEditWnd*>(refData);
	if (!owner) return ::DefSubclassProc(hwnd, message, wParam, lParam);
	const int resizeGrip = DpiScaleY(6);
	if (message == WM_LBUTTONDOWN && GET_Y_LPARAM(lParam) <= resizeGrip) {
		owner->m_bCurlSyntaxErrorListDragging = true;
		::SetCapture(hwnd);
		::SetCursor(::LoadCursor(nullptr, IDC_SIZENS));
		return 0;
	}
	if (message == WM_MOUSEMOVE && GET_Y_LPARAM(lParam) <= resizeGrip) {
		::SetCursor(::LoadCursor(nullptr, IDC_SIZENS));
	}
	if (message == WM_MOUSEMOVE && owner->m_bCurlSyntaxErrorListDragging) {
		POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
		::MapWindowPoints(hwnd, owner->GetHwnd(), &point, 1);
		RECT client{};
		::GetClientRect(owner->GetHwnd(), &client);
		int contentBottom = client.bottom;
		if (HWND status = owner->m_cStatusBar.GetStatusHwnd()) {
			RECT statusRect{};
			::GetWindowRect(status, &statusRect);
			::MapWindowPoints(nullptr, owner->GetHwnd(), reinterpret_cast<POINT*>(&statusRect), 2);
			contentBottom = statusRect.top;
		}
		const int minHeight = DpiScaleY(80);
		const int maxHeight = std::max<int>(minHeight, static_cast<int>((contentBottom - DpiScaleY(100)) / 2));
		owner->m_nCurlSyntaxErrorListHeight = DpiUnscaleY(std::clamp<int>(contentBottom - point.y, minHeight, maxHeight));
		owner->OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
		::SetCursor(::LoadCursor(nullptr, IDC_SIZENS));
		return 0;
	}
	if (message == WM_LBUTTONUP && owner->m_bCurlSyntaxErrorListDragging) {
		owner->m_bCurlSyntaxErrorListDragging = false;
		if (::GetCapture() == hwnd) ::ReleaseCapture();
		curlsyntax::SetErrorListHeight(owner->m_nCurlSyntaxErrorListHeight);
		return 0;
	}
	if (message == WM_CAPTURECHANGED) owner->m_bCurlSyntaxErrorListDragging = false;
	if (message == WM_NCDESTROY) ::RemoveWindowSubclass(hwnd, &CEditWnd::CurlSyntaxErrorListProc, subclassId);
	return ::DefSubclassProc(hwnd, message, wParam, lParam);
}

void CEditWnd::RefreshCurlSyntaxErrorList()
{
	if (!m_hwndCurlSyntaxErrorList && !m_hwndCurlSyntaxErrorSummary) return;
	const CEditDoc* document = GetDocument();
	if (m_bCSVValidationListActive) {
		std::size_t errors = 0;
		std::size_t warnings = 0;
		for (const auto& diagnostic : m_vCSVValidationDiagnostics) {
			if (diagnostic.severity == csvtable::Severity::Error) ++errors;
			else ++warnings;
		}
		if (m_hwndCurlSyntaxErrorSummary) {
			std::wstring summary = m_bCSVValidationStale
				? L"CSVチェック中 / 文書変更後は再チェックが必要です"
				: L"CSV エラー " + std::to_wstring(errors) + L" 件 / 警告 " + std::to_wstring(warnings) + L" 件";
			::SetWindowTextW(m_hwndCurlSyntaxErrorSummary, summary.c_str());
		}
		if (!m_hwndCurlSyntaxErrorList) return;
		ListView_DeleteAllItems(m_hwndCurlSyntaxErrorList);
		if (m_bCSVValidationStale) {
			LVITEMW item{};
			item.mask = LVIF_TEXT;
			item.iItem = 0;
			item.pszText = const_cast<LPWSTR>(L"文書が変更されたため、CSVチェック結果は古くなっています。再チェックしてください。");
			ListView_InsertItem(m_hwndCurlSyntaxErrorList, &item);
			return;
		}
		if (m_vCSVValidationDiagnostics.empty()) {
			LVITEMW item{};
			item.mask = LVIF_TEXT;
			item.iItem = 0;
			item.pszText = const_cast<LPWSTR>(L"CSV エラーはありません");
			ListView_InsertItem(m_hwndCurlSyntaxErrorList, &item);
			return;
		}
		const std::wstring fileName = document ? document->m_cDocFile.GetFileName() : L"";
		for (std::size_t i = 0; i < m_vCSVValidationDiagnostics.size(); ++i) {
			const auto& diagnostic = m_vCSVValidationDiagnostics[i];
			const std::wstring severity = diagnostic.severity == csvtable::Severity::Error ? L"Error" : L"Warning";
			const std::wstring location = L"R" + std::to_wstring(diagnostic.record) +
				L" / L" + std::to_wstring(diagnostic.physicalLine);
			const std::wstring column = std::to_wstring(diagnostic.column) +
				(diagnostic.columnName.empty() ? L"" : L" (" + diagnostic.columnName + L")");
			LVITEMW item{};
			item.mask = LVIF_TEXT | LVIF_PARAM;
			item.iItem = static_cast<int>(i);
			item.lParam = static_cast<LPARAM>(diagnostic.textOffset);
			item.pszText = const_cast<LPWSTR>(severity.c_str());
			const int index = ListView_InsertItem(m_hwndCurlSyntaxErrorList, &item);
			if (index < 0) continue;
			ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 1, const_cast<LPWSTR>(fileName.c_str()));
			ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 2, const_cast<LPWSTR>(location.c_str()));
			ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 3, const_cast<LPWSTR>(column.c_str()));
			ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 4, const_cast<LPWSTR>(diagnostic.code.c_str()));
			ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 5, const_cast<LPWSTR>(diagnostic.message.c_str()));
		}
		return;
	}
	if (m_hwndCurlSyntaxErrorSummary) {
		std::wstring summary;
		if (document && document->m_bCurlSyntaxResultStale) {
			summary = L"構文チェック中";
		} else {
			const auto errorCount = document ? std::count_if(document->m_vCurlSyntaxDiagnostics.begin(),
				document->m_vCurlSyntaxDiagnostics.end(), [](const auto& diagnostic) {
					return diagnostic.severity == curlsyntax::Severity::Error;
				}) : 0;
			summary = L"エラー合計: " + std::to_wstring(errorCount) + L" 件";
		}
		::SetWindowTextW(m_hwndCurlSyntaxErrorSummary, summary.c_str());
	}
	if (!m_hwndCurlSyntaxErrorList) return;
	ListView_DeleteAllItems(m_hwndCurlSyntaxErrorList);
	if (!document || document->m_vCurlSyntaxDiagnostics.empty()) {
		LVITEMW item{};
		item.mask = LVIF_TEXT;
		item.iItem = 0;
		item.pszText = const_cast<LPWSTR>(L"構文エラーはありません");
		ListView_InsertItem(m_hwndCurlSyntaxErrorList, &item);
		return;
	}
	const std::wstring fileName = document->m_cDocFile.GetFileName();
	for (size_t i = 0; i < document->m_vCurlSyntaxDiagnostics.size(); ++i) {
		const auto& diagnostic = document->m_vCurlSyntaxDiagnostics[i];
		const std::wstring severity = diagnostic.severity == curlsyntax::Severity::Error ? L"Error" : L"Warning";
		const std::wstring row = std::to_wstring(diagnostic.line);
		const std::wstring column = std::to_wstring(diagnostic.column);
		const std::wstring code(diagnostic.code.begin(), diagnostic.code.end());
		LVITEMW item{};
		item.mask = LVIF_TEXT | LVIF_PARAM;
		item.iItem = static_cast<int>(i);
		item.lParam = static_cast<LPARAM>(i);
		item.pszText = const_cast<LPWSTR>(severity.c_str());
		const int index = ListView_InsertItem(m_hwndCurlSyntaxErrorList, &item);
		ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 1, const_cast<LPWSTR>(fileName.c_str()));
		ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 2, const_cast<LPWSTR>(row.c_str()));
		ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 3, const_cast<LPWSTR>(column.c_str()));
		ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 4, const_cast<LPWSTR>(code.c_str()));
		ListView_SetItemText(m_hwndCurlSyntaxErrorList, index, 5, const_cast<LPWSTR>(diagnostic.message.c_str()));
	}
}

void CEditWnd::ToggleCurlSyntaxErrorList()
{
	CreateCurlSyntaxErrorList();
	if (!m_hwndCurlSyntaxErrorList) return;
	m_bCurlSyntaxErrorListVisible = !m_bCurlSyntaxErrorListVisible;
	if (m_hwndCurlSyntaxErrorSummary) ::ShowWindow(m_hwndCurlSyntaxErrorSummary, m_bCurlSyntaxErrorListVisible ? SW_SHOW : SW_HIDE);
	::ShowWindow(m_hwndCurlSyntaxErrorList, m_bCurlSyntaxErrorListVisible ? SW_SHOW : SW_HIDE);
	RECT client{};
	::GetClientRect(GetHwnd(), &client);
	OnSize(SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
}

void CEditWnd::GoToCurlSyntaxDiagnostic(size_t index)
{
	CEditDoc* document = GetDocument();
	if (!document || document->m_bCurlSyntaxResultStale || index >= document->m_vCurlSyntaxDiagnostics.size()) return;
	const auto& diagnostic = document->m_vCurlSyntaxDiagnostics[index];
	CLayoutPoint layoutPosition;
	document->m_cLayoutMgr.LogicToLayout(CLogicPoint(diagnostic.column - 1, diagnostic.line - 1), &layoutPosition);
	GetActiveView().GetCaret().MoveCursor(layoutPosition, true);
	GetActiveView().GetCaret().m_nCaretPosX_Prev = layoutPosition.x;
	GetActiveView().Redraw();
}

void CEditWnd::GoToCSVValidationDiagnostic(std::size_t textOffset)
{
	CEditDoc* document = GetDocument();
	if (!document || m_bCSVValidationStale || m_uCSVValidationVersion != document->m_uCurlSyntaxVersion) return;
	if (m_bCSVTableMode && m_csvTableModel && m_hwndCSVTable) {
		const std::size_t displayRows = m_bCSVTableViewOrderIdentity
			? m_csvTableModel->RowCount() : m_vCSVTableViewRows.size();
		for (std::size_t row = 0; row < displayRows; ++row) {
			const std::size_t sourceRow = CSVSourceRow(row);
			const std::size_t recordIndex = m_csvTableModel->RecordIndexForRow(sourceRow);
			const auto& parsed = m_csvTableSnapshot->Parsed();
			if (recordIndex >= parsed.records.size()) continue;
			const auto& record = parsed.records[recordIndex];
			if (textOffset >= record.rawBegin && textOffset <= record.rawBegin + record.rawLength) {
				ListView_SetItemState(m_hwndCSVTable, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
				ListView_SetItemState(m_hwndCSVTable, static_cast<int>(row), LVIS_SELECTED | LVIS_FOCUSED,
					LVIS_SELECTED | LVIS_FOCUSED);
				ListView_EnsureVisible(m_hwndCSVTable, static_cast<int>(row), FALSE);
				if (!m_vCSVValidationDiagnostics.empty()) {
					for (const auto& diagnostic : m_vCSVValidationDiagnostics) {
						if (diagnostic.textOffset == textOffset) {
							m_nCSVCurrentColumn = static_cast<int>(diagnostic.column);
							break;
						}
					}
				}
				::SetFocus(m_hwndCSVTable);
				return;
			}
		}
		if (!m_vCSVFilters.empty()) {
			m_uCSVValidationPendingOffset = textOffset;
			m_nCSVSortPendingSourceRow = -1;
			m_vCSVFilters.clear();
			ScheduleCSVTableQuery();
			if (m_vCSVSortKeys.empty()) {
				m_uCSVValidationPendingOffset = static_cast<std::size_t>(-1);
				GoToCSVValidationDiagnostic(textOffset);
			}
			return;
		}
	}
	CLogicPoint logic;
	if (!CSVOffsetToLogicPoint(textOffset, &logic)) return;
	CLayoutPoint layoutPosition;
	document->m_cLayoutMgr.LogicToLayout(logic, &layoutPosition);
	GetActiveView().GetCaret().MoveCursor(layoutPosition, true);
	GetActiveView().GetCaret().m_nCaretPosX_Prev = layoutPosition.x;
	GetActiveView().Redraw();
}

void CEditWnd::NavigateAutomaticMarker(bool forward)
{
	CEditDoc* document = GetDocument();
	const auto* marker = CWordMarker::Instance().AutomaticWord(document);
	if (!document || !marker || marker->empty()) return;

	const CLogicPoint caret = GetActiveView().GetCaret().GetCaretLogicPos();
	const int currentLine = static_cast<int>(caret.y);
	const int currentColumn = static_cast<int>(caret.x);
	int targetLine = -1;
	int targetColumn = -1;
	int firstLine = -1;
	int firstColumn = -1;
	int lastLine = -1;
	int lastColumn = -1;
	int lineNumber = 0;
	for (const CDocLine* line = document->m_cDocLineMgr.GetDocLineTop(); line; line = line->GetNextLine(), ++lineNumber) {
		const int length = static_cast<int>(line->GetLengthWithoutEOL());
		const std::wstring_view text = length > 0
			? std::wstring_view(line->GetPtr(), static_cast<size_t>(length))
			: std::wstring_view{};
		size_t position = 0;
		while ((position = text.find(std::wstring_view(*marker), position)) != std::wstring_view::npos) {
			const int column = static_cast<int>(position);
			if (firstLine < 0) { firstLine = lineNumber; firstColumn = column; }
			lastLine = lineNumber; lastColumn = column;
			const bool afterCaret = lineNumber > currentLine || (lineNumber == currentLine && column > currentColumn);
			const bool beforeCaret = lineNumber < currentLine || (lineNumber == currentLine && column < currentColumn);
			if (forward && afterCaret && targetLine < 0) { targetLine = lineNumber; targetColumn = column; }
			if (!forward && beforeCaret) { targetLine = lineNumber; targetColumn = column; }
			++position;
		}
	}
	if (targetLine < 0) {
		targetLine = forward ? firstLine : lastLine;
		targetColumn = forward ? firstColumn : lastColumn;
	}
	if (targetLine < 0) return;
	CLayoutPoint layoutPosition;
	document->m_cLayoutMgr.LogicToLayout(CLogicPoint(targetColumn, targetLine), &layoutPosition);
	CLayoutPoint layoutEnd;
	document->m_cLayoutMgr.LogicToLayout(
		CLogicPoint(targetColumn + static_cast<int>(marker->size()), targetLine), &layoutEnd);
	auto& view = GetActiveView();
	view.GetCaret().MoveCursor(layoutPosition, true);
	view.GetCaret().m_nCaretPosX_Prev = layoutPosition.x;
	view.GetSelectionInfo().SetSelectArea(CLayoutRange(layoutPosition, layoutEnd));
	view.GetSelectionInfo().DrawSelectArea();
	view.Redraw();
}

void CEditWnd::NavigateCurlSyntaxError(bool forward)
{
	const CEditDoc* document = GetDocument();
	if (!document || document->m_bCurlSyntaxResultStale || document->m_vCurlSyntaxDiagnostics.empty()) return;
	const CLogicPoint current = GetActiveView().GetCaret().GetCaretLogicPos();
	size_t target = forward ? 0 : document->m_vCurlSyntaxDiagnostics.size() - 1;
	if (forward) {
		for (size_t i = 0; i < document->m_vCurlSyntaxDiagnostics.size(); ++i) {
			const auto& d = document->m_vCurlSyntaxDiagnostics[i];
			if (d.line - 1 > static_cast<int>(current.y) || (d.line - 1 == static_cast<int>(current.y) && d.column - 1 > static_cast<int>(current.x))) { target = i; break; }
		}
	} else {
		for (size_t i = document->m_vCurlSyntaxDiagnostics.size(); i-- > 0;) {
			const auto& d = document->m_vCurlSyntaxDiagnostics[i];
			if (d.line - 1 < static_cast<int>(current.y) || (d.line - 1 == static_cast<int>(current.y) && d.column - 1 < static_cast<int>(current.x))) { target = i; break; }
		}
	}
	GoToCurlSyntaxDiagnostic(target);
}

void CEditWnd::UpdateCurlSyntaxHover(const CLayoutPoint& layoutPosition, POINT screenPosition, bool foldGutterHover)
{
	const CEditDoc* document = GetDocument();
	std::wstring tooltipText;
	if (document && foldGutterHover && document->m_cLayoutMgr.IsCodeFoldSupported()) {
		const CLayout* row = document->m_cLayoutMgr.SearchLineByLayoutY(layoutPosition.y);
		if (row && row->GetLogicOffset() == CLogicInt(0)
			&& document->m_cLayoutMgr.IsCodeFoldCollapsedAtLine(row->GetLogicLineNo())) {
			if (const auto* region = document->m_cLayoutMgr.FindCodeFoldAtLine(row->GetLogicLineNo())) {
				tooltipText = L"折りたたみ: " + region->kind + L"（" +
					std::to_wstring(document->m_cLayoutMgr.GetCodeFoldHiddenLineCount(row->GetLogicLineNo())) + L" 行）";
				const size_t previewEnd = region->firstLine + (std::min)(size_t(3), region->lastLine - region->firstLine);
				for (size_t lineNo = region->firstLine + 1; lineNo <= previewEnd; ++lineNo) {
					const CDocLine* line = document->m_cDocLineMgr.GetLine(CLogicInt(static_cast<Int>(lineNo)));
					if (!line) continue;
					const size_t previewLength = static_cast<size_t>((std::max)(0, static_cast<Int>(line->GetLengthWithoutEOL())));
					std::wstring_view preview;
					if (previewLength > 0) preview = std::wstring_view(line->GetPtr(), previewLength);
					while (!preview.empty() && std::iswspace(preview.front())) preview.remove_prefix(1);
					if (preview.size() > 96) preview = preview.substr(0, 96);
					tooltipText += L"\n";
					tooltipText.append(preview);
				}
			}
		}
	}
	const curlsyntax::Diagnostic* found = nullptr;
	if (tooltipText.empty() && document && !document->m_bCurlSyntaxResultStale && IsCurlSyntaxDocument()) {
		CLogicPoint logicPosition;
		document->m_cLayoutMgr.LayoutToLogic(layoutPosition, &logicPosition);
		const int line = static_cast<int>(logicPosition.y) + 1;
		const int column = static_cast<int>(logicPosition.x) + 1;
		for (const auto& diagnostic : document->m_vCurlSyntaxDiagnostics) {
			if (diagnostic.line == line && (diagnostic.column == column || static_cast<int>(layoutPosition.x) <= 0)) { found = &diagnostic; break; }
		}
	}
	if (tooltipText.empty() && !found) {
		HideCurlSyntaxTooltip();
		return;
	}
	if (!m_hwndCurlSyntaxTooltip) {
		m_hwndCurlSyntaxTooltip = ::CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
			WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
			GetHwnd(), nullptr, CEditApp::getInstance()->GetAppInstance(), nullptr);
		if (!m_hwndCurlSyntaxTooltip) return;
		TOOLINFOW tool{};
		tool.cbSize = sizeof(tool);
		tool.uFlags = TTF_TRACK | TTF_ABSOLUTE;
		tool.hwnd = GetHwnd();
		tool.uId = 1;
		tool.lpszText = const_cast<LPWSTR>(L"");
		::SendMessageW(m_hwndCurlSyntaxTooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
	}
	if (tooltipText.empty()) {
		m_strCurlSyntaxTooltip = found->message + L"\n行：" + std::to_wstring(found->line) +
			L"\n列：" + std::to_wstring(found->column) + L"\nエラーコード：" +
			std::wstring(found->code.begin(), found->code.end());
	} else {
		m_strCurlSyntaxTooltip = std::move(tooltipText);
	}
	TOOLINFOW tool{};
	tool.cbSize = sizeof(tool);
	tool.hwnd = GetHwnd();
	tool.uId = 1;
	tool.lpszText = m_strCurlSyntaxTooltip.data();
	::SendMessageW(m_hwndCurlSyntaxTooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tool));
	::SendMessageW(m_hwndCurlSyntaxTooltip, TTM_TRACKPOSITION, 0,
		MAKELONG(screenPosition.x + DpiScaleX(12), screenPosition.y + DpiScaleY(18)));
	::SendMessageW(m_hwndCurlSyntaxTooltip, TTM_TRACKACTIVATE, TRUE, reinterpret_cast<LPARAM>(&tool));
}

void CEditWnd::HideCurlSyntaxTooltip()
{
	if (m_hwndCurlSyntaxTooltip) {
		TOOLINFOW tool{};
		tool.cbSize = sizeof(tool);
		tool.hwnd = GetHwnd();
		tool.uId = 1;
		::SendMessageW(m_hwndCurlSyntaxTooltip, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&tool));
	}
}

//! ドキュメントリスナ：セーブ後
// 2008.02.02 kobake
void CEditWnd::OnAfterSave([[maybe_unused]] const SSaveInfo& sSaveInfo)
{
	//ビュー再描画
	this->Views_RedrawAll();

	//キャプションの更新を行う
	UpdateCaption();

	/* キャレットの行桁位置を表示する */
	GetActiveView().GetCaret().ShowCaretPosInfo();
}

void CEditWnd::UpdateCaption()
{
	if( !GetActiveView().GetDrawSwitch() )return;

	const  CommonSetting& Common = GetDllShareData().m_Common;

	const auto pszWindowCaptionFormat = IsActiveApp()
		? Common.m_sWindow.m_szWindowCaptionActive
		: Common.m_sWindow.m_szWindowCaptionInactive;

	const auto pszTabCaptionFormat = Common.m_sTabBar.m_szTabWndCaption;

	wchar_t	pszCap[1024];

	//キャプション更新
	CSakuraEnvironment::ExpandParameter( pszWindowCaptionFormat, pszCap, int(std::size(pszCap)) );
	::SetWindowText( GetHwnd(), pszCap );
	EnsureTitleBarCopyMenu(GetHwnd(),
		GetDocument() && GetDocument()->m_cDocFile.GetFilePathClass().IsValidPath());

	//タブウインドウのファイル名を通知
	CSakuraEnvironment::ExpandParameter( pszTabCaptionFormat, pszCap, int(std::size(pszCap)) );
	ChangeFileNameNotify( pszCap,
		GetListeningDoc()->m_cDocFile.GetFilePath(),
		CEditApp::getInstance()->m_pcGrepAgent->m_bGrepMode ); // 2006.01.28 ryoji ファイル名、Grepモードパラメータを追加
}

//!< ウィンドウ生成用の矩形を取得
void CEditWnd::_GetWindowRectForInit(
	CMyRect* rcResult,
	int nGroup [[maybe_unused]],
	const STabGroupInfo& sTabGroupInfo
) const
{
	/* ウィンドウサイズ継承 */
	int	nWinCX, nWinCY;
	//	2004.05.13 Moca m_Common.m_eSaveWindowSizeをBOOLからenumに変えたため
	if( WINSIZEMODE_DEF != m_pShareData->m_Common.m_sWindow.m_eSaveWindowSize ){
		nWinCX = m_pShareData->m_Common.m_sWindow.m_nWinSizeCX;
		nWinCY = m_pShareData->m_Common.m_sWindow.m_nWinSizeCY;
	}else{
		nWinCX = CW_USEDEFAULT;
		nWinCY = 0;
	}

	/* ウィンドウサイズ指定 */
	EditInfo fi;
	CCommandLine::getInstance()->GetEditInfo(&fi);
	if( fi.m_nWindowSizeX >= 0 ){
		nWinCX = fi.m_nWindowSizeX;
	}
	if( fi.m_nWindowSizeY >= 0 ){
		nWinCY = fi.m_nWindowSizeY;
	}

	/* ウィンドウ位置指定 */
	int nWinOX, nWinOY;
	nWinOX = CW_USEDEFAULT;
	nWinOY = 0;
	// ウィンドウ位置固定
	//	2004.05.13 Moca 保存したウィンドウ位置を使う場合は共有メモリからセット
	if( WINSIZEMODE_DEF != m_pShareData->m_Common.m_sWindow.m_eSaveWindowPos ){
		nWinOX =  m_pShareData->m_Common.m_sWindow.m_nWinPosX;
		nWinOY =  m_pShareData->m_Common.m_sWindow.m_nWinPosY;
	}

	//	2004.05.13 Moca マルチディスプレイでは負の値も有効なので，
	//	未設定の判定方法を変更．(負の値→CW_USEDEFAULT)
	if( fi.m_nWindowOriginX != CW_USEDEFAULT ){
		nWinOX = fi.m_nWindowOriginX;
	}
	if( fi.m_nWindowOriginY != CW_USEDEFAULT ){
		nWinOY = fi.m_nWindowOriginY;
	}

	// 必要なら、タブグループにフィットするよう、変更
	if(sTabGroupInfo.IsValid()){
		RECT rcWork, rcMon;
		GetMonitorWorkRect( sTabGroupInfo.hwndTop, &rcWork, &rcMon );

		const WINDOWPLACEMENT& wpTop = sTabGroupInfo.wpTop;
		nWinCX = wpTop.rcNormalPosition.right  - wpTop.rcNormalPosition.left;
		nWinCY = wpTop.rcNormalPosition.bottom - wpTop.rcNormalPosition.top;
		nWinOX = wpTop.rcNormalPosition.left   + (rcWork.left - rcMon.left);
		nWinOY = wpTop.rcNormalPosition.top    + (rcWork.top - rcMon.top);
	}

	//結果
	rcResult->SetXYWH(nWinOX,nWinOY,nWinCX,nWinCY);
}

HWND CEditWnd::_CreateMainWindow(int nGroup, const STabGroupInfo& sTabGroupInfo)
{
	// -- -- -- -- ウィンドウクラス登録 -- -- -- -- //
	WNDCLASSEX	wc;
	//	Apr. 27, 2000 genta
	//	サイズ変更時のちらつきを抑えるためCS_HREDRAW | CS_VREDRAW を外した
	wc.style			= CS_DBLCLKS | CS_BYTEALIGNCLIENT | CS_BYTEALIGNWINDOW;
	wc.lpfnWndProc		= CEditWndProc;
	wc.cbClsExtra		= 0;
	wc.cbWndExtra		= sizeof(LONG_PTR) * 1;                                  //拡張領域を1個確保。
	wc.hInstance		= G_AppInstance();
	//	Dec, 2, 2002 genta アイコン読み込み方法変更
	wc.hIcon			= GetAppIcon( G_AppInstance(), ICON_DEFAULT_APP, FN_APP_ICON, false );

	wc.hCursor			= nullptr/*LoadCursor( NULL, IDC_ARROW )*/;
	wc.hbrBackground	= (HBRUSH)nullptr/*(COLOR_3DSHADOW + 1)*/;
	wc.lpszMenuName		= nullptr;	// MAKEINTRESOURCE( IDR_MENU1 );	2010/5/16 Uchi
	wc.lpszClassName	= GSTR_EDITWINDOWNAME;

	//	Dec. 6, 2002 genta
	//	small icon指定のため RegisterClassExに変更
	wc.cbSize			= sizeof( wc );
	wc.hIconSm			= GetAppIcon( G_AppInstance(), ICON_DEFAULT_APP, FN_APP_ICON, true );
	ATOM	atom = RegisterClassEx( &wc );
	if( 0 == atom ){
		//	2004.05.13 Moca return NULLを有効にした
		return nullptr;
	}

	//矩形取得
	CMyRect rc;
	_GetWindowRectForInit(&rc, nGroup, sTabGroupInfo);

	//作成
	HWND hwndResult = ::CreateWindowEx(
		0,				 	// extended window style
		GSTR_EDITWINDOWNAME,		// pointer to registered class name
		GSTR_EDITWINDOWNAME,		// pointer to window name
		WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,	// window style
		rc.left,			// horizontal position of window
		rc.top,				// vertical position of window
		rc.Width(),			// window width
		rc.Height(),		// window height
		nullptr,				// handle to parent or owner window
		nullptr,				// handle to menu or child-window identifier
		G_AppInstance(),		// handle to application instance
		nullptr				// pointer to window-creation data
	);
	return hwndResult;
}

void CEditWnd::_GetTabGroupInfo(
	STabGroupInfo* pTabGroupInfo,
	int& nGroup
) const
{
	HWND hwndTop = nullptr;
	WINDOWPLACEMENT	wpTop = {0};

	//From Here @@@ 2003.05.31 MIK
	//タブウインドウの場合は現状値を指定
	if( m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd && !m_pShareData->m_Common.m_sTabBar.m_bDispTabWndMultiWin )
	{
		if( nGroup < 0 )	// 不正なグループID
			nGroup = 0;	// グループ指定無し（最近アクティブのグループに入れる）
		EditNode*	pEditNode = CAppNodeGroupHandle(nGroup).GetEditNodeAt(0);	// グループの先頭ウィンドウ情報を取得	// 2007.06.20 ryoji
		hwndTop = pEditNode? pEditNode->GetHwnd(): nullptr;

		if( hwndTop )
		{
			//	Sep. 11, 2003 MIK 新規TABウィンドウの位置が上にずれないように
			// 2007.06.20 ryoji 非プライマリモニタまたはタスクバーを動かした後でもずれないように

			wpTop.length = sizeof(wpTop);
			if( ::GetWindowPlacement( hwndTop, &wpTop ) ){	// 現在の先頭ウィンドウから位置を取得
				if( wpTop.showCmd == SW_SHOWMINIMIZED )
					wpTop.showCmd = pEditNode->m_showCmdRestore;
			}
			else{
				hwndTop = nullptr;
			}
		}
	}
	//To Here @@@ 2003.05.31 MIK

	//結果
	pTabGroupInfo->hwndTop = hwndTop;
	pTabGroupInfo->wpTop = wpTop;
}

void CEditWnd::_AdjustInMonitor(const STabGroupInfo& sTabGroupInfo)
{
	RECT	rcOrg;
	RECT	rcDesktop;
//	int		nWork;

	//	May 01, 2004 genta マルチモニタ対応
	::GetMonitorWorkRect( GetHwnd(), &rcDesktop );
	::GetWindowRect( GetHwnd(), &rcOrg );

	// 2005.11.23 Moca マルチモニタ等で問題があったため計算方法変更
	/* ウィンドウ位置調整 */
	if( rcOrg.bottom > rcDesktop.bottom ){
		rcOrg.top -= rcOrg.bottom - rcDesktop.bottom;
		rcOrg.bottom = rcDesktop.bottom;	//@@@ 2002.01.08
	}
	if( rcOrg.right > rcDesktop.right ){
		rcOrg.left -= rcOrg.right - rcDesktop.right;
		rcOrg.right = rcDesktop.right;	//@@@ 2002.01.08
	}

	if( rcOrg.top < rcDesktop.top ){
		rcOrg.bottom += rcDesktop.top - rcOrg.top;
		rcOrg.top = rcDesktop.top;
	}
	if( rcOrg.left < rcDesktop.left ){
		rcOrg.right += rcDesktop.left - rcOrg.left;
		rcOrg.left = rcDesktop.left;
	}

	/* ウィンドウサイズ調整 */
	if( rcOrg.bottom > rcDesktop.bottom ){
		//rcOrg.bottom = rcDesktop.bottom - 1;	//@@@ 2002.01.08
		rcOrg.bottom = rcDesktop.bottom;	//@@@ 2002.01.08
	}
	if( rcOrg.right > rcDesktop.right ){
		//rcOrg.right = rcDesktop.right - 1;	//@@@ 2002.01.08
		rcOrg.right = rcDesktop.right;	//@@@ 2002.01.08
	}

	//From Here @@@ 2003.06.13 MIK
	if( m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd
		&& !m_pShareData->m_Common.m_sTabBar.m_bDispTabWndMultiWin
		&& sTabGroupInfo.hwndTop )
	{
		// 現在の先頭ウィンドウから WS_EX_TOPMOST 状態を引き継ぐ	// 2007.05.18 ryoji
		DWORD dwExStyle = (DWORD)::GetWindowLongPtr( sTabGroupInfo.hwndTop, GWL_EXSTYLE );
		::SetWindowPos( GetHwnd(), (dwExStyle & WS_EX_TOPMOST)? HWND_TOPMOST: HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE );

		//タブウインドウ時は現状を維持
		{
			// 初回表示のアニメーション効果を抑止する

			// 先頭ウィンドウの背後で画面描画してから手前に出す（ツールバーやビューのちらつきを抑える）
			// ここでは、あとで正式に適用されるはずのドキュメントタイプを仮設定して一時描画しておく（ビューの配色切替によるちらつきを抑える）
			// さらに、タイプを戻して画面を無効化だけしておく（何らかの原因で途中停止した場合にはもとのタイプ色で再描画されるように ← 例えばファイルサイズが大きすぎる警告を出すときなど）
			// ※ 正攻法とはいえないかもしれないがあちこち手を入れることなく簡潔に済ませられるのでこうしておく
			CTypeConfig cTypeOld, cTypeNew(-1);
			cTypeOld = GetDocument()->m_cDocType.GetDocumentType();	// 現在のタイプ
			{
				EditInfo ei, mruei;
				CCommandLine::getInstance()->GetEditInfo( &ei );
				if( ei.m_szDocType[0] != '\0' ){
					cTypeNew = CDocTypeManager().GetDocumentTypeOfExt( ei.m_szDocType );
				}else{
					if( CMRUFile().GetEditInfo( ei.m_szPath, &mruei ) && 0 < mruei.m_nTypeId ){
						cTypeNew = CDocTypeManager().GetDocumentTypeOfId(mruei.m_nTypeId);
					}
					if( !cTypeNew.IsValidType() ){
						if( ei.m_szPath[0] ){
							cTypeNew = CDocTypeManager().GetDocumentTypeOfPath( ei.m_szPath );
						}else{
							cTypeNew = cTypeOld;
						}
					}
				}
			}
			GetDocument()->m_cDocType.SetDocumentType( cTypeNew, true, true );	// 仮設定

			// 可能な限り画面描画の様子が見えないよう一時的に先頭ウィンドウの後ろに配置
			::SetWindowPos( GetHwnd(), sTabGroupInfo.hwndTop, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE );

			// アニメーション効果は一時的に OFF にする
			ANIMATIONINFO ai = {sizeof(ANIMATIONINFO)};
			::SystemParametersInfo( SPI_GETANIMATION, sizeof(ANIMATIONINFO), &ai, 0 );
			int iMinAnimateOld = ai.iMinAnimate;
			ai.iMinAnimate = 0;
			::SystemParametersInfo( SPI_SETANIMATION, sizeof(ANIMATIONINFO), &ai, 0 );

			// 可視化する（最大化のときは次の ::ShowWindow() で手前に出てしまうので、アニメーション除去効果はあるがクライアント領域のちらつきは抑えきれない）
			int nCmdShow = ( sTabGroupInfo.wpTop.showCmd == SW_SHOWMAXIMIZED )? SW_SHOWMAXIMIZED: SW_SHOWNOACTIVATE;
			::ShowWindow( GetHwnd(), nCmdShow );
			::UpdateWindow( GetHwnd() );	// 画面更新
			::BringWindowToTop( GetHwnd() );
			::ShowWindowAsync(sTabGroupInfo.hwndTop, SW_HIDE );	// 以前の先頭ウィンドウはここで消しておかないと消えるアニメーションが見える場合がある

			// アニメーション効果を戻す
			ai.iMinAnimate = iMinAnimateOld;
			::SystemParametersInfo( SPI_SETANIMATION, sizeof(ANIMATIONINFO), &ai, 0 );

			// アイドリング開始時にその時点のタイプ別設定色で再描画されるようにしておく
			GetDocument()->m_cDocType.SetDocumentType( cTypeOld, true, true );	// タイプ戻し
			::InvalidateRect( GetHwnd(), nullptr, TRUE );	// 画面無効化
		}
	}
	else
	{
		::SetWindowPos(
			GetHwnd(), nullptr,
			rcOrg.left, rcOrg.top,
			rcOrg.right - rcOrg.left, rcOrg.bottom - rcOrg.top,
			SWP_NOOWNERZORDER | SWP_NOZORDER
		);

		/* ウィンドウサイズ継承 */
		if( WINSIZEMODE_DEF != m_pShareData->m_Common.m_sWindow.m_eSaveWindowSize &&
			m_pShareData->m_Common.m_sWindow.m_nWinSizeType == SIZE_MAXIMIZED ){
			::ShowWindow( GetHwnd(), SW_SHOWMAXIMIZED );
		}else
		// 2004.05.14 Moca ウィンドウサイズを直接指定する場合は、最小化表示を受け入れる
		if( WINSIZEMODE_SET == m_pShareData->m_Common.m_sWindow.m_eSaveWindowSize &&
			m_pShareData->m_Common.m_sWindow.m_nWinSizeType == SIZE_MINIMIZED ){
			::ShowWindow( GetHwnd(), SW_SHOWMINIMIZED );
		}
		else{
			::ShowWindow( GetHwnd(), SW_SHOW );
		}
	}
	//To Here @@@ 2003.06.13 MIK
}

/*!
	作成

	@date 2002.03.07 genta nDocumentType追加
	@date 2007.06.26 ryoji nGroup追加
	@date 2008.04.19 ryoji 初回アイドリング検出用ゼロ秒タイマーのセット処理を追加
*/
HWND CEditWnd::Create(
	[[maybe_unused]] const CEditDoc* pcEditDoc,
	CImageListMgr*	pcIcons,	//!< [in] Image List
	int				nGroup		//!< [in] グループID
)
{
	MY_RUNNINGTIMER( cRunningTimer, L"CEditWnd::Create" );

	wmemset( m_pszMenubarMessage, L' ', MENUBAR_MESSAGE_MAX_LEN );	// null終端は不要

	//	Dec. 4, 2002 genta
	InitMenubarMessageFont();

	// 2009.01.17 nasukoji	ホイールスクロール有無状態をクリア
	ClearMouseState();

	// ウィンドウ毎にアクセラレータテーブルを作成する
	CreateAccelTbl();

	//ウィンドウ数制限
	if( m_pShareData->m_sNodes.m_nEditArrNum >= MAX_EDITWINDOWS ){	//最大値修正	//@@@ 2003.05.31 MIK
		OkMessage( nullptr, LS(STR_MAXWINDOW), MAX_EDITWINDOWS );
		return nullptr;
	}

	//タブグループ情報取得
	STabGroupInfo sTabGroupInfo;
	_GetTabGroupInfo(&sTabGroupInfo, nGroup);

	// -- -- -- -- ウィンドウ作成 -- -- -- -- //
	HWND hWnd = _CreateMainWindow(nGroup, sTabGroupInfo);
	if(!hWnd)return nullptr;
	m_hWnd = hWnd;
	EnsureTitleBarCopyMenu(hWnd,
		pcEditDoc && pcEditDoc->m_cDocFile.GetFilePathClass().IsValidPath());

	DarkMode::setDarkTitleBarEx(hWnd, true);

	// 初回アイドリング検出用のゼロ秒タイマーをセットする	// 2008.04.19 ryoji
	// ゼロ秒タイマーが発動（初回アイドリング検出）したら MYWM_FIRST_IDLE を起動元プロセスにポストする。
	// ※起動元での起動先アイドリング検出については CControlTray::OpenNewEditor を参照
	::SetTimer( GetHwnd(), IDT_FIRST_IDLE, 0, nullptr );

	/* 編集ウィンドウリストへの登録 */
	// 2011.01.12 ryoji この処理は以前はウィンドウ可視化よりも後の位置にあった
	// Vista/7 での初回表示アニメーション抑止（rev1868）とのからみで、ウィンドウが可視化される時点でタブバーに全タブが揃っていないと見苦しいのでここに移動。
	// AddEditWndList() で自ウィンドウにポストされる MYWM_TAB_WINDOW_NOTIFY(TWNT_ADD) はタブバー作成後の初回アイドリング時に処理されるので特に問題は無いはず。
	if( !CAppNodeGroupHandle(nGroup).AddEditWndList( GetHwnd() ) ){	// 2007.06.26 ryoji nGroup引数追加
		OkMessage( GetHwnd(), LS(STR_MAXWINDOW), MAX_EDITWINDOWS );
		::DestroyWindow( GetHwnd() );
		m_hWnd = hWnd = nullptr;
		return hWnd;
	}

	//コモンコントロール初期化
	MyInitCommonControls();

	//イメージ、ヘルパなどの作成
	m_cMenuDrawer.Create( G_AppInstance(), GetHwnd(), pcIcons );
	m_cToolbar.Create( pcIcons );
	// Add Start 2026-12-11 Codex: A newly opened window imports current fixed markers.
	::PostMessageW(GetHwnd(), WordMarkerSyncRequest(), 0, 0);
	// Add End 2026-12-11 Codex

	// プラグインコマンドを登録する
	RegisterPluginCommand();

	SelectCharWidthCache( CWM_FONT_MINIMAP, CWM_CACHE_LOCAL ); // Init
	InitCharWidthCache( m_pcViewFontMiniMap->GetLogfont(), CWM_FONT_MINIMAP );
	SelectCharWidthCache( CWM_FONT_EDIT, GetLogfontCacheMode() );
	InitCharWidthCache( GetLogfont() );

	// -- -- -- -- 子ウィンドウ作成 -- -- -- -- //

	/* 分割フレーム作成 */
	m_cSplitterWnd.Create( GetHwnd() );

	/* ビュー */
	GetView(0).Create( m_cSplitterWnd.GetHwnd(), GetDocument(), 0, TRUE, false  );
	GetView(0).OnSetFocus();

	/* 子ウィンドウの設定 */
	HWND        hWndArr[2];
	hWndArr[0] = GetView(0).GetHwnd();
	hWndArr[1] = nullptr;
	m_cSplitterWnd.SetChildWndArr( hWndArr );

	MY_TRACETIME( cRunningTimer, L"View created" );

	// -- -- -- -- 各種バー作成 -- -- -- -- //

	// メインメニュー
	LayoutMainMenu();

	/* ツールバー */
	LayoutToolBar();

	/* ステータスバー */
	LayoutStatusBar();

	/* ファンクションキー バー */
	LayoutFuncKey();

	/* タブウインドウ */
	LayoutTabBar();

	// ミニマップ
	LayoutMiniMap();

	/* バーの配置終了 */
	EndLayoutBars( FALSE );

	DarkMode::setChildCtrlsTheme(hWnd);
	DarkMode::setWindowMenuBarSubclass(hWnd);
	DarkMode::setChildCtrlsSubclassAndTheme(hWnd);

	// -- -- -- -- その他調整など -- -- -- -- //

	// 画面表示直前にDispatchEventを有効化する
	::SetWindowLongPtr( GetHwnd(), GWLP_USERDATA, (LONG_PTR)this );

	// デスクトップからはみ出さないようにする
	_AdjustInMonitor(sTabGroupInfo);

	// ドロップされたファイルを受け入れる
	::DragAcceptFiles( GetHwnd(), TRUE );
	m_pcDropTarget->Register_DropTarget( m_hWnd );	// 右ボタンドロップ用	// 2008.06.20 ryoji

	//アクティブ情報
	m_bIsActiveApp = ( ::GetActiveWindow() == GetHwnd() );	// 2007.03.08 ryoji

	// PeekMessageの結果を受け取る構造体
	MSG msg{};

	// メッセージキューを作成する
	::PeekMessageW(&msg, hWnd, WM_USER, WM_USER, PM_NOREMOVE);

	// エディタ－トレイ間でのUI特権分離の確認（Vista UIPI機能） 2007.06.07 ryoji
	if (const auto hWndTray = m_pShareData->m_sHandles.m_hwndTray) {
		// 戻り値取得用変数（成功するとhWndが返って来る）
		DWORD_PTR dwRes = 0;

		// コントロールプロセスにMYWM_UIPI_CHECKを送る
		::SendMessageTimeoutW(hWndTray, MYWM_UIPI_CHECK, 0L, LPARAM(hWnd), SMTO_NORMAL, 10000, &dwRes);

		// メッセージ返送を回収する（とれない場合もあるが問題はない。）
		::PeekMessageW(&msg, hWnd, MYWM_UIPI_CHECK, MYWM_UIPI_CHECK, PM_REMOVE | PM_QS_SENDMESSAGE);

		if (!dwRes) {	// 送信失敗
			TopErrorMessage( GetHwnd(),
				LS(STR_ERR_DLGEDITWND02)
			);
			::DestroyWindow( GetHwnd() );
			m_hWnd = hWnd = nullptr;
			return hWnd;
		}
	}

	CShareData::getInstance()->SetTraceOutSource( GetHwnd() );	// TraceOut()起動元ウィンドウの設定	// 2006.06.26 ryoji

	//	Aug. 29, 2003 wmlhq
	m_nTimerCount = 0;
	/* タイマーを起動 */ // タイマーのIDと間隔を変更 20060128 aroka
	if( 0 == ::SetTimer( GetHwnd(), IDT_EDIT, 500, nullptr ) ){
		WarningMessage( GetHwnd(), LS(STR_ERR_DLGEDITWND03) );
	}
	// ツールバーのタイマーを分離した 20060128 aroka
	Timer_ONOFF( true );

	//デフォルトのIMEモード設定
	GetDocument()->m_cDocEditor.SetImeMode( GetDocument()->m_cDocType.GetDocumentAttribute().m_nImeState );

	return GetHwnd();
}

//! 起動時のファイルオープン処理
void CEditWnd::OpenDocumentWhenStart(
	const SLoadInfo& _sLoadInfo		//!< [in]
)
{
	if( _sLoadInfo.cFilePath.Length() ){
		::ShowWindow( GetHwnd(), SW_SHOW );
		//	Oct. 03, 2004 genta コード確認は設定に依存
		SLoadInfo	sLoadInfo = _sLoadInfo;
		bool		bReadResult = GetDocument()->m_cDocFileOperation.FileLoadWithoutAutoMacro(&sLoadInfo);	// 自動実行マクロは後で別の場所で実行される
		if( !bReadResult ){
			/* ファイルが既に開かれている */
			if( sLoadInfo.bOpened ){
				::PostMessageAny( GetHwnd(), WM_CLOSE, 0, 0 );
				// 2004.07.12 Moca return NULLだと、メッセージループを通らずにそのまま破棄されてしまい、タブの終了処理が抜ける
				//	この後は正常ルートでメッセージループに入った後WM_CLOSEを受信して直ちにCLOSE & DESTROYとなる．
				//	その中で編集ウィンドウの削除が行われる．
			}
		}
	}
}

void CEditWnd::SetDocumentTypeWhenCreate(
	ECodeType		nCharCode,		//!< [in] 漢字コード
	bool			bViewMode,		//!< [in] ビューモードで開くかどうか
	CTypeConfig		nDocumentType	//!< [in] 文書タイプ．-1のとき強制指定無し．
)
{
	//	Mar. 7, 2002 genta 文書タイプの強制指定
	//	Jun. 4 ,2004 genta ファイル名指定が無くてもタイプ強制指定を有効にする
	if( nDocumentType.IsValidType() ){
		GetDocument()->m_cDocType.SetDocumentType( nDocumentType, true );
		//	2002/05/07 YAZAKI タイプ別設定一覧の一時適用のコードを流用
		GetDocument()->m_cDocType.LockDocumentType();
	}

	// 文字コードの指定	2008/6/14 Uchi
	if( IsValidCodeType( nCharCode ) || nDocumentType.IsValidType() ){
		const STypeConfig& types = GetDocument()->m_cDocType.GetDocumentAttribute();
		ECodeType eDefaultCharCode = types.m_encoding.m_eDefaultCodetype;
		if( !IsValidCodeType( nCharCode ) ){
			nCharCode = eDefaultCharCode;	// 直接コード指定がなければタイプ指定のデフォルト文字コードを使用
		}
		if( nCharCode == eDefaultCharCode ){	// デフォルト文字コードと同じ文字コードが選択されたとき
			GetDocument()->SetDocumentEncoding( nCharCode, types.m_encoding.m_bDefaultBom );
			GetDocument()->m_cDocEditor.m_cNewLineCode = types.m_encoding.m_eDefaultEoltype;
		}
		else{
			GetDocument()->SetDocumentEncoding( nCharCode, CCodeTypeName( nCharCode ).IsBomDefOn() );
			GetDocument()->m_cDocEditor.m_cNewLineCode = EEolType::cr_and_lf;
		}
	}

	//	Jun. 4 ,2004 genta ファイル名指定が無くてもビューモード強制指定を有効にする
	CAppMode::getInstance()->SetViewMode(bViewMode);

	if( nDocumentType.IsValidType() ){
		/* 設定変更を反映させる */
		GetDocument()->OnChangeSetting();	// <--- 内部に BlockingHook() 呼び出しがあるので溜まった描画がここで実行される
	}
}

/*! メインメニューの配置処理
	@date 2010/05/16 Uchi
	@date 2012/10/18 syat 各国語対応
*/
void CEditWnd::LayoutMainMenu()
{
	WCHAR		szLabel[300];
	WCHAR		szKey[10];

	const auto pcMenu = &m_pShareData->m_Common.m_sMainMenu;

	HWND		hWnd = GetHwnd();
	int 		j;
	int 		nCount;
	LPCWSTR		pszName;

	const auto hMenu = ::CreateMenu();

	for (int i = 0; i < MAX_MAINMENU_TOP && pcMenu->m_nMenuTopIdx[i] >= 0; i++) {
		nCount = ( i >= MAX_MAINMENU_TOP || pcMenu->m_nMenuTopIdx[i+1] < 0 ? pcMenu->m_nMainMenuNum : pcMenu->m_nMenuTopIdx[i+1] )
				- pcMenu->m_nMenuTopIdx[i];		// メニュー項目数
		const auto cMainMenu = &pcMenu->m_cMainMenuTbl[pcMenu->m_nMenuTopIdx[i]];
		switch (cMainMenu->m_nType) {
		case T_NODE:
			// ラベル未設定かつFunctionコードがありならストリングテーブルから取得 2012/10/18 syat 各国語対応
			pszName = ( cMainMenu->m_sName[0] == L'\0' && cMainMenu->m_nFunc != F_NODE )
								? LS( cMainMenu->m_nFunc ) : cMainMenu->m_sName;
			::AppendMenu( hMenu, MF_POPUP | MF_STRING | (nCount<=1 ? MF_GRAYED : 0), (UINT_PTR)CreatePopupMenu(),
				CKeyBind::MakeMenuLabel( pszName, cMainMenu->m_sKey ) );
			break;
		case T_LEAF:
			/* メニューラベルの作成 */
			// 2014.05.04 Moca プラグイン/マクロ等を置けるようにFunccode2Nameを使うように
			GetDocument()->m_cFuncLookup.Funccode2Name( cMainMenu->m_nFunc, szLabel, int(std::size(szLabel)) );
			wcscpy( szKey, cMainMenu->m_sKey );
			if (CKeyBind::GetMenuLabel(
				G_AppInstance(),
				m_pShareData->m_Common.m_sKeyBind.m_nKeyNameArrNum,
				m_pShareData->m_Common.m_sKeyBind.m_pKeyNameArr,
				cMainMenu->m_nFunc,
				szLabel,
				cMainMenu->m_sKey,
				FALSE,
				int(std::size(szLabel))) == nullptr) {
				wcscpy( szLabel, L"?" );
			}
			::AppendMenu( hMenu, MF_STRING, cMainMenu->m_nFunc, szLabel );
			break;
		case T_SEPARATOR:
			::AppendMenu( hMenu, MF_SEPARATOR, 0, nullptr );
			break;
		case T_SPECIAL:
			nCount = 0;
			switch (cMainMenu->m_nFunc) {
			case F_WINDOW_LIST:				// ウィンドウリスト
				EditNode*	pEditNodeArr;
				nCount = CAppNodeManager::getInstance()->GetOpenedWindowArr( &pEditNodeArr, TRUE );
				delete [] pEditNodeArr;
				break;
			case F_FILE_USED_RECENTLY:		// 最近使ったファイル
				{
					CRecentFile	cRecentFile;
					nCount = cRecentFile.GetViewCount();
				}
				break;
			case F_FOLDER_USED_RECENTLY:	// 最近使ったフォルダー
				{
					CRecentFolder	cRecentFolder;
					nCount = cRecentFolder.GetViewCount();
				}
				break;
			case F_CUSTMENU_LIST:			// カスタムメニューリスト
				//	右クリックメニュー
				if (m_pShareData->m_Common.m_sCustomMenu.m_nCustMenuItemNumArr[0] > 0) {
					nCount++;
				}
				//	カスタムメニュー
				for (j = 1; j < MAX_CUSTOM_MENU; ++j) {
					if (m_pShareData->m_Common.m_sCustomMenu.m_nCustMenuItemNumArr[j] > 0) {
						nCount++;
					}
				}
				break;
			case F_USERMACRO_LIST:			// 登録済みマクロリスト
				for (j = 0; j < MAX_CUSTMACRO; ++j) {
					MacroRec *mp = &m_pShareData->m_Common.m_sMacro.m_MacroTable[j];
					if (mp->IsEnabled()) {
						nCount++;
					}
				}
				break;
			case F_PLUGIN_LIST:				// プラグインコマンドリスト
				//プラグインコマンドを提供するプラグインを列挙する
				{
					const CJackManager* pcJackManager = CJackManager::getInstance();

					CPlug::Array plugs = pcJackManager->GetPlugs( PP_COMMAND );
					for( CPlug::ArrayIter it = plugs.cbegin(); it != plugs.cend(); it++ ){
						nCount++;
					}
				}
				break;
			default:
				break;
			}
			::AppendMenu( hMenu, MF_POPUP | MF_STRING | (nCount<=0 ? MF_GRAYED : 0), (UINT_PTR)CreatePopupMenu(),
				CKeyBind::MakeMenuLabel( LS(cMainMenu->m_nFunc), cMainMenu->m_sKey ) );
			break;
		}
	}
	HMENU hMenuOld = ::GetMenu( hWnd );
	SetMenu( hWnd, hMenu );
	if( hMenuOld ){
		DestroyMenu( hMenuOld );
	}

	DarkMode::setWindowMenuBarSubclass(hWnd);
	DrawMenuBar( hWnd );
}

/*! ツールバーの配置処理
	@date 2006.12.19 ryoji 新規作成
*/
void CEditWnd::LayoutToolBar( void )
{
	if( m_pShareData->m_Common.m_sWindow.m_bDispTOOLBAR ){	/* ツールバーを表示する */
		m_cToolbar.CreateToolBar();
		m_cToolbar.UpdateToolbar();
	}else{
		m_cToolbar.DestroyToolBar();
	}
}

/*! ステータスバーの配置処理
	@date 2006.12.19 ryoji 新規作成
*/
void CEditWnd::LayoutStatusBar( void )
{
	if( m_pShareData->m_Common.m_sWindow.m_bDispSTATUSBAR ){	/* ステータスバーを表示する */
		/* ステータスバー作成 */
		m_cStatusBar.CreateStatusBar();
	}
	else{
		/* ステータスバー破棄 */
		m_cStatusBar.DestroyStatusBar();
	}
}

/*! ファンクションキーの配置処理
	@date 2006.12.19 ryoji 新規作成
*/
void CEditWnd::LayoutFuncKey( void )
{
	if( m_pShareData->m_Common.m_sWindow.m_bDispFUNCKEYWND ){	/* ファンクションキーを表示する */
		if( nullptr == m_cFuncKeyWnd.GetHwnd() ){
			bool	bSizeBox;
			if( m_pShareData->m_Common.m_sWindow.m_nFUNCKEYWND_Place == 0 ){	/* ファンクションキー表示位置／0:上 1:下 */
				bSizeBox = false;
			}else{
				bSizeBox = true;
				/* ステータスバーがあるときはサイズボックスを表示しない */
				if( m_cStatusBar.GetStatusHwnd() ){
					bSizeBox = false;
				}
			}
			m_cFuncKeyWnd.Open( G_AppInstance(), GetHwnd(), GetDocument(), bSizeBox );
		}
	}else{
		m_cFuncKeyWnd.Close();
	}
}

/*! タブバーの配置処理
	@date 2006.12.19 ryoji 新規作成
*/
void CEditWnd::LayoutTabBar( void )
{
	if( m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd ){	/* タブバーを表示する */
		if( nullptr == m_cTabWnd.GetHwnd() ){
			m_cTabWnd.Open( G_AppInstance(), GetHwnd() );
			// タブバーが後から作成された場合、ダークモードのテーマを適用する
			if( IsDarkModeActive() ){
				DarkMode::setChildCtrlsSubclassAndTheme( m_cTabWnd.GetHwnd() );
			}
		}else{
			m_cTabWnd.UpdateStyle();
		}
	}else{
		m_cTabWnd.Close();
		m_cTabWnd.SizeBox_ONOFF(false);
	}
}

/*! ミニマップの配置処理
	@date 2014.07.14 新規作成
*/
void CEditWnd::LayoutMiniMap( void )
{
	if( m_pShareData->m_Common.m_sWindow.m_bDispMiniMap ){	/* タブバーを表示する */
		if( !m_cMiniMapView.GetHwnd() ){
			m_cMiniMapView.Create( GetHwnd() );
		}
	}else{
		if( m_cMiniMapView.GetHwnd() ){
			m_cMiniMapView.Close();
		}
	}
}

/*! バーの配置終了処理
	@date 2006.12.19 ryoji 新規作成
	@date 2007.03.04 ryoji 印刷プレビュー時はバーを隠す
	@date 2011.01.21 ryoji アウトライン画面にゴミが描画されるのを抑止する
*/
void CEditWnd::EndLayoutBars( BOOL bAdjust/* = TRUE*/ )
{
	int nCmdShow = m_pPrintPreview? SW_HIDE: SW_SHOW;
	if (const auto hwndToolBar = (nullptr != m_cToolbar.GetRebarHwnd()) ? m_cToolbar.GetRebarHwnd() : m_cToolbar.GetToolbarHwnd())
		::ShowWindow( hwndToolBar, nCmdShow );
	if( m_cStatusBar.GetStatusHwnd() )
		::ShowWindow( m_cStatusBar.GetStatusHwnd(), nCmdShow );
	if( nullptr != m_cFuncKeyWnd.GetHwnd() )
		::ShowWindow( m_cFuncKeyWnd.GetHwnd(), nCmdShow );
	if( nullptr != m_cTabWnd.GetHwnd() )
		::ShowWindow( m_cTabWnd.GetHwnd(), nCmdShow );
	if( nullptr != m_cDlgFuncList.GetHwnd() && m_cDlgFuncList.IsDocking() ){
		::ShowWindow( m_cDlgFuncList.GetHwnd(), nCmdShow );
		// アウトラインを最背後にしておく（ゴミ描画の抑止策）
		// この対策以前は、アウトラインを下ドッキングしている状態で、
		// メニューから[ファンクションキーを表示]/[ステータスバーを表示]を実行して非表示のバーをアウトライン直下に表示したり、
		// その後、ウィンドウの下部境界を上下ドラッグしてサイズ変更するとゴミが現れることがあった。
		::SetWindowPos( m_cDlgFuncList.GetHwnd(), HWND_BOTTOM, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE );
	}
	if( m_cMiniMapView.GetHwnd() ){
		::ShowWindow( m_cMiniMapView.GetHwnd(), nCmdShow );
	}

	if( bAdjust )
	{
		RECT		rc;
		m_cSplitterWnd.DoSplit( -1, -1 );
		::GetClientRect( GetHwnd(), &rc );
		auto nWinSizeType = m_nWinSizeType;
		::SendMessage( GetHwnd(), WM_SIZE, 0, 0 ); // ツールバーの表示ON/OFFを行うとちらつきが発生する事への対策
		::SendMessage( GetHwnd(), WM_SIZE, nWinSizeType, MAKELONG( rc.right - rc.left, rc.bottom - rc.top ) );
		::RedrawWindow( GetHwnd(), nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_UPDATENOW );	// ステータスバーに必要？

		GetActiveView().SetIMECompFormPos();
	}
}

static inline BOOL MyIsDialogMessage(HWND hwnd, MSG* msg)
{
	if(hwnd==nullptr)return FALSE;
	return ::IsDialogMessage(hwnd, msg);
}

//複数プロセス版
/* メッセージループ */
//2004.02.17 Moca GetMessageのエラーチェック
void CEditWnd::MessageLoop( void )
{
	MSG	msg;
	int ret;

	auto hWndDM = GetHwnd();
	DarkMode::setDarkWndNotifySafeEx(hWndDM, false, true);

	while(GetHwnd())
	{
		//メッセージ取得
		ret = GetMessage(&msg,nullptr,0,0);
		if(ret== 0)break; //WM_QUIT
		if(ret==-1)break; //GetMessage失敗
		// A filter edit is not a dialog. Resolve its configured save accelerator
		// before IsDialogMessage or toolbar preprocessing can consume the key.
		const HWND focusedWindow = ::GetFocus();
		CEditView& activeView = GetActiveView();
		const HWND activeViewWindow = activeView.GetHwnd();
		const bool editorHasFocus = focusedWindow == activeViewWindow ||
			(activeViewWindow && ::IsChild(activeViewWindow, focusedWindow));
		const bool csvEditorHasFocus = m_bCSVTableMode && m_hwndCSVTable &&
			(focusedWindow == m_hwndCSVTable || ::IsChild(m_hwndCSVTable, focusedWindow));
		if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
			wchar_t tracePath[32768]{};
			const DWORD tracePathLength = ::GetEnvironmentVariableW(L"SAKURA_SEARCH_ENTER_TRACE", tracePath,
				static_cast<DWORD>(std::size(tracePath)));
			if (tracePathLength > 0 && tracePathLength < std::size(tracePath)) {
				CNativeW traceSelection;
				const bool hasSelection = activeView.GetSelectionInfo().IsTextSelected() &&
					!activeView.GetSelectionInfo().IsBoxSelecting() && activeView.GetSelectedDataSimple(traceSelection);
				HANDLE traceFile = ::CreateFileW(tracePath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
					nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
				if (traceFile != INVALID_HANDLE_VALUE) {
					wchar_t traceLine[512]{};
					const int selectionLength = hasSelection ? traceSelection.GetStringLength() : 0;
					const int keyLength = static_cast<int>(std::min<std::size_t>(activeView.m_strCurSearchKey.size(), 80));
					const int traceLength = _snwprintf_s(traceLine, std::size(traceLine), _TRUNCATE,
						L"msg=%p focus=%p active=%p root=%p editor=%d csv=%d selected=%d chars=%d query='%.*ls' key='%.*ls'\\r\\n",
						reinterpret_cast<void*>(msg.hwnd), reinterpret_cast<void*>(focusedWindow),
						reinterpret_cast<void*>(activeViewWindow), reinterpret_cast<void*>(GetHwnd()),
						editorHasFocus ? 1 : 0, csvEditorHasFocus ? 1 : 0, hasSelection ? 1 : 0,
						selectionLength, selectionLength, hasSelection ? traceSelection.GetStringPtr() : L"",
						keyLength, activeView.m_strCurSearchKey.c_str());
					if (traceLength > 0) {
						DWORD written = 0;
						::WriteFile(traceFile, traceLine, static_cast<DWORD>(traceLength * sizeof(wchar_t)), &written, nullptr);
					}
					::CloseHandle(traceFile);
				}
			}
		}
		if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && editorHasFocus && !csvEditorHasFocus &&
			(::GetKeyState(VK_CONTROL) & 0x8000) == 0 &&
			(::GetKeyState(VK_MENU) & 0x8000) == 0 &&
			(::GetKeyState(VK_SHIFT) & 0x8000) == 0) {
			CEditView& view = activeView;
			CNativeW selected;
			if (view.GetSelectionInfo().IsTextSelected() &&
				!view.GetSelectionInfo().IsBoxSelecting() &&
				view.GetSelectedDataSimple(selected) && selected.GetStringLength() > 0) {
				view.m_strCurSearchKey.assign(selected.GetStringPtr(),
					static_cast<std::size_t>(selected.GetStringLength()));
				// Prevent ChangeCurRegexp from replacing this explicit selection with
				// a newer shared search key inherited from another view or process.
				view.m_nCurSearchKeySequence = GetDllShareData().m_Common.m_sSearch.m_nSearchKeySequence;
				// Selected text is a literal query, even when the previous Find used
				// regular-expression or whole-word options. Keep the case preference.
				view.m_sCurSearchOption.bRegularExp = false;
				view.m_sCurSearchOption.bWordOnly = false;
				view.m_bCurSearchUpdate = true;
				// This Enter shortcut searches the selected literal. Clear the selection
				// lock first so SEARCH_NEXT starts after the current selection instead
				// of extending its anchor through the next match.
				const CLayoutPoint searchFrom = view.GetSelectionInfo().m_sSelect.GetTo();
				view.GetCaret().SetCaretLayoutPos(searchFrom);
				view.GetSelectionInfo().DisableSelectArea(false, false);
				view.GetSelectionInfo().m_bSelectingLock = false;
				const BOOL previousSearchAll = GetDllShareData().m_Common.m_sSearch.m_bSearchAll;
				GetDllShareData().m_Common.m_sSearch.m_bSearchAll = TRUE;
				view.GetCommander().HandleCommand(F_SEARCH_NEXT, true, 0, 0, 0, 0);
				wchar_t tracePath[32768]{};
				const DWORD tracePathLength = ::GetEnvironmentVariableW(L"SAKURA_SEARCH_ENTER_TRACE", tracePath,
					static_cast<DWORD>(std::size(tracePath)));
				if (tracePathLength > 0 && tracePathLength < std::size(tracePath)) {
					CNativeW resultSelection;
					const bool hasResultSelection = view.GetSelectionInfo().IsTextSelected() &&
						!view.GetSelectionInfo().IsBoxSelecting() && view.GetSelectedDataSimple(resultSelection);
					const int resultLength = hasResultSelection ? resultSelection.GetStringLength() : 0;
					const int keyLength = static_cast<int>(std::min<std::size_t>(view.m_strCurSearchKey.size(), 80));
					HANDLE traceFile = ::CreateFileW(tracePath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
						nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
					if (traceFile != INVALID_HANDLE_VALUE) {
						wchar_t traceLine[512]{};
						const int traceLength = _snwprintf_s(traceLine, std::size(traceLine), _TRUNCATE,
							L"after selected=%d chars=%d result='%.*ls' key='%.*ls'\\r\\n",
							hasResultSelection ? 1 : 0, resultLength, resultLength,
							hasResultSelection ? resultSelection.GetStringPtr() : L"", keyLength,
							view.m_strCurSearchKey.c_str());
						if (traceLength > 0) {
							DWORD written = 0;
							::WriteFile(traceFile, traceLine, static_cast<DWORD>(traceLength * sizeof(wchar_t)), &written, nullptr);
						}
						::CloseHandle(traceFile);
					}
				}
				GetDllShareData().m_Common.m_sSearch.m_bSearchAll = previousSearchAll;
				continue;
			}
		}
		const bool realtimeFilterEditFocused = m_bRealtimeFilterMode &&
			(focusedWindow == m_hwndRealtimeFilterInclude || focusedWindow == m_hwndRealtimeFilterExclude);
		bool filterSaveHandled = false;
		if (realtimeFilterEditFocused && msg.message == WM_KEYDOWN && m_hAccel &&
			(::GetKeyState(VK_CONTROL) & 0x8000)) {
			const int acceleratorCount = ::CopyAcceleratorTable(m_hAccel, nullptr, 0);
			if (acceleratorCount > 0) {
				std::vector<ACCEL> accelerators(static_cast<size_t>(acceleratorCount));
				if (::CopyAcceleratorTable(m_hAccel, accelerators.data(), acceleratorCount) == acceleratorCount) {
					BYTE modifiers = 0;
					if (::GetKeyState(VK_SHIFT) & 0x8000) modifiers |= FSHIFT;
					if (::GetKeyState(VK_CONTROL) & 0x8000) modifiers |= FCONTROL;
					if (::GetKeyState(VK_MENU) & 0x8000) modifiers |= FALT;
					for (const ACCEL& accelerator : accelerators) {
						if (!(accelerator.fVirt & FVIRTKEY) || accelerator.key != msg.wParam ||
							(accelerator.fVirt & (FSHIFT | FCONTROL | FALT)) != modifiers) continue;
						const EFunctionCode function = CKeyBind::GetFuncCode(accelerator.cmd,
							m_pShareData->m_Common.m_sKeyBind.m_nKeyNameArrNum,
							(KEYDATA*)m_pShareData->m_Common.m_sKeyBind.m_pKeyNameArr);
						if (function == F_FILESAVE) {
							GetDocument()->HandleCommand(static_cast<EFunctionCode>(function | FA_FROMKEYBOARD));
							filterSaveHandled = true;
							break;
						}
					}
				}
			}
		}
		if (filterSaveHandled) continue;

		//ダイアログメッセージ
		     if( MyIsDialogMessage( CPrintPreview::GetPrintPreviewBarHANDLE_Safe(m_pPrintPreview.get()),	&msg ) ){}	//!< 印刷プレビュー 操作バー
		else if( MyIsDialogMessage( m_cDlgFind.GetHwnd(),								&msg ) ){}	//!<「検索」ダイアログ
		else if( MyIsDialogMessage( m_hwndRealtimeFilterBar,								&msg ) ){}	//!<「フィルター」ダイアログ
		else if( MyIsDialogMessage( m_cDlgFuncList.GetHwnd(),							&msg ) ){}	//!<「アウトライン」ダイアログ
		else if( MyIsDialogMessage( m_cDlgReplace.GetHwnd(),							&msg ) ){}	//!<「置換」ダイアログ
		else if( MyIsDialogMessage( m_cDlgGrep.GetHwnd(),								&msg ) ){}	//!<「Grep」ダイアログ
		else if( MyIsDialogMessage( m_cHokanMgr.GetHwnd(),								&msg ) ){}	//!<「入力補完」
		else if( MyIsDialogMessage( m_hwndCSVOperationsDialog, &msg ) ){}	//!< CSV 操作ウィンドウ
		else if( m_cToolbar.EatMessage(&msg ) ){ }													//!<ツールバー
		//アクセラレータ
		else{
			// 補完ウィンドウが表示されているときはキーボード入力を先に処理させる（カーソル移動／決定／キャンセルの処理）
			if (WM_KEYDOWN == msg.message &&
				GetActiveView().m_bHokan &&
				-1 == m_cHokanMgr.KeyProc(msg.wParam, msg.lParam)) {
						continue;	// 補完ウィンドウが処理を実行した
			}
			HWND acceleratorTarget = msg.hwnd;
			if (m_bRealtimeFilterMode &&
				(msg.hwnd == m_hwndRealtimeFilterInclude || msg.hwnd == m_hwndRealtimeFilterExclude ||
				::GetFocus() == m_hwndRealtimeFilterInclude || ::GetFocus() == m_hwndRealtimeFilterExclude)) {
				acceleratorTarget = GetHwnd();
			}
			if( m_hAccel && TranslateAccelerator( acceleratorTarget, m_hAccel, &msg ) ){}
			//通常メッセージ
			else{
				TranslateMessage( &msg );
				DispatchMessage( &msg );
			}
		}
	}
}

LRESULT CEditWnd::DispatchEvent(
	HWND	hwnd,	// handle of window
	UINT	uMsg,	// message identifier
	WPARAM	wParam,	// first message parameter
	LPARAM	lParam 	// second message parameter
)
{
	const auto hWnd = GetHwnd();

	int					nRet;
	LPNMHDR				pnmh;
	int					nPane;
	EditInfo*			pfi;

	UINT				idCtl;	/* コントロールのID */
	LPDRAWITEMSTRUCT	lpdis;	/* 項目描画情報 */
	UINT				uItem;
	LRESULT				lRes;
	CTypeConfig			cTypeNew;

	// Add Start 2026-12-11 Codex: Expose marker state only to explicitly enabled GUI diagnostics.
	static const UINT markerTestColorMessage = ::RegisterWindowMessageW(L"SakuraEditor.FixedWordMarker.TestColor.v1");
	if (uMsg == markerTestColorMessage) {
		wchar_t enabled[2]{};
		if (::GetEnvironmentVariableW(L"SAKURA_MARKER_TEST_INSPECT", enabled, 2) != 1 || enabled[0] != L'1') return 0;
		const auto& entries = CWordMarker::Instance().Entries();
		return entries.empty() ? 0 : static_cast<LRESULT>(entries[0].color);
	}
	// Add End 2026-12-11 Codex
	// Add Start 2026-12-11 Codex: Apply fixed-marker snapshots without touching automatic markers.
	if (uMsg == WordMarkerSyncRequest()) {
		if (wParam == 0) RequestFixedMarkers();
		else SendFixedMarkers(reinterpret_cast<HWND>(wParam));
		return 0;
	}
	if (uMsg == WM_COPYDATA && lParam) {
		const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
		if (data->dwData == WORD_MARKER_COPYDATA && data->lpData && data->cbData >= sizeof(std::uint32_t)) {
			if (!IsRegisteredMarkerEditor(reinterpret_cast<HWND>(wParam))) return FALSE;
			try {
				const auto* cursor = static_cast<const unsigned char*>(data->lpData);
				const auto* end = cursor + data->cbData;
				std::uint32_t count = 0;
				if (!ReadMarkerInteger(cursor, end, count) || count > 32) return FALSE;
				std::vector<CWordMarker::Entry> entries;
				for (std::uint32_t i = 0; i < count; ++i) {
					std::uint32_t color = 0, enabled = 0, length = 0;
					if (!ReadMarkerInteger(cursor, end, color) || !ReadMarkerInteger(cursor, end, enabled) ||
						!ReadMarkerInteger(cursor, end, length) || enabled > 1 ||
						length > static_cast<std::size_t>(end - cursor) / sizeof(wchar_t)) return FALSE;
					std::wstring word(length, L'\0');
					std::memcpy(word.data(), cursor, length * sizeof(wchar_t));
					cursor += length * sizeof(wchar_t);
					entries.push_back({ std::move(word), color, enabled != 0 });
				}
				if (cursor != end) return FALSE;
				CWordMarker::Instance().ReplaceFixed(entries);
				if (GetDocument()) GetDocument()->OnChangeSetting(true, false);
				m_cToolbar.UpdateToolbar();
				Views_RedrawAll();
				return TRUE;
			} catch (...) { return FALSE; }
		}
	}
	// Add End 2026-12-11 Codex

	switch( uMsg ){
	case WM_APP_CSV_BEGIN_CELL_EDIT:
		if (m_bCSVTableMode && m_hwndCSVTable && ::IsWindow(m_hwndCSVTable)) {
			BeginCSVCellEdit(static_cast<int>(wParam), static_cast<int>(lParam));
		}
		return 0L;
	case WM_APP_CSV_FINISH_CELL_EDIT:
		if (m_hwndCSVCellEdit && reinterpret_cast<HWND>(wParam) == m_hwndCSVCellEdit &&
			::GetFocus() != m_hwndCSVCellEdit) {
			FinishCSVCellEdit(true);
		}
		return 0L;
	case MYWM_CURL_SYNTAX_RESULT:
		AcceptCurlSyntaxResult();
		return 0L;
	case MYWM_CSV_TABLE_PARSE_RESULT:
		AcceptCSVTableParseResult();
		return 0L;
	case MYWM_CSV_TABLE_QUERY_RESULT:
		AcceptCSVTableQueryResult();
		return 0L;
	case MYWM_CSV_VALIDATION_RESULT:
		AcceptCSVValidationResult();
		return 0L;
	case MYWM_REALTIME_FILTER_RESULT:
		AcceptRealtimeFilterResult();
		return 0L;
	case WM_PAINTICON:
		return 0;
	case WM_ICONERASEBKGND:
		return 0;
	case WM_LBUTTONDOWN:
		return OnLButtonDown( wParam, lParam );
	case WM_MOUSEMOVE:
		return OnMouseMove( wParam, lParam );
	case WM_LBUTTONUP:
		return OnLButtonUp( wParam, lParam );
	case WM_MOUSEWHEEL:
		return OnMouseWheel( wParam, lParam );
	case WM_HSCROLL:
		return OnHScroll( wParam, lParam );
	case WM_VSCROLL:
		return OnVScroll( wParam, lParam );

	case WM_MENUCHAR:
		/* メニューアクセスキー押下時の処理(WM_MENUCHAR処理) */
		return m_cMenuDrawer.OnMenuChar( hwnd, uMsg, wParam, lParam );
	case WM_NCRBUTTONUP:
		if (wParam == HTCAPTION) {
			EnsureTitleBarCopyMenu(hwnd,
				GetDocument() && GetDocument()->m_cDocFile.GetFilePathClass().IsValidPath());
		}
		return ::DefWindowProc(hwnd, uMsg, wParam, lParam);

	// 2007.09.09 Moca 互換BMPによる画面バッファ
	case WM_SHOWWINDOW:
		if( !wParam ){
			Views_DeleteCompatibleBitmap();
		}
		return ::DefWindowProc( hwnd, uMsg, wParam, lParam );

	case WM_MENUSELECT:
		if( nullptr == m_cStatusBar.GetStatusHwnd() ){
			return 1;
		}
		uItem = (UINT) LOWORD(wParam);		// menu item or submenu index
		{
			/* メニュー機能のテキストをセット */
			CNativeW	cmemWork;

			/* 機能に対応するキー名の取得(複数) */
			CNativeW**	ppcAssignedKeyList;
			int			nAssignedKeyNum;
			int			j;
			nAssignedKeyNum = CKeyBind::GetKeyStrList(
				G_AppInstance(),
				m_pShareData->m_Common.m_sKeyBind.m_nKeyNameArrNum,
				(KEYDATA*)m_pShareData->m_Common.m_sKeyBind.m_pKeyNameArr,
				&ppcAssignedKeyList,
				uItem
			);
			if( 0 < nAssignedKeyNum ){
				for( j = 0; j < nAssignedKeyNum; ++j ){
					if( j > 0 ){
						cmemWork.AppendString(L" , ");
					}
					cmemWork.AppendNativeData( *ppcAssignedKeyList[j] );
					delete ppcAssignedKeyList[j];
				}
				delete [] ppcAssignedKeyList;
			}

			const WCHAR* pszItemStr = cmemWork.GetStringPtr();

			m_cStatusBar.SetStatusText(0, SBT_NOBORDERS, pszItemStr);
		}
		return 0;

	case WM_DRAWITEM:
		idCtl = (UINT) wParam;				/* コントロールのID */
		lpdis = (DRAWITEMSTRUCT*) lParam;	/* 項目描画情報 */
		if( IDW_STATUSBAR == idCtl ){
			if( 5 == lpdis->itemID ){ // 2003.08.26 Moca idがずれて作画されなかった
				int	nColor;
				if( m_pShareData->m_sFlags.m_bRecordingKeyMacro	/* キーボードマクロの記録中 */
				 && m_pShareData->m_sFlags.m_hwndRecordingKeyMacro == GetHwnd()	/* キーボードマクロを記録中のウィンドウ */
				){
					nColor = COLOR_BTNTEXT;
				}else{
					nColor = COLOR_3DSHADOW;
				}
				::SetTextColor( lpdis->hDC, ::GetSysColor( nColor ) );
				::SetBkMode( lpdis->hDC, TRANSPARENT );

				// 2003.08.26 Moca 上下中央位置に作画
				TEXTMETRIC tm;
				::GetTextMetrics( lpdis->hDC, &tm );
				int y = ( lpdis->rcItem.bottom - lpdis->rcItem.top - tm.tmHeight + 1 ) / 2 + lpdis->rcItem.top;
				::TextOutW(lpdis->hDC, lpdis->rcItem.left, y, PSZ_ARGS(L"REC"));
				if( COLOR_BTNTEXT == nColor ){
					::TextOutW(lpdis->hDC, lpdis->rcItem.left + 1, y, PSZ_ARGS(L"REC"));
				}
			}
			return 0;
		}
		return FALSE;
	case WM_PAINT:
		return OnPaint( hwnd, uMsg, wParam, lParam );

	case WM_PASTE:
		return GetActiveView().GetCommander().HandleCommand( F_PASTE, true, 0, 0, 0, 0 );

	case WM_COPY:
		return GetActiveView().GetCommander().HandleCommand( F_COPY, true, 0, 0, 0, 0 );

	case WM_HELP:
		if (const auto lphi = (LPHELPINFO) lParam; lphi && HELPINFO_MENUITEM == lphi->iContextType) {
			MyWinHelp( hwnd, HELP_CONTEXT, FuncID_To_HelpContextID( (EFunctionCode)lphi->iCtrlId ) );
		}
		return TRUE;

	case WM_ACTIVATEAPP:
		m_bIsActiveApp = (wParam != 0);	// 自アプリがアクティブかどうか

		// アクティブ化なら編集ウィンドウリストの先頭に移動する		// 2007.04.08 ryoji WM_SETFOCUS から移動
		if( m_bIsActiveApp ){
			CAppNodeGroupHandle(0).AddEditWndList( GetHwnd() );	// リスト移動処理

			// 2009.01.17 nasukoji	ホイールスクロール有無状態をクリア
			ClearMouseState();
		}

		// キャプション設定、タイマーON/OFF		// 2007.03.08 ryoji WM_ACTIVATEから移動
		UpdateCaption();
		m_cFuncKeyWnd.Timer_ONOFF( m_bIsActiveApp ); // 20060126 aroka
		this->Timer_ONOFF( m_bIsActiveApp ); // 20060128 aroka

		return 0L;

	case WM_ENABLE:
		// 右ドロップファイルの受け入れ設定／解除	// 2009.01.09 ryoji
		// Note: DragAcceptFilesを適用した左ドロップについては Enable/Disable で自動的に受け入れ設定／解除が切り替わる
		if( (BOOL)wParam ){
			m_pcDropTarget->Register_DropTarget( m_hWnd );
		}else{
			m_pcDropTarget->Revoke_DropTarget();
		}
		return 0L;

	case WM_WINDOWPOSCHANGED:
		// ポップアップウィンドウの表示切替指示をポストする	// 2007.10.22 ryoji
		// ・WM_SHOWWINDOWはすべての表示切替で呼ばれるわけではないのでWM_WINDOWPOSCHANGEDで処理
		//   （タブグループ解除などの設定変更時はWM_SHOWWINDOWは呼ばれない）
		// ・即時切替だとタブ切替に干渉して元のタブに戻ってしまうことがあるので後で切り替える
		if (const auto pwp = (WINDOWPOS*)lParam;
			pwp->flags & SWP_SHOWWINDOW)
			::PostMessage( hwnd, MYWM_SHOWOWNEDPOPUPS, TRUE, 0 );
		else if( pwp->flags & SWP_HIDEWINDOW )
			::PostMessage( hwnd, MYWM_SHOWOWNEDPOPUPS, FALSE, 0 );

		return ::DefWindowProc( hwnd, uMsg, wParam, lParam );

	case MYWM_SHOWOWNEDPOPUPS:
		::ShowOwnedPopups( m_hWnd, (BOOL)wParam );	// 2007.10.22 ryoji
		return 0L;

	case WM_SIZE:
//		MYTRACE( L"WM_SIZE\n" );
		/* WM_SIZE 処理 */
		if( SIZE_MINIMIZED == wParam ){
			this->UpdateCaption();
		}
		return OnSize( wParam, lParam );

	//From here 2003.05.31 MIK
	case WM_MOVE:
		// From Here 2004.05.13 Moca ウィンドウ位置継承
		//	最後の位置を復元するため，移動されるたびに共有メモリに位置を保存する．
		if (WINSIZEMODE_SAVE == m_pShareData->m_Common.m_sWindow.m_eSaveWindowPos &&
			!::IsZoomed(hWnd) &&
			!::IsIconic(hWnd)) {
				// 2005.11.23 Moca ワークエリア座標だとずれるのでスクリーン座標に変更
				// Aero Snapで縦方向最大化で終了して次回起動するときは元のサイズにする必要があるので、
				// GetWindowRect()ではなくGetWindowPlacement()で得たワークエリア座標をスクリーン座標に変換して記憶する	// 2009.09.02 ryoji
				RECT rcWin;
				WINDOWPLACEMENT wp;
				wp.length = sizeof(wp);
				::GetWindowPlacement( GetHwnd(), &wp );	// ワークエリア座標
				rcWin = wp.rcNormalPosition;
				RECT rcWork, rcMon;
				GetMonitorWorkRect( GetHwnd(), &rcWork, &rcMon );
				::OffsetRect(&rcWin, rcWork.left - rcMon.left, rcWork.top - rcMon.top);	// スクリーン座標に変換
				m_pShareData->m_Common.m_sWindow.m_nWinPosX = rcWin.left;
				m_pShareData->m_Common.m_sWindow.m_nWinPosY = rcWin.top;
		}
		// To Here 2004.05.13 Moca ウィンドウ位置継承
		return DefWindowProc( hwnd, uMsg, wParam, lParam );
	//To here 2003.05.31 MIK
	case WM_SYSCOMMAND:
		if ((wParam & 0xFFF0) == SC_COPY_DOCUMENT_FILENAME) {
			return GetActiveView().GetCommander().HandleCommand(F_COPYFNAME, true, 0, 0, 0, 0);
		}
		if ((wParam & 0xFFF0) == SC_COPY_DOCUMENT_FULL_PATH) {
			return GetActiveView().GetCommander().HandleCommand(F_COPYPATH, true, 0, 0, 0, 0);
		}
		// タブまとめ表示では閉じる動作はオプション指定に従う	// 2006.02.13 ryoji
		//	Feb. 11, 2007 genta 動作を選べるように(MDI風と従来動作)
		// 2007.02.22 ryoji Alt+F4 のデフォルト機能でモード毎の動作が得られるようになった
		if( wParam == SC_CLOSE ){
			// 印刷プレビューモードでウィンドウを閉じる操作のときはプレビューを閉じる	// 2007.03.04 ryoji
			if( m_pPrintPreview ){
				PrintPreviewModeONOFF();	// 印刷プレビューモードのオン/オフ
				return 0L;
			}
			OnCommand( 0, (WORD)CKeyBind::GetDefFuncCode( VK_F4, _ALT ), nullptr );
			return 0L;
		}
		return DefWindowProc( hwnd, uMsg, wParam, lParam );
#if 0
	case WM_IME_COMPOSITION:
		if ( lParam & GCS_RESULTSTR ) {
			/* メッセージの配送 */
			return Views_DispatchEvent( hwnd, uMsg, wParam, lParam );
		}else{
			return DefWindowProc( hwnd, uMsg, wParam, lParam );
		}
#endif
	//case WM_KILLFOCUS:
	case WM_CHAR:
	case WM_IME_CHAR:
	case WM_KEYUP:
	case WM_SYSKEYUP:	// 2004.04.28 Moca ALT+キーのキーリピート処理のため追加
	case WM_ENTERMENULOOP:
#if 0
	case MYWM_IME_REQUEST:   /*  再変換対応 by minfu 2002.03.27  */ // 20020331 aroka
#endif
		if( GetActiveView().m_nAutoScrollMode ){
			GetActiveView().AutoScrollExit();
		}
		/* メッセージの配送 */
		return Views_DispatchEvent( hwnd, uMsg, wParam, lParam );

	case WM_EXITMENULOOP:
//		MYTRACE( L"WM_EXITMENULOOP\n" );
		if( nullptr != m_cStatusBar.GetStatusHwnd() ){
			m_cStatusBar.SetStatusText(0, SBT_NOBORDERS, L"");
		}
		/* メッセージの配送 */
		return Views_DispatchEvent( hwnd, uMsg, wParam, lParam );

	case WM_SETFOCUS:
//		MYTRACE( L"WM_SETFOCUS\n" );

		// Aug. 29, 2003 wmlhq & ryojiファイルのタイムスタンプのチェック処理 OnTimer に移行
		m_nTimerCount = 9;

		// ビューにフォーカスを移動する	// 2007.10.16 ryoji
		if( !m_pPrintPreview ){
			const bool focusFilterResults = m_bRealtimeFilterMode && m_hwndRealtimeFilterList &&
				::IsWindowVisible(m_hwndRealtimeFilterList);
			const bool focusCSVTable = m_bCSVTableMode && m_hwndCSVTable && ::IsWindowVisible(m_hwndCSVTable);
			::SetFocus(focusFilterResults ? m_hwndRealtimeFilterList :
				focusCSVTable ? m_hwndCSVTable : GetActiveView().GetHwnd());
		}
		lRes = 0;

//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
		/* 印刷プレビューモードのときは、キー操作は全部PrintPreviewBarへ転送 */
		if( m_pPrintPreview ){
			m_pPrintPreview->SetFocusToPrintPreviewBar();
		}

		return lRes;

	case WM_NOTIFY:
		pnmh = (LPNMHDR) lParam;
		if (!pnmh) return 0L;
		{
			LRESULT toolbarNotifyResult = 0;
			if (m_cToolbar.HandleEnhancementToolbarNotify(pnmh, &toolbarNotifyResult))
				return toolbarNotifyResult;
		}
		if (m_bRealtimeFilterMode && m_hwndRealtimeFilterList &&
			pnmh->hwndFrom == m_hwndRealtimeFilterList && pnmh->code == LVN_GETDISPINFOW) {
			auto* display = reinterpret_cast<NMLVDISPINFOW*>(lParam);
			if ((display->item.mask & LVIF_TEXT) != 0 && display->item.iItem >= 0 &&
				GetDocument() && GetDocument()->m_uCurlSyntaxVersion == m_uRealtimeFilterDocumentVersion) {
				const auto sourceLine = textfilter::SourceLineForVisibleIndex(
					m_vRealtimeFilterVisibleRanges, static_cast<std::size_t>(display->item.iItem));
				if (sourceLine && *sourceLine < m_vRealtimeFilterLineIndex.size()) {
					const CDocLine* line = m_vRealtimeFilterLineIndex[*sourceLine];
					if (line) {
						try {
							const std::size_t lineLength = static_cast<std::size_t>(line->GetLengthWithoutEOL());
							m_strRealtimeFilterDisplayText = std::to_wstring(*sourceLine + 1) + L": ";
							m_strRealtimeFilterDisplayText.append(line->GetPtr(), lineLength);
							display->item.pszText = m_strRealtimeFilterDisplayText.data();
						} catch (...) {
							m_strRealtimeFilterDisplayText.clear();
							display->item.pszText = m_strRealtimeFilterDisplayText.data();
						}
					}
				}
			}
			return 0;
		}
		if (m_bRealtimeFilterMode && m_hwndRealtimeFilterList &&
			pnmh->hwndFrom == m_hwndRealtimeFilterList &&
			(pnmh->code == NM_DBLCLK || pnmh->code == LVN_KEYDOWN)) {
			if (pnmh->code == LVN_KEYDOWN &&
				reinterpret_cast<const NMLVKEYDOWN*>(lParam)->wVKey != VK_RETURN) return 0;
			const int selected = pnmh->code == NM_DBLCLK
				? reinterpret_cast<const NMITEMACTIVATE*>(lParam)->iItem
				: ListView_GetNextItem(m_hwndRealtimeFilterList, -1, LVNI_SELECTED | LVNI_FOCUSED);
			if (selected >= 0 && GetDocument() &&
				GetDocument()->m_uCurlSyntaxVersion == m_uRealtimeFilterDocumentVersion) {
				const auto sourceLine = textfilter::SourceLineForVisibleIndex(
					m_vRealtimeFilterVisibleRanges, static_cast<std::size_t>(selected));
				if (sourceLine && *sourceLine < m_vRealtimeFilterLineIndex.size()) {
					CloseRealtimeFilter();
					CLayoutPoint position;
					GetDocument()->m_cLayoutMgr.LogicToLayout(
						CLogicPoint(CLogicInt(0), CLogicInt(*sourceLine)), &position);
					CEditView& view = GetActiveView();
					view.GetCaret().MoveCursor(position, true);
					view.GetCaret().m_nCaretPosX_Prev = position.x;
					::SetFocus(view.GetHwnd());
					view.Redraw();
				}
			}
			return 0;
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == m_hwndCSVTable && pnmh->code == NM_RCLICK) {
			const auto* activate = reinterpret_cast<const NMITEMACTIVATE*>(lParam);
			const int previouslySelectedColumn = m_nCSVSelectedColumn;
			m_nCSVSelectedColumn = -1;
			InvalidateCSVTableColumn(previouslySelectedColumn);
			if (activate->iItem >= 0 &&
				(ListView_GetItemState(m_hwndCSVTable, activate->iItem, LVIS_SELECTED) & LVIS_SELECTED) == 0) {
				ListView_SetItemState(m_hwndCSVTable, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
				ListView_SetItemState(m_hwndCSVTable, activate->iItem, LVIS_SELECTED | LVIS_FOCUSED,
					LVIS_SELECTED | LVIS_FOCUSED);
			}
			if (activate->iSubItem > 0) m_nCSVCurrentColumn = activate->iSubItem;
			POINT screenPoint{};
			::GetCursorPos(&screenPoint);
			ShowCSVTableContextMenu(screenPoint, activate->iItem, activate->iSubItem);
			return 0;
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == m_hwndCSVTable && pnmh->code == LVN_GETDISPINFOW && m_csvTableModel) {
			auto* display = reinterpret_cast<NMLVDISPINFOW*>(lParam);
			if ((display->item.mask & LVIF_TEXT) != 0 && display->item.iItem >= 0) {
				try {
					if (display->item.iSubItem == 0) {
						m_csvTableDisplayText = std::to_wstring(static_cast<std::size_t>(display->item.iItem) + 1);
					} else {
						const std::size_t sourceRow = CSVSourceRow(static_cast<std::size_t>(display->item.iItem));
						if (sourceRow == static_cast<std::size_t>(m_nCSVOptimisticSourceRow) &&
							display->item.iSubItem == m_nCSVOptimisticSubItem) {
							m_csvTableDisplayText = m_strCSVOptimisticCellValue;
						} else {
							m_csvTableDisplayText = sourceRow < m_csvTableModel->RowCount()
								? m_csvTableModel->CellSourceText(sourceRow, static_cast<std::size_t>(display->item.iSubItem - 1))
								: std::wstring{};
						}
						std::replace(m_csvTableDisplayText.begin(), m_csvTableDisplayText.end(), L'\r', L' ');
						std::replace(m_csvTableDisplayText.begin(), m_csvTableDisplayText.end(), L'\n', L' ');
					}
				} catch (...) {
					m_csvTableDisplayText.clear();
				}
				if (m_bCSVCollectingPaintCellText && display->item.iSubItem > 0) {
					try {
						auto& cachedText = m_csvTablePaintCellText[
							{ display->item.iItem, display->item.iSubItem }];
						cachedText.assign(m_csvTableDisplayText);
						display->item.pszText = cachedText.data();
					} catch (...) {
						display->item.pszText = m_csvTableDisplayText.data();
					}
				} else {
					display->item.pszText = m_csvTableDisplayText.data();
				}
			}
			return 0;
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == m_hwndCSVTable && pnmh->code == NM_CLICK) {
			const auto* click = reinterpret_cast<const NMITEMACTIVATE*>(lParam);
			const int previouslySelectedColumn = m_nCSVSelectedColumn;
			m_nCSVSelectedColumn = -1;
			InvalidateCSVTableColumn(previouslySelectedColumn);
			if (click->iSubItem > 0) {
				m_nCSVCurrentColumn = click->iSubItem;
			}
			if (m_hwndCSVOperationsDialog && m_csvTableModel && click->iItem >= 0) {
				const std::size_t sourceRow = CSVSourceRow(static_cast<std::size_t>(click->iItem));
				if (sourceRow < m_csvTableModel->RowCount())
					::SetDlgItemInt(m_hwndCSVOperationsDialog, CSV_OP_EDIT_ROW,
						static_cast<UINT>(sourceRow + 1), FALSE);
				if (click->iSubItem > 0)
					::SetDlgItemInt(m_hwndCSVOperationsDialog, CSV_OP_EDIT_COLUMN,
						static_cast<UINT>(click->iSubItem), FALSE);
			}
			::SetTimer(GetHwnd(), IDT_CSV_SELECTION_STATS, 150, nullptr);
			return 0;
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == m_hwndCSVTable && pnmh->code == LVN_ITEMCHANGED) {
			const auto* change = reinterpret_cast<const NMLISTVIEW*>(lParam);
			if ((change->uChanged & LVIF_STATE) != 0 &&
				((change->uOldState ^ change->uNewState) & LVIS_SELECTED) != 0) {
				::SetTimer(GetHwnd(), IDT_CSV_SELECTION_STATS, 150, nullptr);
			}
			return 0;
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == m_hwndCSVTable && pnmh->code == NM_DBLCLK) {
			const auto* activate = reinterpret_cast<const NMITEMACTIVATE*>(lParam);
			m_bCSVCellRangeActive = false;
			m_bCSVCellRangeDragging = false;
			m_nCSVCellAnchorRow = m_nCSVCellAnchorColumn = -1;
			m_nCSVCellCurrentRow = m_nCSVCellCurrentColumn = -1;
			LVHITTESTINFO hit{};
			hit.pt = activate->ptAction;
			const int item = ListView_SubItemHitTest(m_hwndCSVTable, &hit);
			if (item >= 0 && hit.iSubItem > 0) {
				m_nCSVCurrentColumn = hit.iSubItem;
				// NM_DBLCLK arrives inside ListView mouse handling. Create and focus
				// the child EDIT after that focus transition has completed.
				::PostMessageW(GetHwnd(), WM_APP_CSV_BEGIN_CELL_EDIT,
					static_cast<WPARAM>(item), static_cast<LPARAM>(hit.iSubItem));
			}
			return 0;
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == m_hwndCSVTable && pnmh->code == LVN_KEYDOWN) {
			const auto* key = reinterpret_cast<const NMLVKEYDOWN*>(lParam);
			if (key->wVKey == VK_F2) {
				const int row = ListView_GetNextItem(m_hwndCSVTable, -1, LVNI_FOCUSED);
				if (row >= 0) BeginCSVCellEdit(row, m_nCSVCurrentColumn);
				return 0;
			}
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == ListView_GetHeader(m_hwndCSVTable) &&
			pnmh->code == NM_RCLICK) {
			POINT point{};
			::GetCursorPos(&point);
			HWND header = ListView_GetHeader(m_hwndCSVTable);
			POINT clientPoint = point;
			::ScreenToClient(header, &clientPoint);
			HDHITTESTINFO hit{};
			hit.pt = clientPoint;
			::SendMessageW(header, HDM_HITTEST, 0, reinterpret_cast<LPARAM>(&hit));
			if (hit.iItem > 0) {
				ShowCSVFilterMenu(static_cast<std::size_t>(hit.iItem - 1), point);
			}
			return 0;
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == ListView_GetHeader(m_hwndCSVTable) &&
			pnmh->code == HDN_ENDTRACKW) {
			const auto* headerResize = reinterpret_cast<const NMHEADERW*>(lParam);
			if (headerResize->iItem > 0 && headerResize->pitem) {
				auto& widths = csvtable::GetUserSettings().columnWidths;
				const std::size_t column = static_cast<std::size_t>(headerResize->iItem - 1);
				if (widths.size() <= column) widths.resize(column + 1, 0);
				widths[column] = static_cast<int>(std::clamp<LONG>(DpiUnscaleX(headerResize->pitem->cxy), 24L, 32767L));
			}
			return 0;
		}
		if (m_hwndCSVTable && pnmh->hwndFrom == ListView_GetHeader(m_hwndCSVTable) &&
			(pnmh->code == HDN_ITEMCLICKW || pnmh->code == HDN_ITEMCLICK)) {
			const auto* headerClick = reinterpret_cast<const NMHEADERW*>(lParam);
			if (headerClick->iItem > 0) {
				const int previouslySelectedColumn = m_nCSVSelectedColumn;
				m_bCSVCellRangeActive = false;
				m_bCSVCellRangeDragging = false;
				m_nCSVCellAnchorRow = m_nCSVCellAnchorColumn = -1;
				m_nCSVCellCurrentRow = m_nCSVCellCurrentColumn = -1;
				m_nCSVCurrentColumn = headerClick->iItem;
				m_nCSVSelectedColumn = headerClick->iItem;
				if (m_hwndCSVOperationsDialog)
					::SetDlgItemInt(m_hwndCSVOperationsDialog, CSV_OP_EDIT_COLUMN,
						static_cast<UINT>(headerClick->iItem), FALSE);
				ListView_SetItemState(m_hwndCSVTable, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
				InvalidateCSVTableColumn(previouslySelectedColumn);
				InvalidateCSVTableColumn(m_nCSVSelectedColumn);
				::SetTimer(GetHwnd(), IDT_CSV_SELECTION_STATS, 150, nullptr);
			}
			return 0;
		}
		if (m_hwndCurlSyntaxErrorList && pnmh->hwndFrom == m_hwndCurlSyntaxErrorList && pnmh->code == NM_DBLCLK) {
			const int selected = ListView_GetNextItem(m_hwndCurlSyntaxErrorList, -1, LVNI_SELECTED);
			if (selected >= 0) {
				LVITEMW item{};
				item.mask = LVIF_PARAM;
				item.iItem = selected;
				if (ListView_GetItem(m_hwndCurlSyntaxErrorList, &item)) {
					if (m_bCSVValidationListActive) GoToCSVValidationDiagnostic(static_cast<std::size_t>(item.lParam));
					else GoToCurlSyntaxDiagnostic(static_cast<size_t>(item.lParam));
				}
			}
			return 0;
		}
		//	From Here Feb. 15, 2004 genta
		//	ステータスバーのダブルクリックでモード切替ができるようにする
		if( m_cStatusBar.GetStatusHwnd() && pnmh->hwndFrom == m_cStatusBar.GetStatusHwnd() ){
			if( pnmh->code == NM_DBLCLK ){
				LPNMMOUSE mp = (LPNMMOUSE) lParam;
				if( mp->dwItemSpec == 6 ){	//	上書き/挿入
					GetDocument()->HandleCommand( F_CHGMOD_INS );
				}
				else if( mp->dwItemSpec == 5 ){	//	マクロの記録開始・終了
					GetDocument()->HandleCommand( F_RECKEYMACRO );
				}
				else if( mp->dwItemSpec == 1 ){	//	桁位置→行番号ジャンプ
					GetDocument()->HandleCommand( F_JUMP_DIALOG );
				}
				else if( mp->dwItemSpec == 3 ){	//	文字コード→各種コード
					ShowCodeBox( GetHwnd(), GetDocument() );
				}
				else if( mp->dwItemSpec == 4 ){	//	文字コードセット→文字コードセット指定
					GetDocument()->HandleCommand( F_CHG_CHARSET );
				}
			}
			else if( pnmh->code == NM_RCLICK ){
				LPNMMOUSE mp = (LPNMMOUSE) lParam;
				if( mp->dwItemSpec == 2 ){	//	入力改行モード
					m_cMenuDrawer.ResetContents();
					HMENU hMenuPopUp = ::CreatePopupMenu();
					m_cMenuDrawer.MyAppendMenu( hMenuPopUp, MF_BYPOSITION | MF_STRING, F_CHGMOD_EOL_CRLF,
						LS( F_CHGMOD_EOL_CRLF ), L"C" ); // 入力改行コード指定(CRLF)
					m_cMenuDrawer.MyAppendMenu( hMenuPopUp, MF_BYPOSITION | MF_STRING, F_CHGMOD_EOL_LF,
						LS( F_CHGMOD_EOL_LF ), L"L" ); // 入力改行コード指定(LF)
					m_cMenuDrawer.MyAppendMenu( hMenuPopUp, MF_BYPOSITION | MF_STRING, F_CHGMOD_EOL_CR,
						LS( F_CHGMOD_EOL_CR ), L"R" ); // 入力改行コード指定(CR)
					// 拡張EOLが有効の時だけ表示
					if( GetDllShareData().m_Common.m_sEdit.m_bEnableExtEol ){
						m_cMenuDrawer.MyAppendMenu( hMenuPopUp, MF_BYPOSITION | MF_STRING, F_CHGMOD_EOL_NEL,
							LS(STR_EDITWND_MENU_NEL), L"", TRUE, -2 ); // 入力改行コード指定(NEL)
						m_cMenuDrawer.MyAppendMenu( hMenuPopUp, MF_BYPOSITION | MF_STRING, F_CHGMOD_EOL_LS,
							LS(STR_EDITWND_MENU_LS), L"", TRUE, -2 ); // 入力改行コード指定(LS)
						m_cMenuDrawer.MyAppendMenu( hMenuPopUp, MF_BYPOSITION | MF_STRING, F_CHGMOD_EOL_PS,
							LS(STR_EDITWND_MENU_PS), L"", TRUE, -2 ); // 入力改行コード指定(PS)
					}

					//	mp->ptはステータスバー内部の座標なので，スクリーン座標への変換が必要
					POINT	po = mp->pt;
					::ClientToScreen( m_cStatusBar.GetStatusHwnd(), &po );
					EFunctionCode nId = (EFunctionCode)::TrackPopupMenu(
						hMenuPopUp,
						TPM_CENTERALIGN
						| TPM_BOTTOMALIGN
						| TPM_RETURNCMD
						| TPM_LEFTBUTTON
						,
						po.x,
						po.y,
						0,
						GetHwnd(),
						nullptr
					);
					::DestroyMenu( hMenuPopUp );
					EEolType nEOLCode;
					switch(nId){
					case F_CHGMOD_EOL_CRLF:	nEOLCode = EEolType::cr_and_lf; break;
					case F_CHGMOD_EOL_CR:	nEOLCode = EEolType::carriage_return; break;
					case F_CHGMOD_EOL_LF:	nEOLCode = EEolType::line_feed; break;
					case F_CHGMOD_EOL_NEL:	nEOLCode = EEolType::next_line; break;
					case F_CHGMOD_EOL_PS:	nEOLCode = EEolType::paragraph_separator; break;
					case F_CHGMOD_EOL_LS:	nEOLCode = EEolType::line_separator; break;
					default:
						nEOLCode = EEolType::none;
					}
					if( !CEol::IsNone( nEOLCode ) ){
						GetActiveView().GetCommander().HandleCommand( F_CHGMOD_EOL, true, static_cast<LPARAM>(nEOLCode), 0, 0, 0 );
					}
				}
			}
			return 0L;
		}
		//	To Here Feb. 15, 2004 genta

		switch( pnmh->code ){
		// 2007.09.08 kobake TTN_NEEDTEXTの処理をA版とW版に分けて明示的に処理するようにしました。
		//                   ※テキストが80文字を超えそうならTOOLTIPTEXT::lpszTextを利用してください。
		// 2008.11.03 syat   矩形範囲選択開始のツールチップで80文字超えていたのでlpszTextに変更。
		case TTN_NEEDTEXT:
			{
				static WCHAR szText[256];
				memset(szText, 0, sizeof(szText));

				//ツールチップテキスト取得、設定
				LPTOOLTIPTEXT lptip = (LPTOOLTIPTEXT)pnmh;
				if (!m_cToolbar.GetEnhancementTooltipText(lptip->hdr.hwndFrom, lptip->hdr.idFrom,
					szText, std::size(szText))) {
					GetTooltipText(szText, int(std::size(szText)), lptip->hdr.idFrom);
				}
				lptip->lpszText = szText;
			}
			break;

		case TBN_DROPDOWN:
			{
				int	nId;
				nId = CreateFileDropDownMenu( pnmh->hwndFrom );
				if( nId != 0 ) OnCommand( (WORD)0 /*メニュー*/, (WORD)nId, nullptr );
			}
			return FALSE;
		default:
			break;
		}
		return 0L;
	case WM_COMMAND:
		// Toolbar visibility menu commands are consumed by CMainToolBar. Keep
		// them out of the editor command dispatcher even if common-controls
		// forwards a selection despite TPM_RETURNCMD | TPM_NONOTIFY.
		if (HIWORD(wParam) == 0 && lParam == 0 &&
			LOWORD(wParam) >= 0xE601 && LOWORD(wParam) <= 0xE607) return 0L;
		OnCommand( HIWORD(wParam), LOWORD(wParam), (HWND) lParam );
		return 0L;
	case WM_INITMENU:
		if ((HMENU)wParam == ::GetSystemMenu(hwnd, FALSE)) {
			EnsureTitleBarCopyMenu(hwnd,
				GetDocument() && GetDocument()->m_cDocFile.GetFilePathClass().IsValidPath());
		}
		return ::DefWindowProc(hwnd, uMsg, wParam, lParam);
	case WM_INITMENUPOPUP:
		if ((HMENU)wParam == ::GetSystemMenu(hwnd, FALSE)) {
			EnsureTitleBarCopyMenu(hwnd,
				GetDocument() && GetDocument()->m_cDocFile.GetFilePathClass().IsValidPath());
		}
		InitMenu( (HMENU)wParam, (UINT)LOWORD( lParam ), (BOOL)HIWORD( lParam ) );
		return 0L;
	case WM_DROPFILES:
		/* ファイルがドロップされた */
		OnDropFiles( (HDROP) wParam );
		return 0L;
	case WM_QUERYENDSESSION:	//OSの終了
		if( OnClose( nullptr, false ) ){
			::DestroyWindow( hwnd );
			return TRUE;
		}
		else{
			return FALSE;
		}
	case WM_CLOSE:
		if( OnClose( nullptr, false ) ){
			::DestroyWindow( hwnd );
		}
		return 0L;
	case WM_DESTROY:
		::KillTimer(GetHwnd(), IDT_CURL_SYNTAX);
			::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
		if (m_pRealtimeFilterService) m_pRealtimeFilterService->Cancel();
		if (m_pCurlSyntaxCheckService) m_pCurlSyntaxCheckService->Cancel();
		if (m_pCSVTableParseService) m_pCSVTableParseService->Cancel();
		if (m_pCSVTableQueryService) m_pCSVTableQueryService->Cancel();
		if (m_pCSVValidationService) m_pCSVValidationService->Cancel();
		if( m_pShareData->m_sFlags.m_bRecordingKeyMacro ){					/* キーボードマクロの記録中 */
			if( m_pShareData->m_sFlags.m_hwndRecordingKeyMacro == GetHwnd() ){	/* キーボードマクロを記録中のウィンドウ */
				m_pShareData->m_sFlags.m_bRecordingKeyMacro = FALSE;			/* キーボードマクロの記録中 */
				m_pShareData->m_sFlags.m_hwndRecordingKeyMacro = nullptr;		/* キーボードマクロを記録中のウィンドウ */
			}
		}

		/* タイマーを削除 */
		::KillTimer( GetHwnd(), IDT_TOOLBAR );

		/* ドロップされたファイルを受け入れるのを解除 */
		::DragAcceptFiles( hwnd, FALSE );
		m_pcDropTarget->Revoke_DropTarget();	// 右ボタンドロップ用	// 2008.06.20 ryoji

		/* 編集ウィンドウリストからの削除 */
		CAppNodeGroupHandle(GetHwnd()).DeleteEditWndList( GetHwnd() );

		if( m_pShareData->m_sHandles.m_hwndDebug == GetHwnd() ){
			m_pShareData->m_sHandles.m_hwndDebug = nullptr;
		}
		m_hWnd = nullptr;

		/* 編集ウィンドウオブジェクトからのオブジェクト削除要求 */
		::PostMessageAny( m_pShareData->m_sHandles.m_hwndTray, MYWM_DELETE_ME, 0, 0 );

		/* Windows にスレッドの終了を要求します */
		::PostQuitMessage( 0 );

		return 0L;

	case WM_THEMECHANGED:
		// 2006.06.17 ryoji
		// ビジュアルスタイル／クラシックスタイルが切り替わったらツールバーを再作成する
		// （ビジュアルスタイル: Rebar 有り、クラシックスタイル: Rebar 無し）
		if( m_cToolbar.GetToolbarHwnd() ){
			if( IsVisualStyle() == (nullptr == m_cToolbar.GetRebarHwnd()) ){
				m_cToolbar.DestroyToolBar();
				LayoutToolBar();
				EndLayoutBars();
			}
		}
		return 0L;

	case MYWM_UIPI_CHECK:
		/* エディタ－トレイ間でのUI特権分離の確認メッセージ */	// 2007.06.07 ryoji
		return LRESULT(lParam);

	case MYWM_CLOSE:
		/* エディタへの終了要求 */
		if( FALSE != ( nRet = OnClose( (HWND)lParam,
				PM_CLOSE_GREPNOCONFIRM == (PM_CLOSE_GREPNOCONFIRM & wParam) )) ){	// Jan. 23, 2002 genta 警告抑制
			//プラグイン：DocumentCloseイベント実行
			CJackManager::getInstance()->InvokePlugins( PP_DOCUMENT_CLOSE, &GetActiveView() );

			//プラグイン：EditorEndイベント実行
			CJackManager::getInstance()->InvokePlugins( PP_EDITOR_END, &GetActiveView() );

			// タブまとめ表示では閉じる動作はオプション指定に従う	// 2006.02.13 ryoji
			if (PM_CLOSE_EXIT != (PM_CLOSE_EXIT & wParam) &&	// 全終了要求でない場合
				// タブまとめ表示で(無題)を残す指定の場合、残ウィンドウが１個なら新規エディタを起動して終了する
				m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd &&
				!m_pShareData->m_Common.m_sTabBar.m_bDispTabWndMultiWin &&
				m_pShareData->m_Common.m_sTabBar.m_bTab_RetainEmptyWin
					){
					// 自グループ内の残ウィンドウ数を調べる	// 2007.06.20 ryoji
					int nGroup = CAppNodeManager::getInstance()->GetEditNode( GetHwnd() )->GetGroup();
					if( 1 == CAppNodeGroupHandle(nGroup).GetEditorWindowsNum() ){
						EditNode* pEditNode = CAppNodeManager::getInstance()->GetEditNode( GetHwnd() );
						if( pEditNode )
							pEditNode->m_bClosing = TRUE;	// 自分はタブ表示してもらわなくていい
						SLoadInfo sLoadInfo;
						sLoadInfo.cFilePath = L"";
						sLoadInfo.eCharCode = CODE_NONE;
						sLoadInfo.bViewMode = false;
						CControlTray::OpenNewEditor(
							G_AppInstance(),
							GetHwnd(),
							sLoadInfo,
							nullptr,
							true
						);
					}
			}
			::DestroyWindow( hwnd );
		}
		return nRet;
	case MYWM_ALLOWACTIVATE:
		::AllowSetForegroundWindow((DWORD)wParam);
		return 0L;

	case MYWM_GETFILEINFO:
		/* トレイからエディタへの編集ファイル名要求通知 */
		pfi = (EditInfo*)&m_pShareData->m_sWorkBuffer.m_EditInfo_MYWM_GETFILEINFO;

		/* 編集ファイル情報を格納 */
		GetDocument()->GetEditInfo( pfi );
		return 0L;
	case MYWM_CHANGESETTING:
		/* 設定変更の通知 */
		switch( (e_PM_CHANGESETTING_SELECT)lParam ){
		case PM_CHANGESETTING_ALL: {
			/* ダークモード設定を反映する */
			{
				if( (m_pShareData->m_Common.m_sWindow.m_bDarkMode != FALSE) != IsDarkModeActive() ){
					ApplyDarkModeSetting(m_pShareData->m_Common.m_sWindow.m_bDarkMode);
					// タイトルバーとメニューバーを更新する
					DarkMode::setDarkTitleBarEx(GetHwnd(), true);
					DarkMode::setWindowMenuBarSubclass(GetHwnd());

					// 子コントロールのテーマを更新する
					DarkMode::setChildCtrlsTheme(GetHwnd());

					// タブバーのテーマを更新する（ツールチップ等）
					if( m_cTabWnd.GetHwnd() ){
						m_cTabWnd.UpdateTheme();
					}

					// エディットビューのWS_EX_STATICEDGEを切り替える
					for( int v = 0; v < GetAllViewCount(); v++ ){
						HWND hwndView = GetView(v).GetHwnd();
						DarkMode::setWindowExStyle(hwndView, !IsDarkModeActive(), WS_EX_STATICEDGE);
						::SetWindowPos(hwndView, nullptr, 0, 0, 0, 0,
							SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
					}

					// ステータスバーを再作成する（サブクラスを更新するため）
					m_cStatusBar.DestroyStatusBar();
				}
			}

			/* 言語を選択する */
			CSelectLang::ChangeLang( GetDllShareData().m_Common.m_sWindow.m_szLanguageDll );
			CShareData::getInstance()->RefreshString();

			// 2015.08.20 プリントプレビューのとき設定を延期する(戻るとき適用)
			if (!m_pPrintPreview) {
				// メインメニュー	2010/5/16 Uchi
				LayoutMainMenu();
			}

			// Oct 10, 2000 ao
			/* 設定変更時、ツールバーを再作成するようにする（バーの内容変更も反映） */
			m_cToolbar.DestroyToolBar();
			LayoutToolBar();
			// Oct 10, 2000 ao ここまで

			// 2008.10.05 nasukoji	非アクティブなウィンドウのツールバーを更新する
			// アクティブなウィンドウはタイマにより更新されるが、それ以外のウィンドウは
			// タイマを停止させており設定変更すると全部有効となってしまうため、ここで
			// ツールバーを更新する
			if( !m_bIsActiveApp )
				m_cToolbar.UpdateToolbar();

			// ファンクションキーを再作成する（バーの内容、位置、グループボタン数の変更も反映）	// 2006.12.19 ryoji
			m_cFuncKeyWnd.Close();
			LayoutFuncKey();

			// タブバーの表示／非表示切り替え	// 2006.12.19 ryoji
			LayoutTabBar();

			// ステータスバーの表示／非表示切り替え	// 2006.12.19 ryoji
			LayoutStatusBar();

			// 水平スクロールバーの表示／非表示切り替え	// 2006.12.19 ryoji
			{
				int i;
				bool b1;
				bool b2;
				b1 = (m_pShareData->m_Common.m_sWindow.m_bScrollBarHorz == FALSE);
				for( i = 0; i < GetAllViewCount(); i++ )
				{
					b2 = (GetView(i).m_hwndHScrollBar == nullptr);
					if( b1 != b2 )		/* 水平スクロールバーを使う */
					{
						GetView(i).DestroyScrollBar();
						GetView(i).CreateScrollBar();
					}
				}
			}

			LayoutMiniMap();

			// バー変更で画面が乱れないように	// 2006.12.19 ryoji
			EndLayoutBars();

			// アクセラレータテーブルを再作成する
			// ウィンドウ毎に作成したアクセラレータテーブルを破棄する
			DeleteAccelTbl();
			// ウィンドウ毎にアクセラレータテーブルを作成する
			CreateAccelTbl();

			if( m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd )
			{
				// タブ表示のままグループ化する／しないが変更されていたらタブを更新する必要がある
				m_cTabWnd.Refresh( FALSE );
			}
			if( m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd && !m_pShareData->m_Common.m_sTabBar.m_bDispTabWndMultiWin )
			{
				if( CAppNodeManager::getInstance()->GetEditNode( GetHwnd() )->IsTopInGroup() )
				{
					if( !::IsWindowVisible( GetHwnd() ) )
					{
						// ::ShowWindow( GetHwnd(), SW_SHOWNA ) だと非表示から表示に切り替わるときに Z-order がおかしくなることがあるので ::SetWindowPos を使う
						::SetWindowPos( GetHwnd(), nullptr,0,0,0,0,
										SWP_SHOWWINDOW | SWP_NOACTIVATE
										| SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER );

						// このウィンドウの WS_EX_TOPMOST 状態を全ウィンドウに反映する	// 2007.05.18 ryoji
						WindowTopMost( ((DWORD)::GetWindowLongPtr( GetHwnd(), GWL_EXSTYLE ) & WS_EX_TOPMOST)? 1: 2 );
					}
				}
				else
				{
					if( ::IsWindowVisible( GetHwnd() ) )
					{
						::ShowWindow( GetHwnd(), SW_HIDE );
					}
				}
			}
			else
			{
				if( !::IsWindowVisible( GetHwnd() ) )
				{
					// ::ShowWindow( GetHwnd(), SW_SHOWNA ) だと非表示から表示に切り替わるときに Z-order がおかしくなることがあるので ::SetWindowPos を使う
					::SetWindowPos( GetHwnd(), nullptr,0,0,0,0,
									SWP_SHOWWINDOW | SWP_NOACTIVATE
									| SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER );
				}
			}

			//	Aug, 21, 2000 genta
			GetDocument()->m_cAutoSaveAgent.ReloadAutoSaveParam();
			if (!enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::RealtimeFilter) && m_bRealtimeFilterMode)
				ToggleRealtimeFilter();
			if (!enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CSVTable) && m_bCSVTableMode)
				ToggleCSVTableMode();
			// Disabling the folding feature hides fold markers and folded lines,
			// but must not discard the document's collapsed regions. Re-enabling
			// the toolbar feature should restore the same fold state.
			const bool curlSyntaxRuntimeEnabled = curlsyntax::IsRealtimeEnabled();
			if (curlSyntaxRuntimeEnabled != m_bCurlSyntaxRuntimeEnabled) {
				m_bCurlSyntaxRuntimeEnabled = curlSyntaxRuntimeEnabled;
				RefreshCurlSyntaxRealtime();
			}
			for (int viewIndex = 0; viewIndex < GetAllViewCount(); ++viewIndex) {
				auto& view = GetView(viewIndex);
				view.RefreshScrollBarMarkerFeature();
				if (!enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::MultiCursor))
					view.ClearExtraCursors();
			}
			m_cToolbar.UpdateToolbar();

			GetDocument()->OnChangeSetting();	// ビューに設定変更を反映させる
			GetDocument()->m_cDocType.SetDocumentIcon();	// Sep. 10, 2002 genta 文書アイコンの再設定

			break;
		}
		case PM_CHANGESETTING_FONT:
			GetDocument()->OnChangeSetting( true );	// フォントで文字幅が変わるので、レイアウト再構築
			delete [] m_posSaveAry;
			m_posSaveAry = nullptr;
			break;
		case PM_CHANGESETTING_FONTSIZE:
			if( (-1 == wParam && CWM_CACHE_SHARE == GetLogfontCacheMode())
					|| GetDocument()->m_cDocType.GetDocumentType().GetIndex() == wParam ){
				// 文字幅で幅も変わるので再構築する
				// 変更中にさらに変更されると困るのでBlockingHookは無効
				GetDocument()->OnChangeSetting( true, false );
			}
			delete [] m_posSaveAry;
			m_posSaveAry = nullptr;
			break;
		case PM_CHANGESETTING_TYPE:
			cTypeNew = CDocTypeManager().GetDocumentTypeOfPath(GetDocument()->m_cDocFile.GetFilePath());
			if (GetDocument()->m_cDocType.GetDocumentType().GetIndex() == wParam
				|| cTypeNew.GetIndex() == wParam){
				GetDocument()->OnChangeSetting();

				// アウトライン解析画面処理
				bool bAnalyzed = FALSE;
#if 0
				if( /* 必要なら変更条件をここに記述する（将来用） */ )
				{
					// アウトライン解析画面の位置を現在の設定に合わせる
					bAnalyzed = m_cDlgFuncList.ChangeLayout( OUTLINE_LAYOUT_BACKGROUND );	// 外部からの変更通知と同等の扱い
				}
#endif
				if( m_cDlgFuncList.GetHwnd() && !bAnalyzed ){	// アウトラインを開いていれば再解析
					// SHOW_NORMAL: 解析方法が変化していれば再解析される。そうでなければ描画更新（変更されたカラーの適用）のみ。
					EFunctionCode nFuncCode = m_cDlgFuncList.GetFuncCodeRedraw(m_cDlgFuncList.m_nOutlineType);
					GetActiveView().GetCommander().HandleCommand( nFuncCode, true, SHOW_NORMAL, 0, 0, 0 );
				}
				if( MyGetAncestor( ::GetForegroundWindow(), GA_ROOTOWNER2 ) == GetHwnd() )
					::SetFocus( GetActiveView().GetHwnd() );	// フォーカスを戻す
			}
			break;
		case PM_CHANGESETTING_TYPE2:
			cTypeNew = CDocTypeManager().GetDocumentTypeOfPath(GetDocument()->m_cDocFile.GetFilePath());
			if (GetDocument()->m_cDocType.GetDocumentType().GetIndex() == wParam
				|| cTypeNew.GetIndex() == wParam){
				// indexのみ更新
				GetDocument()->m_cDocType.SetDocumentTypeIdx();
				// タイプが変更になった場合は適用する
				if (GetDocument()->m_cDocType.GetDocumentType().GetIndex() != wParam) {
					::SendMessage(m_hWnd, MYWM_CHANGESETTING, wParam, PM_CHANGESETTING_TYPE);
				}
			}
			break;
		case PM_PRINTSETTING:
			{
				if( m_pPrintPreview ){
					m_pPrintPreview->OnChangeSetting();
				}
			}
			break;
		default:
			break;
		}
		return 0L;
	case MYWM_SAVEEDITSTATE:
		{
			if( m_pPrintPreview ){
				// 一時的に設定を戻す
				SelectCharWidthCache( CWM_FONT_EDIT, CWM_CACHE_NEUTRAL );
			}
			// フォント変更前の座標の保存
			m_posSaveAry = SavePhysPosOfAllView();
			if( m_pPrintPreview ){
				// 設定を戻す
				SelectCharWidthCache( CWM_FONT_PRINT, CWM_CACHE_LOCAL );
			}
		}
		return 0L;
	case MYWM_SETACTIVEPANE:
		if( -1 == (int)wParam ){
			if( 0 == lParam ){
				nPane = m_cSplitterWnd.GetFirstPane();
			}else{
				nPane = m_cSplitterWnd.GetLastPane();
			}
			this->SetActivePane( nPane );
		}
		return 0L;

	case MYWM_SETCARETPOS:	/* カーソル位置変更通知 */
		{
			//	2006.07.09 genta LPARAMに新たな意味を追加
			//	bit 0 (MASK 1): (bit 1==0のとき) 0/選択クリア, 1/選択開始・変更
			//	bit 1 (MASK 2): 0: bit 0の設定に従う．1:現在の選択ロックs状態を継続
			//	既存の実装では どちらも0なので強制解除と解釈される．
			//	呼び出し時はe_PM_SETCARETPOS_SELECTSTATEの値を使うこと．
			bool bSelect = (0!= (lParam & 1));
			if( lParam & 2 ){
				// 現在の状態をKEEP
				bSelect = GetActiveView().GetSelectionInfo().m_bSelectingLock;
			}

			//	2006.07.09 genta 強制解除しない
			/*
			カーソル位置変換
			 物理位置(行頭からのバイト数、折り返し無し行位置)
			→
			 レイアウト位置(行頭からの表示桁位置、折り返しあり行位置)
			*/
			CLogicPoint* ppoCaret = &(m_pShareData->m_sWorkBuffer.m_LogicPoint);
			CLayoutPoint ptCaretPos;
			GetDocument()->m_cLayoutMgr.LogicToLayout(
				*ppoCaret,
				&ptCaretPos
			);
			// 改行の真ん中にカーソルが来ないように	// 2007.08.22 ryoji
			// Note. もとが改行単位の桁位置なのでレイアウト折り返しの桁位置を超えることはない。
			//       選択指定(bSelect==TRUE)の場合にはどうするのが妥当かよくわからないが、
			//       2007.08.22現在ではアウトライン解析ダイアログから桁位置0で呼び出される
			//       パターンしかないので実用上特に問題は無い。
			if( !bSelect ){
				const CDocLine *pTmpDocLine = GetDocument()->m_cDocLineMgr.GetLine( ppoCaret->GetY2() );
				if( pTmpDocLine ){
					if( pTmpDocLine->GetLengthWithoutEOL() < ppoCaret->x ) ptCaretPos.x--;
				}
			}
			//	2006.07.09 genta 選択範囲を考慮して移動
			//	MoveCursorの位置調整機能があるので，最終行以降への
			//	移動指示の調整もMoveCursorにまかせる
			GetActiveView().MoveCursorSelecting( ptCaretPos, bSelect, _CARETMARGINRATE / 3 );
		}
		return 0L;

	case MYWM_GETCARETPOS:	/* カーソル位置取得要求 */
		/*
		カーソル位置変換
		 レイアウト位置(行頭からの表示桁位置、折り返しあり行位置)
		→
		物理位置(行頭からのバイト数、折り返し無し行位置)
		*/
		{
			CLogicPoint* ppoCaret = &(m_pShareData->m_sWorkBuffer.m_LogicPoint);
			GetDocument()->m_cLayoutMgr.LayoutToLogic(
				GetActiveView().GetCaret().GetCaretLayoutPos(),
				ppoCaret
			);
		}
		return 0L;

	case MYWM_GETLINEDATA:	/* 行(改行単位)データの要求 */
	{
		// 共有データ：自分Write→相手Read
		// return 0以上：行データあり。wParamオフセットを除いた行データ長。0はEOFかOffsetがちょうどバッファ長だった
		//       -1以下：エラー
		CLogicInt	nLineNum = CLogicInt(wParam);
		CLogicInt	nLineOffset = CLogicInt(lParam);
		if( nLineNum < 0 || GetDocument()->m_cDocLineMgr.GetLineCount() < nLineNum ){
			return -2; // 行番号不正。LineCount == nLineNum はEOF行として下で処理
		}
		CLogicInt	nLineLen = CLogicInt(0);
		const wchar_t*	pLine = GetDocument()->m_cDocLineMgr.GetLine(nLineNum)->GetDocLineStrWithEOL( &nLineLen );
		if( nLineOffset < 0 || nLineLen < nLineOffset ){
			return -3; // オフセット位置不正
		}
		if( nLineNum == GetDocument()->m_cDocLineMgr.GetLineCount() ){
			return 0; // EOF正常終了
		}
 		if( nullptr == pLine ){
			return -4; // 不明なエラー
		}
		if( nLineLen == nLineOffset ){
 			return 0;
 		}
		pLine = GetDocument()->m_cDocLineMgr.GetLine(CLogicInt(wParam))->GetDocLineStrWithEOL( &nLineLen );
		pLine += nLineOffset;
		nLineLen -= nLineOffset;
		size_t nEnd = t_min<size_t>(nLineLen, m_pShareData->m_sWorkBuffer.GetWorkBufferCount<EDIT_CHAR>());
		wmemcpy( m_pShareData->m_sWorkBuffer.GetWorkBuffer<EDIT_CHAR>(), pLine, nEnd );
		return nLineLen;
	}
	case MYWM_GETLINECOUNT:
	{
		return GetDocument()->m_cDocLineMgr.GetLineCount();
	}

	// 2010.05.11 Moca MYWM_ADDSTRINGLEN_Wを追加 NULセーフ
	case MYWM_ADDSTRINGLEN_W:
		{
			EDIT_CHAR* pWork = m_pShareData->m_sWorkBuffer.GetWorkBuffer<EDIT_CHAR>();
			size_t addSize = t_min((size_t)wParam, m_pShareData->m_sWorkBuffer.GetWorkBufferCount<EDIT_CHAR>() );
			GetActiveView().GetCommander().HandleCommand( F_ADDTAIL_W, true, (LPARAM)pWork, (LPARAM)addSize, 0, 0 );
			GetActiveView().GetCommander().HandleCommand( F_GOFILEEND, true, 0, 0, 0, 0 );
		}
		return 0L;

	//タブウインドウ	//@@@ 2003.05.31 MIK
	case MYWM_TAB_WINDOW_NOTIFY:
		m_cTabWnd.TabWindowNotify( wParam, lParam );
		{
			RECT		rc;
			::GetClientRect( GetHwnd(), &rc );
			OnSize2( m_nWinSizeType, MAKELONG( rc.right - rc.left, rc.bottom - rc.top ), false );
			GetActiveView().SetIMECompFormPos();
		}
		return 0L;

	//アウトライン	// 2010.06.06 ryoji
	case MYWM_OUTLINE_NOTIFY:
		m_cDlgFuncList.OnOutlineNotify( wParam, lParam );
		return 0L;

	//バーの表示・非表示	//@@@ 2003.06.10 MIK
	case MYWM_BAR_CHANGE_NOTIFY:
		if( GetHwnd() != (HWND)lParam )
		{
			switch( wParam )
			{
			case MYBCN_TOOLBAR:
				LayoutToolBar();	// 2006.12.19 ryoji
				break;
			case MYBCN_FUNCKEY:
				LayoutFuncKey();	// 2006.12.19 ryoji
				break;
			case MYBCN_TAB:
				LayoutTabBar();		// 2006.12.19 ryoji
				if( m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd
					&& !m_pShareData->m_Common.m_sTabBar.m_bDispTabWndMultiWin )
				{
					::ShowWindow(GetHwnd(), SW_HIDE);
				}
				else
				{
					// ::ShowWindow( hwnd, SW_SHOWNA ) だと非表示から表示に切り替わるときに Z-order がおかしくなることがあるので ::SetWindowPos を使う
					::SetWindowPos( hwnd, nullptr,0,0,0,0,
									SWP_SHOWWINDOW | SWP_NOACTIVATE
									| SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER );
				}
				break;
			case MYBCN_STATUSBAR:
				LayoutStatusBar();		// 2006.12.19 ryoji
				break;
			case MYBCN_MINIMAP:
				LayoutMiniMap();
				break;
			default:
				break;
			}
			EndLayoutBars();	// 2006.12.19 ryoji
		}
		DarkMode::setChildCtrlsSubclassAndTheme(hwnd);
		return 0L;

	//by 鬼 (2) MYWM_CHECKSYSMENUDBLCLKは不要に, WM_LBUTTONDBLCLK追加
	case WM_NCLBUTTONDOWN:
		return OnNcLButtonDown(wParam, lParam);

	case WM_NCLBUTTONUP:
		return OnNcLButtonUp(wParam, lParam);

	case WM_LBUTTONDBLCLK:
		return OnLButtonDblClk(wParam, lParam);

#if 0
	case WM_IME_NOTIFY:	// Nov. 26, 2006 genta
		if( wParam == IMN_SETCONVERSIONMODE || wParam == IMN_SETOPENSTATUS){
			GetActiveView().GetCaret().ShowEditCaret();
		}
		return DefWindowProc( hwnd, uMsg, wParam, lParam );
#endif

	case WM_NCPAINT:
		DefWindowProc( hwnd, uMsg, wParam, lParam );
		if( nullptr == m_cStatusBar.GetStatusHwnd() ){
			PrintMenubarMessage( nullptr );
		}
		return 0;

	case WM_NCACTIVATE:
		// 編集ウィンドウ切替中（タブまとめ時）はタイトルバーのアクティブ／非アクティブ状態をできるだけ変更しないように（１）	// 2007.04.03 ryoji
		// 前面にいるのが編集ウィンドウならアクティブ状態を保持する
		if( m_pShareData->m_sFlags.m_bEditWndChanging && IsSakuraMainWindow(::GetForegroundWindow()) ){
			wParam = TRUE;	// アクティブ
		}
		lRes = DefWindowProc( hwnd, uMsg, wParam, lParam );
		if( nullptr == m_cStatusBar.GetStatusHwnd() ){
			PrintMenubarMessage( nullptr );
		}
		return lRes;

	case WM_SETTEXT:
		// 編集ウィンドウ切替中（タブまとめ時）はタイトルバーのアクティブ／非アクティブ状態をできるだけ変更しないように（２）	// 2007.04.03 ryoji
		// タイマーを使用してタイトルの変更を遅延する
		if( m_pShareData->m_sFlags.m_bEditWndChanging ){
			delete[] m_pszLastCaption;
			m_pszLastCaption = new WCHAR[ ::wcslen((LPCWSTR)lParam) + 1 ];
			::wcscpy( m_pszLastCaption, (LPCWSTR)lParam );	// 変更後のタイトルを記憶しておく
			::SetTimer( GetHwnd(), IDT_CAPTION, 50, nullptr );
			return 0L;
		}
		::KillTimer( GetHwnd(), IDT_CAPTION );	// タイマーが残っていたら削除する（遅延タイトルを破棄）
		return DefWindowProc( hwnd, uMsg, wParam, lParam );

	case WM_TIMER:
		if( !OnTimer(wParam, lParam) )
			return 0L;
		return DefWindowProc( hwnd, uMsg, wParam, lParam );

	default:
#if 0
// << 20020331 aroka 再変換対応 for 95/NT
		if( uMsg == m_uMSIMEReconvertMsg || uMsg == m_uATOKReconvertMsg){
			return Views_DispatchEvent( hwnd, uMsg, wParam, lParam );
		}
// >> by aroka
#endif
		return DefWindowProc( hwnd, uMsg, wParam, lParam );
	}
}

/*! 終了時の処理

	@param hWndFrom [in] 終了要求の Wimdow Handle	//2013/4/9 Uchi

	@retval TRUE: 終了して良い / FALSE: 終了しない
*/
int	CEditWnd::OnClose(HWND hWndActive, bool bGrepNoConfirm )
{
	/* ファイルを閉じるときのMRU登録 & 保存確認 & 保存実行 */
	int nRet = GetDocument()->OnFileClose( bGrepNoConfirm );
	if( !nRet ) return nRet;

	// パラメータでハンドルを貰う様にしたので検索を削除	2013/4/9 Uchi
	if( hWndActive ){
		// アクティブ化制御ウィンドウをアクティブ化する
		if( IsSakuraMainWindow(hWndActive) ){
			ActivateFrameWindow(hWndActive);	// エディタ
		}else{
			::SetForegroundWindow(hWndActive);	// タスクトレイ
		}
	}

#if 0
	// 2005.09.01 ryoji タブまとめ表示の場合は次のウィンドウを前面に（終了時のウィンドウちらつきを抑制）
	if( m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd
		&& !m_pShareData->m_Common.m_sTabBar.m_bDispTabWndMultiWin )
	{
		int i, j;
		EditNode*	p = NULL;
		int nCount = CAppNodeManager::getInstance()->GetOpenedWindowArr( &p, FALSE );
		if( nCount > 1 )
		{
			for( i = 0; i < nCount; i++ )
			{
				if( p[ i ].GetHwnd() == GetHwnd() )
					break;
			}
			if( i < nCount )
			{
				for( j = i + 1; j < nCount; j++ )
				{
					if( p[ j ].m_nGroup == p[ i ].m_nGroup )
						break;
				}
				if( j >= nCount )
				{
					for( j = 0; j < i; j++ )
					{
						if( p[ j ].m_nGroup == p[ i ].m_nGroup )
							break;
					}
				}
				if( j != i )
				{
					HWND hwnd = p[ j ].GetHwnd();
					{
						// 2006.01.28 ryoji
						// タブまとめ表示でこの画面が非表示から表示に変わってすぐ閉じる場合(タブの中クリック時等)、
						// 以前のウィンドウが消えるよりも先に一気にここまで処理が進んでしまうと
						// あとで画面がちらつくので、以前のウィンドウが消えるのをちょっとだけ待つ
						int iWait = 0;
						while( ::IsWindowVisible( hwnd ) && iWait++ < 20 )
							::Sleep(1);
					}
					if( !::IsWindowVisible( hwnd ) )
					{
						ActivateFrameWindow( hwnd );
					}
				}
			}
		}
		if( p ) delete []p;
	}
#endif	// 0

	return nRet;
}

/*! WM_COMMAND処理
	@date 2000.11.15 JEPRO //ショートカットキーがうまく働かないので殺してあった下の2行(F_HELP_CONTENTS,F_HELP_SEARCH)を修正・復活
	@date 2013.05.09 novice 重複するメッセージ処理削除
*/
void CEditWnd::OnCommand( WORD wNotifyCode, WORD wID , HWND hwndCtl )
{
	if (m_bCSVTableMode && wID == F_COPY &&
		(wNotifyCode == 0 || wNotifyCode == CMD_FROM_MOUSE || wNotifyCode == 1) &&
		::GetFocus() == m_hwndCSVTable) {
		if (CopyCSVTableSelection()) return;
	}
	if (m_bRealtimeFilterMode && (wNotifyCode == 0 || wNotifyCode == 1) &&
		(wID == F_COPY || wID == F_CUT || wID == F_PASTE || wID == F_UNDO || wID == F_REDO || wID == F_SELECTALL)) {
		const HWND focus = ::GetFocus();
		if (focus == m_hwndRealtimeFilterInclude || focus == m_hwndRealtimeFilterExclude) {
			if (wID == F_REDO) return;
			const UINT message = wID == F_COPY ? WM_COPY : wID == F_CUT ? WM_CUT :
				wID == F_PASTE ? WM_PASTE : wID == F_UNDO ? WM_UNDO : EM_SETSEL;
			if (wID == F_SELECTALL) ::SendMessageW(focus, EM_SETSEL, 0, -1);
			else ::SendMessageW(focus, message, 0, 0);
			return;
		}
	}
	if (m_bRealtimeFilterMode && m_bRealtimeFilterScanComplete && wID == F_COPY &&
		(wNotifyCode == 0 || wNotifyCode == 1 || wNotifyCode == CMD_FROM_MOUSE)) {
		CEditView& view = GetActiveView();
		if (view.GetSelectionInfo().IsTextSelected()) {
			view.GetCommander().HandleCommand(F_COPY, true, 0, 0, 0, 0);
		} else {
			std::wstring filteredText;
			for (const std::size_t lineIndex : m_vRealtimeFilterMatches) {
				if (lineIndex >= m_vRealtimeFilterLineIndex.size()) continue;
				const CDocLine* line = m_vRealtimeFilterLineIndex[lineIndex];
				if (!line) continue;
				if (!filteredText.empty()) filteredText.append(L"\r\n");
				filteredText.append(line->GetPtr(), static_cast<std::size_t>(line->GetLengthWithoutEOL()));
			}
			if (!filteredText.empty()) view.MySetClipboardData(filteredText.data(), filteredText.size(), false);
		}
		return;
	}
	if (wID == IDC_REALTIME_FILTER_CLOSE && (wNotifyCode == BN_CLICKED || wNotifyCode == 0)) {
		if (m_hwndRealtimeFilterBar) ::ShowWindow(m_hwndRealtimeFilterBar, SW_HIDE);
		GetActiveView().SetFocus();
		m_cToolbar.UpdateToolbar();
		return;
	}
	if (hwndCtl && (wID == IDC_REALTIME_FILTER_INCLUDE || wID == IDC_REALTIME_FILTER_EXCLUDE)) {
		if (wNotifyCode == EN_CHANGE && !m_bRealtimeFilterDocumentLoading) InvalidateRealtimeFilterResults();
		return;
	}
	if (hwndCtl && (wID == IDC_REALTIME_FILTER_LOGIC || wID == IDC_REALTIME_FILTER_CONTEXT)) {
		if (!m_bRealtimeFilterDocumentLoading &&
			(wNotifyCode == CBN_SELCHANGE || wNotifyCode == CBN_EDITCHANGE)) InvalidateRealtimeFilterResults();
		return;
	}
	if (!m_bRealtimeFilterDocumentLoading && hwndCtl &&
		(wID == IDC_REALTIME_FILTER_CASE || wID == IDC_REALTIME_FILTER_REGEX) && wNotifyCode == BN_CLICKED) {
		InvalidateRealtimeFilterResults();
		return;
	}
	if (hwndCtl && wNotifyCode == BN_CLICKED) {
		switch (wID) {
		case IDC_REALTIME_FILTER_CLEAR:
			ClearRealtimeFilterConditions();
			return;
		case IDC_REALTIME_FILTER_RUN:
			StartRealtimeFilterScan();
			return;
		case IDC_REALTIME_FILTER_MARK: {
			if (!m_bRealtimeFilterScanComplete || !GetDocument()) {
				SendStatusMessage(L"先に［検索実行］を完了してください。");
				return;
			}
			bool hasMatchedLine = false;
			bool allMatchedLinesBookmarked = true;
			for (const std::size_t lineIndex : m_vRealtimeFilterMatches) {
				if (lineIndex > static_cast<std::size_t>(std::numeric_limits<Int>::max())) continue;
				if (const CDocLine* line = GetDocument()->m_cDocLineMgr.GetLine(
					CLogicInt(static_cast<Int>(lineIndex)))) {
					hasMatchedLine = true;
					if (!CBookmarkGetter(line).IsBookmarked()) allMatchedLinesBookmarked = false;
				}
			}
			if (!hasMatchedLine) {
				SendStatusMessage(L"該当する行がありません。");
				return;
			}
			const bool setBookmarks = !allMatchedLinesBookmarked;
			for (const std::size_t lineIndex : m_vRealtimeFilterMatches) {
				if (lineIndex > static_cast<std::size_t>(std::numeric_limits<Int>::max())) continue;
				if (CDocLine* line = GetDocument()->m_cDocLineMgr.GetLine(
					CLogicInt(static_cast<Int>(lineIndex)))) {
					CBookmarkSetter(line).SetBookmark(setBookmarks);
				}
			}
			Views_Redraw();
			SendStatusMessage((L"該当行 " + std::to_wstring(m_vRealtimeFilterMatches.size()) + L" 行のマークを" +
				(setBookmarks ? L"設定しました。" : L"解除しました。")).c_str());
			return;
		}
		case IDC_REALTIME_FILTER_CANCEL:
			if (!m_bRealtimeFilterScanActive) return;
			::KillTimer(GetHwnd(), IDT_REALTIME_FILTER_SCAN);
			++m_uRealtimeFilterToken;
			if (m_pRealtimeFilterService) m_pRealtimeFilterService->Cancel();
			m_bRealtimeFilterScanActive = false;
			if (m_hwndRealtimeFilterCancel) ::ShowWindow(m_hwndRealtimeFilterCancel, SW_HIDE);
			if (m_hwndRealtimeFilterRun) ::ShowWindow(m_hwndRealtimeFilterRun, SW_SHOW);
			m_bRealtimeFilterBatchInFlight = false;
			m_bRealtimeFilterHasPendingBatch = false;
			m_bRealtimeFilterScanComplete = false;
			m_pRealtimeFilterScanLine = nullptr;
			m_vRealtimeFilterPendingBatch.clear();
			m_vRealtimeFilterAppendCacheFingerprints.clear();
			m_vRealtimeFilterAppendCacheMatches.clear();
			m_bRealtimeFilterAppendCachePending = false;
			m_bRealtimeFilterAppendCacheActive = false;
			if (GetDocument()) GetDocument()->m_cLayoutMgr.SetRealtimeFilterVisibleRanges({}, false);
			GetActiveView().Redraw();
			GetActiveView().AdjustScrollBars();
			if (m_hwndRealtimeFilterStats) {
				const std::wstring status = L"処理を中止しました。原文全行を表示しています（途中一致 " +
					std::to_wstring(m_vRealtimeFilterMatches.size()) + L" 行）";
				::SetWindowTextW(m_hwndRealtimeFilterStats, status.c_str());
			}
			return;
		case IDC_REALTIME_FILTER_AUTOSCROLL:
			m_bRealtimeFilterAutoScroll = ::SendMessageW(m_hwndRealtimeFilterAutoScroll, BM_GETCHECK, 0, 0) == BST_CHECKED;
			return;
		default: break;
		}
	}
	if (m_bRealtimeFilterMode && (wNotifyCode == 0 || wNotifyCode == CMD_FROM_MOUSE)) {
		if (wID == F_FILEOPEN || wID == F_FILEOPEN_DROPDOWN || wID == F_FILECLOSE_OPEN || wID == F_FILESAVECLOSE ||
			wID == F_FILECLOSE || wID == F_WINCLOSE || wID == F_FILENEW ||
			wID == F_EXITALL || wID == F_EXITALLEDITORS) {
			CloseRealtimeFilter();
		}
	}
	// 検索ボックスからの WM_COMMAND はすべてコンボボックス通知
	// ##### 検索ボックス処理はツールバー側の WindowProc に集約するほうがスマートかも
	if( m_cToolbar.GetSearchHwnd() && hwndCtl == m_cToolbar.GetSearchHwnd() ){
		switch( wNotifyCode ){
		case CBN_SETFOCUS:
			m_nCurrentFocus = F_SEARCH_BOX;
			break;
		case CBN_KILLFOCUS:
		{
			m_nCurrentFocus = 0;
			//フォーカスがはずれたときに検索キーにしてしまう。
			//検索キーワードを取得
			std::wstring	strText;
			if( m_cToolbar.GetSearchKey(strText) )	//キー文字列がある
			{
				//検索キーを登録
				if( strText.length() < _MAX_PATH ){
					CSearchKeywordManager().AddToSearchKeyArr( strText.c_str() );
				}
				GetActiveView().m_strCurSearchKey = std::move(strText);
				GetActiveView().m_bCurSearchUpdate = true;
				GetActiveView().ChangeCurRegexp();
			}
			break;
		}
		default:
			break;
		}
		return;	// CBN_SELCHANGE(1) がアクセラレータと誤認されないようにここで抜ける（rev1886 の問題の抜本対策）
	}

	switch( wNotifyCode ){
	/* メニューからのメッセージ */
	case 0:
	case CMD_FROM_MOUSE: // 2006.05.19 genta マウスから呼びだされた場合
		//ウィンドウ切り替え
		if( wID - IDM_SELWINDOW >= 0 && wID - IDM_SELWINDOW < m_pShareData->m_sNodes.m_nEditArrNum ){
			ActivateFrameWindow( m_pShareData->m_sNodes.m_pEditArr[wID - IDM_SELWINDOW].GetHwnd() );
		}
		//最近使ったファイル
		else if( wID - IDM_SELMRU >= 0 && wID - IDM_SELMRU < 999){
			/* 指定ファイルが開かれているか調べる */
			const CMRUFile cMRU;
			EditInfo checkEditInfo;
			cMRU.GetEditInfo(wID - IDM_SELMRU, &checkEditInfo);
			SLoadInfo sLoadInfo(checkEditInfo.m_szPath, checkEditInfo.m_nCharCode, false);
			GetDocument()->m_cDocFileOperation.FileLoad( &sLoadInfo );	//	Oct.  9, 2004 genta 共通関数化
		}
		//最近使ったフォルダー
		else if( wID - IDM_SELOPENFOLDER >= 0 && wID - IDM_SELOPENFOLDER < 999){
			//フォルダー取得
			const CMRUFolder cMRUFolder;
			LPCWSTR pszFolderPath = cMRUFolder.GetPath( wID - IDM_SELOPENFOLDER );

			//Stonee, 2001/12/21 UNCであれば接続を試みる
			NetConnect( pszFolderPath );

			//「ファイルを開く」ダイアログ
			SLoadInfo sLoadInfo(L"", CODE_AUTODETECT, false);
			CDocFileOperation& cDocOp = GetDocument()->m_cDocFileOperation;
			std::vector<std::wstring> files;
			if( cDocOp.OpenFileDialog(GetHwnd(), pszFolderPath, &sLoadInfo, files) ){
				sLoadInfo.cFilePath = files[0].c_str();
				//開く
				cDocOp.FileLoad( &sLoadInfo );

				// 新たな編集ウィンドウを起動
				size_t nSize = files.size();
				for( size_t f = 1; f < nSize; f++ ){
					sLoadInfo.cFilePath = files[f].c_str();
					CControlTray::OpenNewEditor( G_AppInstance(), GetHwnd(), sLoadInfo, nullptr, true );
				}
			}
		}
		//その他コマンド
		else{
			//ビューにフォーカスを移動しておく
			if( wID != F_SEARCH_BOX && m_nCurrentFocus == F_SEARCH_BOX ) {
				::SetFocus( GetActiveView().GetHwnd() );
			}

			// コマンドコードによる処理振り分け
			//	May 19, 2006 genta 上位ビットを渡す
			//	Jul. 7, 2007 genta 上位ビットを定数に
			GetDocument()->HandleCommand( (EFunctionCode)(wID | 0) );
		}
		break;
	/* アクセラレータからのメッセージ */
	case 1:
		{
			//ビューにフォーカスを移動しておく
			if( wID != F_SEARCH_BOX && m_nCurrentFocus == F_SEARCH_BOX )
				::SetFocus( GetActiveView().GetHwnd() );

			EFunctionCode nFuncCode = CKeyBind::GetFuncCode(
				wID,
				m_pShareData->m_Common.m_sKeyBind.m_nKeyNameArrNum,
				m_pShareData->m_Common.m_sKeyBind.m_pKeyNameArr
			);
			GetDocument()->HandleCommand( (EFunctionCode)(nFuncCode | FA_FROMKEYBOARD) );
		}
		break;
	default:
		break;
	}

	return;
}

//	キーワード：メニューバー順序
//	Sept.14, 2000 Jepro note: メニューバーの項目のキャプションや順番設定などは以下で行っているらしい
//	Sept.16, 2000 Jepro note: アイコンとの関連付けはCShareData_new2.cppファイルで行っている
//	2010/5/16	Uchi	動的に作成する様に変更
void CEditWnd::InitMenu( HMENU hMenu, UINT uPos, BOOL fSystemMenu )
{
	int			cMenuItems;
	int			nPos;
	UINT		fuFlags;
	int			i;
	HMENU		hMenuPopUp;

	MENUINFO mi = { sizeof(mi) };
	mi.fMask = MIM_STYLE;
	mi.dwStyle = MNS_CHECKORBMP;
	SetMenuInfo(hMenu, &mi);

	if( hMenu == ::GetSubMenu( ::GetMenu( GetHwnd() ), uPos )
		&& !fSystemMenu ){
		// 情報取得
		const CommonSetting_MainMenu*	pcMenu = &m_pShareData->m_Common.m_sMainMenu;
		const CMainMenu*	cMainMenu;
		int			nIdxStr;
		int			nIdxEnd;
		int			nLv;
		std::vector<HMENU>	hSubMenu;
		wchar_t tmpMenuName[MAX_MAIN_MENU_NAME_LEN+1];
		const wchar_t *pMenuName;

		nIdxStr = pcMenu->m_nMenuTopIdx[uPos];
		nIdxEnd = (uPos < MAX_MAINMENU_TOP) ? pcMenu->m_nMenuTopIdx[uPos+1] : -1;
		if (nIdxEnd < 0) {
			nIdxEnd = pcMenu->m_nMainMenuNum;
		}

		// メニュー 初期化
		m_cMenuDrawer.ResetContents();
		cMenuItems = ::GetMenuItemCount( hMenu );
		for( i = cMenuItems - 1; i >= 0; i-- ){
			::DeleteMenu( hMenu, i, MF_BYPOSITION );
		}
		// The CSV operations are consolidated into one tabbed window. Normalize
		// the popup at display time as well as during profile migration so an
		// older persisted menu can never expose the retired individual commands.
		if (nIdxStr >= 0 && nIdxStr < pcMenu->m_nMainMenuNum &&
			pcMenu->m_cMainMenuTbl[nIdxStr].m_nFunc == F_CSV_TOPMENU) {
			InitMenu_Function(hMenu, static_cast<EFunctionCode>(F_CSV_EDIT), LS(F_CSV_EDIT), L"");
			return;
		}

		// メニュー作成
		hSubMenu.push_back( hMenu );
		nLv = 1;
		if (pcMenu->m_cMainMenuTbl[nIdxStr].m_nType == T_SPECIAL) {
			nLv = 0;
			nIdxStr--;
		}
		for (i = nIdxStr + 1; i < nIdxEnd; i++) {
			cMainMenu = &pcMenu->m_cMainMenuTbl[i];
			if (cMainMenu->m_nLevel != nLv) {
				nLv = cMainMenu->m_nLevel;
				if (hSubMenu.size() < (size_t)nLv) {
					// 保護
					break;
				}
				hMenu = hSubMenu[nLv-1];
			}
			switch (cMainMenu->m_nType) {
			case T_NODE:
				hMenuPopUp = ::CreatePopupMenu();
				if (cMainMenu->m_nFunc != 0 && cMainMenu->m_sName[0] == L'\0') {
					// ストリングテーブルから読み込み
					wcsncpy_s(tmpMenuName, std::size(tmpMenuName), LS( cMainMenu->m_nFunc ), _TRUNCATE);
					pMenuName = tmpMenuName;
				}else{
					pMenuName = cMainMenu->m_sName;
				}
				m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING | MF_POPUP, (UINT_PTR)hMenuPopUp ,
					pMenuName, cMainMenu->m_sKey );
				if (hSubMenu.size() > (size_t)nLv) {
					hSubMenu[nLv] = hMenuPopUp;
				}
				else {
					hSubMenu.push_back( hMenuPopUp );
				}
				break;
			case T_LEAF:
				InitMenu_Function( hMenu, cMainMenu->m_nFunc, cMainMenu->m_sName, cMainMenu->m_sKey );
				break;
			case T_SEPARATOR:
				m_cMenuDrawer.MyAppendMenuSep( hMenu, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr );
				break;
			case T_SPECIAL:
				bool	bInList;		// リストが1個以上ある
				bInList = InitMenu_Special( hMenu, cMainMenu->m_nFunc );
				// リストが無い場合の処理
				//分割線に囲まれ、かつリストなし ならば 次の分割線をスキップ
				if (!bInList &&
					i + 1 < nIdxEnd &&
					T_SEPARATOR == pcMenu->m_cMainMenuTbl[i + 1].m_nType &&
					cMainMenu->m_nLevel == pcMenu->m_cMainMenuTbl[i + 1].m_nLevel &&
					(i == nIdxStr + 1 || (0 < i && T_SEPARATOR == pcMenu->m_cMainMenuTbl[i - 1].m_nType && cMainMenu->m_nLevel == pcMenu->m_cMainMenuTbl[i - 1].m_nLevel))) {
						i++;		// スキップ
				}
				break;
			}
		}
		if (nLv > 0) {
			// レベルが戻っていない
			hMenu = hSubMenu[0];
		}
		// 子の無い設定SubMenuのDesable
		CheckFreeSubMenu( GetHwnd(), hMenu, uPos );
	}

//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
//	if (m_pPrintPreview)	return;	//	印刷プレビューモードなら排除。（おそらく排除しなくてもいいと思うんだけど、念のため）

	/* 機能が利用可能かどうか、チェック状態かどうかを一括チェック */
	cMenuItems = ::GetMenuItemCount( hMenu );
	for (nPos = 0; nPos < cMenuItems; nPos++) {
		EFunctionCode	id = (EFunctionCode)::GetMenuItemID(hMenu, nPos);
		if (static_cast<UINT>(id) == SC_COPY_DOCUMENT_FILENAME ||
			static_cast<UINT>(id) == SC_COPY_DOCUMENT_FULL_PATH) {
			continue;
		}
		/* 機能が利用可能か調べる */
		//	Jan.  8, 2006 genta 機能が有効な場合には明示的に再設定しないようにする．
		if( ! IsFuncEnable( GetDocument(), m_pShareData, id ) ){
			fuFlags = MF_BYCOMMAND | MF_DISABLED;
			::EnableMenuItem(hMenu, id, fuFlags);
		}

		/* 機能がチェック状態か調べる */
		if( IsFuncChecked( GetDocument(), m_pShareData, id ) ){
			fuFlags = MF_BYCOMMAND | MF_CHECKED;
			::CheckMenuItem(hMenu, id, fuFlags);
		}
		/* else{
			fuFlags = MF_BYCOMMAND | MF_UNCHECKED;
		}
		*/
	}

	return;
}

/*!	通常コマンド(Special以外)のメニューへの追加
*/
void CEditWnd::InitMenu_Function(HMENU hMenu, EFunctionCode eFunc, const wchar_t* pszName, const wchar_t* pszKey)
{
	const wchar_t* psName = nullptr;
	/* メニューラベルの作成 */
	// カスタムメニュー
	if (eFunc == F_MENU_RBUTTON
	  || (eFunc >= F_CUSTMENU_1 && eFunc <= F_CUSTMENU_24)) {
		int j;
		//	右クリックメニュー
		if (eFunc == F_MENU_RBUTTON) {
			j = CUSTMENU_INDEX_FOR_RBUTTONUP;
		}
		else {
			j = eFunc - F_CUSTMENU_BASE;
		}

		int nFlag = MF_BYPOSITION | MF_STRING | MF_GRAYED;
		if( m_pShareData->m_Common.m_sCustomMenu.m_nCustMenuItemNumArr[j] > 0 ){
			nFlag = MF_BYPOSITION | MF_STRING;
		}
		WCHAR buf[ MAX_CUSTOM_MENU_NAME_LEN + 1 ];
		m_cMenuDrawer.MyAppendMenu( hMenu, nFlag,
			eFunc, GetDocument()->m_cFuncLookup.Custmenu2Name( j, buf, int(std::size(buf)) ), pszKey );
	}
	// マクロ
	else if (eFunc >= F_USERMACRO_0 && eFunc < F_USERMACRO_0 + (int)MAX_CUSTMACRO) {
		MacroRec *mp = &m_pShareData->m_Common.m_sMacro.m_MacroTable[eFunc - F_USERMACRO_0];
		if (mp->IsEnabled()) {
			psName = mp->m_szName[0] ? mp->m_szName : mp->m_szFile;
			m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING,
				eFunc, psName, pszKey );
		}
		else {
			psName = L"-- undefined macro --";
			m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING | MF_GRAYED,
				eFunc, psName, pszKey );
		}
	}
	// プラグインコマンド
	else if (eFunc >= F_PLUGCOMMAND_FIRST && eFunc < F_PLUGCOMMAND_LAST) {
		WCHAR szLabel[256];
		if( 0 < CJackManager::getInstance()->GetCommandName( eFunc, szLabel, int(std::size(szLabel)) ) ){
			m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING,
				eFunc, szLabel, pszKey,
				TRUE, eFunc );
		}else{
			// not found
			psName = L"-- undefined plugin command --";
			m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING | MF_GRAYED,
				eFunc, psName, pszKey );
		}
	}else{
		switch (eFunc) {
		case F_RECKEYMACRO:
		case F_SAVEKEYMACRO:
		case F_LOADKEYMACRO:
		case F_EXECKEYMACRO:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				!m_pShareData->m_sFlags.m_bRecordingKeyMacro);
			break;
		case F_SPLIT_V:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				m_cSplitterWnd.GetAllSplitRows() == 1 );
			break;
		case F_SPLIT_H:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				m_cSplitterWnd.GetAllSplitCols() == 1 );
			break;
		case F_SPLIT_VH:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				m_cSplitterWnd.GetAllSplitRows() == 1 || m_cSplitterWnd.GetAllSplitCols() == 1 );
			break;
		case F_TAB_CLOSEOTHER:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd != 0 );
			break;
		case F_TOPMOST:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				((DWORD)::GetWindowLongPtr( GetHwnd(), GWL_EXSTYLE ) & WS_EX_TOPMOST) == 0 );
			break;
		case F_BIND_WINDOW:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				(!m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd
				|| m_pShareData->m_Common.m_sTabBar.m_bDispTabWndMultiWin) );
			break;
		case F_SHOWTOOLBAR:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				!m_pShareData->m_Common.m_sWindow.m_bMenuIcon | !m_cToolbar.GetToolbarHwnd() );
			break;
		case F_SHOWFUNCKEY:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				!m_pShareData->m_Common.m_sWindow.m_bMenuIcon | !m_cFuncKeyWnd.GetHwnd() );
			break;
		case F_SHOWTAB:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				!m_pShareData->m_Common.m_sWindow.m_bMenuIcon | !m_cTabWnd.GetHwnd() );
			break;
		case F_SHOWSTATUSBAR:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				!m_pShareData->m_Common.m_sWindow.m_bMenuIcon | !m_cStatusBar.GetStatusHwnd() );
			break;
		case F_SHOWMINIMAP:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				!m_pShareData->m_Common.m_sWindow.m_bMenuIcon | !m_cMiniMapView.GetHwnd() );
			break;
		case F_TOGGLE_KEY_SEARCH:
			SetMenuFuncSel( hMenu, eFunc, pszKey,
				!m_pShareData->m_Common.m_sWindow.m_bMenuIcon | !IsFuncChecked( GetDocument(), m_pShareData, F_TOGGLE_KEY_SEARCH ) );
			break;
		case F_WRAPWINDOWWIDTH:
			{
				CKetaXInt ketas;
				WCHAR*	pszLabel;
				CEditView::TOGGLE_WRAP_ACTION mode = GetActiveView().GetWrapMode( &ketas );
				if( mode == CEditView::TGWRAP_NONE ){
					m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING | MF_GRAYED, F_WRAPWINDOWWIDTH , L"", pszKey );
				}
				else {
					WCHAR szBuf[60];
					pszLabel = szBuf;
					if( mode == CEditView::TGWRAP_FULL ){
						auto_sprintf(
							szBuf,
							LS( STR_WRAP_WIDTH_FULL ),	//L"折り返し桁数: %d 桁（最大）",
							MAXLINEKETAS
						);
					}
					else if( mode == CEditView::TGWRAP_WINDOW ){
						auto_sprintf(
							szBuf,
							LS( STR_WRAP_WIDTH_WINDOW ),	//L"折り返し桁数: %d 桁（右端）",
							int((Int)GetActiveView().ViewColNumToWrapColNum(
								GetActiveView().GetTextArea().m_nViewColNum
							))
						);
					}
					else {
						auto_sprintf(
							szBuf,
							LS( STR_WRAP_WIDTH_FIXED ),	//L"折り返し桁数: %d 桁（指定）",
							int((Int)GetDocument()->m_cDocType.GetDocumentAttribute().m_nMaxLineKetas)
						);
					}
					m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, F_WRAPWINDOWWIDTH , pszLabel, pszKey );
				}
			}
			break;
		case F_CSV_TABLE_VIEW:
			m_cMenuDrawer.MyAppendMenu(hMenu,
				MF_BYPOSITION | MF_STRING |
				(enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CSVTable) ? 0 : MF_GRAYED) |
				(IsCSVTableMode() ? MF_CHECKED : 0),
				eFunc, pszName, pszKey);
			break;
		case F_CSV_EDIT:
			m_cMenuDrawer.MyAppendMenu(hMenu,
				MF_BYPOSITION | MF_STRING |
				(enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CSVTable) ? 0 : MF_GRAYED),
				eFunc, pszName, pszKey);
			break;
		case F_CSV_OPTIONS:
		case F_CSV_CHECK:
		case F_CSV_FILTER:
		case F_CSV_SORT:
			m_cMenuDrawer.MyAppendMenu(hMenu,
				MF_BYPOSITION | MF_STRING |
				(enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CSVTable) && IsCSVTableMode()
					? 0 : MF_GRAYED),
				eFunc, pszName, pszKey);
			break;
		default:
			m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, eFunc,
				pszName, pszKey );
			break;
		}
	}
}

/*!	Specialコマンドのメニューへの追加
*/
bool CEditWnd::InitMenu_Special(HMENU hMenu, EFunctionCode eFunc)
{
	int j;
	bool bInList = false;
	switch (eFunc) {
	case F_WINDOW_LIST:				// ウィンドウリスト
		{
			EditNode*	pEditNodeArr;
			int nRowNum = CAppNodeManager::getInstance()->GetOpenedWindowArr( &pEditNodeArr, TRUE );
			WinListMenu(hMenu, pEditNodeArr, nRowNum, false);
			bInList = (nRowNum > 0);
			delete [] pEditNodeArr;
		}
		break;
	case F_FILE_USED_RECENTLY:		// 最近使ったファイル
		/* MRUリストのファイルのリストをメニューにする */
		{
			//@@@ 2001.12.26 YAZAKI MRUリストは、CMRUに依頼する
			const CMRUFile cMRU;
			cMRU.CreateMenu( hMenu, &m_cMenuDrawer );	//	ファイルメニュー
			bInList = (cMRU.MenuLength() > 0);
		}
		break;
	case F_FOLDER_USED_RECENTLY:	// 最近使ったフォルダー
		/* 最近使ったフォルダーのメニューを作成 */
		{
			//@@@ 2001.12.26 YAZAKI OPENFOLDERリストは、CMRUFolderにすべて依頼する
			const CMRUFolder cMRUFolder;
			cMRUFolder.CreateMenu( hMenu, &m_cMenuDrawer );
			bInList = (cMRUFolder.MenuLength() > 0);
		}
		break;
	case F_CUSTMENU_LIST:			// カスタムメニューリスト
		WCHAR buf[ MAX_CUSTOM_MENU_NAME_LEN + 1 ];
		//	右クリックメニュー
		if( m_pShareData->m_Common.m_sCustomMenu.m_nCustMenuItemNumArr[0] > 0 ){
			 m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING,
				 F_MENU_RBUTTON, GetDocument()->m_cFuncLookup.Custmenu2Name( 0, buf, int(std::size(buf)) ), L"" );
			bInList = true;
		}
		//	カスタムメニュー
		for( j = 1; j < MAX_CUSTOM_MENU; ++j ){
			if( m_pShareData->m_Common.m_sCustomMenu.m_nCustMenuItemNumArr[j] > 0 ){
				 m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING,
			 		F_CUSTMENU_BASE + j, GetDocument()->m_cFuncLookup.Custmenu2Name( j, buf, int(std::size(buf)) ), L""  );
				bInList = true;
			}
		}
		break;
	case F_USERMACRO_LIST:			// 登録済みマクロリスト
		for( j = 0; j < MAX_CUSTMACRO; ++j ){
			MacroRec *mp = &m_pShareData->m_Common.m_sMacro.m_MacroTable[j];
			if( mp->IsEnabled() ){
				if(  mp->m_szName[0] ){
					m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, F_USERMACRO_0 + j, mp->m_szName, L"" );
				}
				else {
					m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, F_USERMACRO_0 + j, mp->m_szFile, L"" );
				}
				bInList = true;
			}
		}
		break;
	case F_PLUGIN_LIST:				// プラグインコマンドリスト
		//プラグインコマンドを提供するプラグインを列挙する
		{
			const CJackManager* pcJackManager = CJackManager::getInstance();
			const CPlugin* prevPlugin = nullptr;
			HMENU hMenuPlugin = nullptr;

			CPlug::Array plugs = pcJackManager->GetPlugs( PP_COMMAND );
			for( CPlug::ArrayIter it = plugs.cbegin(); it != plugs.cend(); it++ ){
				const CPlugin* curPlugin = &(*it)->m_cPlugin;
				if( curPlugin != prevPlugin ){
					//プラグインが変わったらプラグインポップアップメニューを登録
					hMenuPlugin = ::CreatePopupMenu();
					m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING | MF_POPUP, (UINT_PTR)hMenuPlugin, curPlugin->m_sName.c_str(), L"" );
					prevPlugin = curPlugin;
				}

				//コマンドを登録
				m_cMenuDrawer.MyAppendMenu( hMenuPlugin, MF_BYPOSITION | MF_STRING,
					(*it)->GetFunctionCode(), (*it)->m_sLabel.c_str(), L"",
					TRUE, (*it)->GetFunctionCode() );
			}
			bInList = (prevPlugin != nullptr);
		}
		break;
	default:
		break;
	}
	return bInList;
}

// メニューバーの無効化を検査	2010/6/18 Uchi
void CEditWnd::CheckFreeSubMenu( HWND hWnd, HMENU hMenu, UINT uPos )
{
	int 	cMenuItems;

	cMenuItems = ::GetMenuItemCount( hMenu );
	if (cMenuItems == 0) {
		// 下が無いので無効化
		::EnableMenuItem( ::GetMenu( hWnd ), uPos, MF_BYPOSITION | MF_GRAYED );
	}
	else {
		// 下位レベルを検索
		CheckFreeSubMenuSub( hMenu, 1 );
	}
}

// メニューバーの無効化を検査	2010/6/18 Uchi
void CEditWnd::CheckFreeSubMenuSub( HMENU hMenu, int nLv )
{
	HMENU	hSubMenu;
	int 	cMenuItems;
	int 	nPos;

	cMenuItems = ::GetMenuItemCount( hMenu );
	for (nPos = 0; nPos < cMenuItems; nPos++) {
		hSubMenu = ::GetSubMenu( hMenu, nPos );
		if (hSubMenu != nullptr) {
			if ( ::GetMenuItemCount( hSubMenu ) == 0) {
				// 下が無いので無効化
				::EnableMenuItem(hMenu, nPos, MF_BYPOSITION | MF_GRAYED);
			}
			else {
				// 下位レベルを検索
				CheckFreeSubMenuSub( hSubMenu, nLv + 1 );
			}
		}
	}
}

//	フラグにより表示文字列の選択をする。
//		2010/5/19	Uchi
void CEditWnd::SetMenuFuncSel( HMENU hMenu, EFunctionCode nFunc, const WCHAR* sKey, bool flag )
{
	int				i;
	const WCHAR*	sName = L"";
	for (i = 0; i < int(std::size(sFuncMenuName)) ;i++) {
		if (sFuncMenuName[i].eFunc == nFunc) {
			sName = flag ? LS( sFuncMenuName[i].nNameId[0] ) : LS( sFuncMenuName[i].nNameId[1] );
		}
	}
	assert( wcslen(sName) );

	m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, nFunc, sName, sKey );
}

STDMETHODIMP CEditWnd::DragEnter(
	LPDATAOBJECT pDataObject,
	DWORD dwKeyState,
	POINTL pt [[maybe_unused]],
	LPDWORD pdwEffect
) const
{
	if( pDataObject == nullptr || pdwEffect == nullptr ){
		return E_INVALIDARG;
	}

	// 右ボタンファイルドロップの場合だけ処理する
	if( !((MK_RBUTTON & dwKeyState) && IsDataAvailable(pDataObject, CF_HDROP)) ){
		*pdwEffect = DROPEFFECT_NONE;
		return E_INVALIDARG;
	}

	// 印刷プレビューでは受け付けない
	if( m_pPrintPreview ){
		*pdwEffect = DROPEFFECT_NONE;
		return E_INVALIDARG;
	}

	*pdwEffect &= DROPEFFECT_LINK;
	return S_OK;
}

STDMETHODIMP CEditWnd::DragOver(
	DWORD dwKeyState [[maybe_unused]],
	POINTL pt [[maybe_unused]],
	LPDWORD pdwEffect
) const
{
	if( pdwEffect == nullptr )
		return E_INVALIDARG;

	*pdwEffect &= DROPEFFECT_LINK;
	return S_OK;
}

STDMETHODIMP CEditWnd::DragLeave() const
{
	return S_OK;
}

STDMETHODIMP CEditWnd::Drop(LPDATAOBJECT pDataObject, [[maybe_unused]] DWORD dwKeyState, [[maybe_unused]] POINTL pt, LPDWORD pdwEffect)
{
	if( pDataObject == nullptr || pdwEffect == nullptr )
		return E_INVALIDARG;

	// ファイルドロップをアクティブビューで処理する
	*pdwEffect &= DROPEFFECT_LINK;
	return GetActiveView().PostMyDropFiles( pDataObject );
}

/* ファイルがドロップされた */
void CEditWnd::OnDropFiles( HDROP hDrop )
{
	POINT		pt;
	int			cFiles, i;
	EditInfo*	pfi;
	HWND		hWndOwner;

	::DragQueryPoint( hDrop, &pt );
	cFiles = (int)::DragQueryFile( hDrop, 0xFFFFFFFF, nullptr, 0);
	/* ファイルをドロップしたときは閉じて開く */
	if( m_pShareData->m_Common.m_sFile.m_bDropFileAndClose ){
		cFiles = 1;
	}
	/* 一度にドロップ可能なファイル数 */
	if( cFiles > m_pShareData->m_Common.m_sFile.m_nDropFileNumMax ){
		cFiles = m_pShareData->m_Common.m_sFile.m_nDropFileNumMax;
	}

	/* アクティブにする */	// 2009.08.20 ryoji 処理開始前に無条件でアクティブ化
	ActivateFrameWindow( GetHwnd() );

	for( i = 0; i < cFiles; i++ ) {
		//ファイルパス取得、解決。
		WCHAR		szFile[_MAX_PATH + 1];
		::DragQueryFile( hDrop, i, szFile, int(std::size(szFile)) );
		CSakuraEnvironment::ResolvePath(szFile);

		/* 指定ファイルが開かれているか調べる */
		if( CShareData::getInstance()->IsPathOpened( szFile, &hWndOwner ) ){
			::SendMessage( hWndOwner, MYWM_GETFILEINFO, 0, 0 );
			pfi = (EditInfo*)&m_pShareData->m_sWorkBuffer.m_EditInfo_MYWM_GETFILEINFO;
			/* アクティブにする */
			ActivateFrameWindow( hWndOwner );
			/* MRUリストへの登録 */
			CMRUFile cMRU;
			cMRU.Add( pfi );
		}
		else{
			/* 変更フラグがオフで、ファイルを読み込んでいない場合 */
			//	2005.06.24 Moca
			if( GetDocument()->IsAcceptLoad() ){
				/* ファイル読み込み */
				SLoadInfo sLoadInfo(szFile, CODE_AUTODETECT, false);
				GetDocument()->m_cDocFileOperation.FileLoad(&sLoadInfo);
			}
			else{
				/* ファイルをドロップしたときは閉じて開く */
				if( m_pShareData->m_Common.m_sFile.m_bDropFileAndClose ){
					/* ファイル読み込み */
					SLoadInfo sLoadInfo(szFile, CODE_AUTODETECT, false);
					GetDocument()->m_cDocFileOperation.FileCloseOpen(sLoadInfo);
				}
				else{
					/* 編集ウィンドウの上限チェック */
					if( m_pShareData->m_sNodes.m_nEditArrNum >= MAX_EDITWINDOWS ){	//最大値修正	//@@@ 2003.05.31 MIK
						::DragFinish( hDrop );
						OkMessage( nullptr, LS(STR_MAXWINDOW), MAX_EDITWINDOWS );
						return;
					}
					/* 新たな編集ウィンドウを起動 */
					SLoadInfo sLoadInfo;
					sLoadInfo.cFilePath = szFile;
					sLoadInfo.eCharCode = CODE_NONE;
					sLoadInfo.bViewMode = false;
					CControlTray::OpenNewEditor(
						G_AppInstance(),
						GetHwnd(),
						sLoadInfo
					);
				}
			}
		}
	}
	::DragFinish( hDrop );
	return;
}

/*! WM_TIMER 処理
	@date 2007.04.03 ryoji 新規
	@date 2008.04.19 ryoji IDT_FIRST_IDLE での MYWM_FIRST_IDLE ポスト処理を追加
	@date 2013.06.09 novice コントロールプロセスへの MYWM_FIRST_IDLE ポスト処理を追加
*/
LRESULT CEditWnd::OnTimer( WPARAM wParam, [[maybe_unused]] LPARAM lParam )
{
	// タイマー ID で処理を振り分ける
	switch( wParam )
	{
	case IDT_CURL_SYNTAX:
		::KillTimer(GetHwnd(), IDT_CURL_SYNTAX);
		RunCurlSyntaxCheck();
		break;
	case IDT_CSV_SELECTION_STATS:
		::KillTimer(GetHwnd(), IDT_CSV_SELECTION_STATS);
		UpdateCSVSelectionStatistics();
		break;
	case IDT_CSV_FONT_SYNC:
		::KillTimer(GetHwnd(), IDT_CSV_FONT_SYNC);
		UpdateCSVTableFont();
		break;
	case IDT_CSV_TABLE_SNAPSHOT:
		ContinueCSVTableSnapshot();
		break;
	case IDT_REALTIME_FILTER_SCAN:
		ContinueRealtimeFilterScan();
		break;
	case IDT_EDIT:
		OnEditTimer();
		break;
	case IDT_TOOLBAR:
		m_cToolbar.OnToolbarTimer();
		break;
	case IDT_CAPTION:
		OnCaptionTimer();
		break;
	case IDT_SYSMENU:
		OnSysMenuTimer();
		break;
	case IDT_FIRST_IDLE:
		m_cDlgFuncList.m_bEditWndReady = true;	// エディタ画面の準備完了
		CAppNodeGroupHandle(0).PostMessageToAllEditors( MYWM_FIRST_IDLE, ::GetCurrentProcessId(), 0, nullptr );	// プロセスの初回アイドリング通知	// 2008.04.19 ryoji
		::PostMessage( m_pShareData->m_sHandles.m_hwndTray, MYWM_FIRST_IDLE, (WPARAM)::GetCurrentProcessId(), (LPARAM)0 );
		::KillTimer( m_hWnd, wParam );
		break;
	default:
		return 1L;
	}

	return 0L;
}

/*! キャプション更新用タイマーの処理
	@date 2007.04.03 ryoji 新規
*/
void CEditWnd::OnCaptionTimer() const
{
	// 編集画面の切替（タブまとめ時）が終わっていたらタイマーを終了してタイトルバーを更新する
	// まだ切替中ならタイマー継続
	if( !m_pShareData->m_sFlags.m_bEditWndChanging ){
		::KillTimer( GetHwnd(), IDT_CAPTION );
		::SetWindowText( GetHwnd(), m_pszLastCaption );
	}
}

/*! システムメニュー表示用タイマーの処理
	@date 2007.04.03 ryoji パラメータ無しにした
	                       以前はコールバック関数でやっていたKillTimer()をここで行うようにした
*/
void CEditWnd::OnSysMenuTimer( void ) //by 鬼(2)
{
	::KillTimer( GetHwnd(), IDT_SYSMENU );	// 2007.04.03 ryoji

	if(m_IconClicked == icClicked)
	{
		ReleaseCapture();

		//システムメニュー表示
		// 2006.04.21 ryoji マルチモニタ対応の修正
		// 2007.05.13 ryoji 0x0313メッセージをポストする方式に変更（TrackPopupMenuだとメニュー項目の有効／無効状態が不正になる問題対策）
		RECT R;
		GetWindowRect(GetHwnd(), &R);
		POINT pt;
		pt.x = R.left + GetSystemMetrics(SM_CXFRAME);
		pt.y = R.top + GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYFRAME);
		GetMonitorWorkRect( pt, &R );
		::PostMessageAny(
			GetHwnd(),
			0x0313, //右クリックでシステムメニューを表示する際に送信するモノらしい
			0,
			MAKELPARAM( (pt.x > R.left)? pt.x: R.left, (pt.y < R.bottom)? pt.y: R.bottom )
		);
	}
	m_IconClicked = icNone;
}

//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更

/* 印刷プレビューモードのオン/オフ */
void CEditWnd::PrintPreviewModeONOFF( void )
{
	HMENU	hMenu;
	HWND	hwndToolBar;

	// 2006.06.17 ryoji Rebar があればそれをツールバー扱いする
	hwndToolBar = (nullptr != m_cToolbar.GetRebarHwnd())? m_cToolbar.GetRebarHwnd(): m_cToolbar.GetToolbarHwnd();

	/* 印刷プレビューモードか */
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	if( m_pPrintPreview ){
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
		/*	印刷プレビューモードを解除します。	*/
		m_pPrintPreview = nullptr;	//	NULLか否かで、プリントプレビューモードか判断するため。

		/*	通常モードに戻す	*/
		::ShowWindow( this->m_cSplitterWnd.GetHwnd(), SW_SHOW );
		::ShowWindow( hwndToolBar, SW_SHOW );	// 2006.06.17 ryoji
		::ShowWindow( m_cStatusBar.GetStatusHwnd(), SW_SHOW );
		::ShowWindow( m_cFuncKeyWnd.GetHwnd(), SW_SHOW );
		::ShowWindow( m_cTabWnd.GetHwnd(), SW_SHOW );	//@@@ 2003.06.25 MIK
		::ShowWindow( m_cDlgFuncList.GetHwnd(), SW_SHOW );	// 2010.06.25 ryoji
		if( m_cMiniMapView.GetHwnd() ){
			::ShowWindow( m_cMiniMapView.GetHwnd(), SW_SHOW );
		}

		// その他のモードレスダイアログも戻す	// 2010.06.25 ryoji
		::ShowWindow( m_cDlgFind.GetHwnd(), SW_SHOW );
		::ShowWindow( m_cDlgReplace.GetHwnd(), SW_SHOW );
		::ShowWindow( m_cDlgGrep.GetHwnd(), SW_SHOW );

		::SetFocus( GetHwnd() );

		// メニューを動的に作成するように変更
		//hMenu = ::LoadMenu( G_AppInstance(), MAKEINTRESOURCE( IDR_MENU1 ) );
		//::SetMenu( GetHwnd(), hMenu );
		//::DrawMenuBar( GetHwnd() );
		LayoutMainMenu();				// 2010/5/16 Uchi

//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
		::InvalidateRect( GetHwnd(), nullptr, TRUE );
	}else{
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
		/*	通常モードを隠す	*/
		hMenu = ::GetMenu( GetHwnd() );
		//	Jun. 18, 2001 genta Print Previewではメニューを削除
		::SetMenu( GetHwnd(), nullptr );
		::DestroyMenu( hMenu );
		::DrawMenuBar( GetHwnd() );

		::ShowWindow( this->m_cSplitterWnd.GetHwnd(), SW_HIDE );
		::ShowWindow( hwndToolBar, SW_HIDE );	// 2006.06.17 ryoji
		::ShowWindow( m_cStatusBar.GetStatusHwnd(), SW_HIDE );
		::ShowWindow( m_cFuncKeyWnd.GetHwnd(), SW_HIDE );
		::ShowWindow( m_cTabWnd.GetHwnd(), SW_HIDE );	//@@@ 2003.06.25 MIK
		::ShowWindow( m_cDlgFuncList.GetHwnd(), SW_HIDE );	// 2010.06.25 ryoji
		if( m_cMiniMapView.GetHwnd() ){
			::ShowWindow( m_cMiniMapView.GetHwnd(), SW_HIDE );
		}

		// その他のモードレスダイアログも隠す	// 2010.06.25 ryoji
		::ShowWindow( m_cDlgFind.GetHwnd(), SW_HIDE );
		::ShowWindow( m_cDlgReplace.GetHwnd(), SW_HIDE );
		::ShowWindow( m_cDlgGrep.GetHwnd(), SW_HIDE );

//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
		m_pPrintPreview = std::make_unique<CPrintPreview>(this);
		/* 現在の印刷設定 */
		m_pPrintPreview->SetPrintSetting(
			&m_pShareData->m_PrintSettingArr[
				GetDocument()->m_cDocType.GetDocumentAttribute().m_nCurrentPrintSetting]
		);

		//	プリンターの情報を取得。

		/* 現在のデフォルトプリンターの情報を取得 */
		BOOL bRes;
		bRes = m_pPrintPreview->GetDefaultPrinterInfo();
		if( !bRes ){
			TopInfoMessage( GetHwnd(), LS(STR_ERR_DLGEDITWND14) );
			return;
		}

		/* 印刷設定の反映 */
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
		m_pPrintPreview->OnChangePrintSetting();
		::InvalidateRect( GetHwnd(), nullptr, TRUE );
		::UpdateWindow( GetHwnd() /* m_pPrintPreview->GetPrintPreviewBarHANDLE() */);
	}
	return;
}

/* WM_SIZE 処理 */
LRESULT CEditWnd::OnSize( WPARAM wParam, LPARAM lParam )
{
	return OnSize2(wParam, lParam, true);
}

LRESULT CEditWnd::OnSize2( WPARAM wParam, LPARAM lParam, bool bUpdateStatus )
{
	HWND		hwndToolBar;
	int			cx;
	int			cy;
	int			nToolBarHeight;
	int			nStatusBarHeight;
	int			nFuncKeyWndHeight;
	int			nTabWndHeight;	//タブウインドウ	//@@@ 2003.05.31 MIK
	RECT		rc, rcClient;
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる
//	変数削除

	RECT		rcWin;

	cx = LOWORD( lParam );
	cy = HIWORD( lParam );

	/* ウィンドウサイズ継承 */
	if( wParam != SIZE_MINIMIZED ){						/* 最小化は継承しない */
		//	2004.05.13 Moca m_eSaveWindowSizeの解釈追加のため
		if( WINSIZEMODE_SAVE == m_pShareData->m_Common.m_sWindow.m_eSaveWindowSize ){		/* ウィンドウサイズ継承をするか */
			if( wParam == SIZE_MAXIMIZED ){					/* 最大化はサイズを記録しない */
				if( m_pShareData->m_Common.m_sWindow.m_nWinSizeType != (int)wParam ){
					m_pShareData->m_Common.m_sWindow.m_nWinSizeType = (int)wParam;
				}
			}else{
				// Aero Snapの縦方向最大化状態で終了して次回起動するときは元のサイズにする必要があるので、
				// GetWindowRect()ではなくGetWindowPlacement()で得たワークエリア座標をスクリーン座標に変換して記憶する	// 2009.09.02 ryoji
				WINDOWPLACEMENT wp;
				wp.length = sizeof(wp);
				::GetWindowPlacement( GetHwnd(), &wp );	// ワークエリア座標
				rcWin = wp.rcNormalPosition;
				RECT rcWork, rcMon;
				GetMonitorWorkRect( GetHwnd(), &rcWork, &rcMon );
				::OffsetRect(&rcWin, rcWork.left - rcMon.left, rcWork.top - rcMon.top);	// スクリーン座標に変換
				/* ウィンドウサイズに関するデータが変更されたか */
				if( m_pShareData->m_Common.m_sWindow.m_nWinSizeType != (int)wParam ||
					m_pShareData->m_Common.m_sWindow.m_nWinSizeCX != rcWin.right - rcWin.left ||
					m_pShareData->m_Common.m_sWindow.m_nWinSizeCY != rcWin.bottom - rcWin.top
				){
					m_pShareData->m_Common.m_sWindow.m_nWinSizeType = (int)wParam;
					m_pShareData->m_Common.m_sWindow.m_nWinSizeCX = rcWin.right - rcWin.left;
					m_pShareData->m_Common.m_sWindow.m_nWinSizeCY = rcWin.bottom - rcWin.top;
				}
			}
		}

		// 元に戻すときのサイズ種別を記憶	// 2007.06.20 ryoji
		EditNode *p = CAppNodeManager::getInstance()->GetEditNode( GetHwnd() );
		if( p != nullptr ){
			p->m_showCmdRestore = ::IsZoomed( p->GetHwnd() )? SW_SHOWMAXIMIZED: SW_SHOWNORMAL;
		}
	}

	m_nWinSizeType = (int)wParam;	/* サイズ変更のタイプ */

	// 2006.06.17 ryoji Rebar があればそれをツールバー扱いする
	hwndToolBar = (nullptr != m_cToolbar.GetRebarHwnd())? m_cToolbar.GetRebarHwnd(): m_cToolbar.GetToolbarHwnd();
	nToolBarHeight = 0;
	if( nullptr != hwndToolBar ){
		::SendMessage( hwndToolBar, WM_SIZE, wParam, lParam );
		::GetWindowRect( hwndToolBar, &rc );
		nToolBarHeight = rc.bottom - rc.top;
	}
	nFuncKeyWndHeight = 0;
	if( nullptr != m_cFuncKeyWnd.GetHwnd() ){
		::SendMessage( m_cFuncKeyWnd.GetHwnd(), WM_SIZE, wParam, lParam );
		::GetWindowRect( m_cFuncKeyWnd.GetHwnd(), &rc );
		nFuncKeyWndHeight = rc.bottom - rc.top;
	}
	//@@@ From Here 2003.05.31 MIK
	//@@@ To Here 2003.05.31 MIK
	bool bMiniMapSizeBox = true;
	if( wParam == SIZE_MAXIMIZED ){
		bMiniMapSizeBox = false;
	}
	nStatusBarHeight = 0;
	if( nullptr != m_cStatusBar.GetStatusHwnd() ){
		::SendMessage( m_cStatusBar.GetStatusHwnd(), WM_SIZE, wParam, lParam );
		::GetClientRect( m_cStatusBar.GetStatusHwnd(), &rc );
		//	May 12, 2000 genta
		//	2カラム目に改行コードの表示を挿入
		//	From Here
		// 2003.08.26 Moca CR0LF0廃止に従い、適当に調整
		// 2004-02-28 yasu 文字列を出力時の書式に合わせる
		// 幅を変えた場合にはCEditView::ShowCaretPosInfo()での表示方法を見直す必要あり．
		// ※pszLabel[3]: ステータスバー文字コード表示領域は大きめにとっておく
		const WCHAR* pszLabel[] = { L"", L"99999 行 9999 列", L"CRLF", L"AAAAAAAAAAAA", L"UTF-16 BOM付", L"REC", L"上書", L"9999 %" };	//Oct. 30, 2000 JEPRO 千万行も要らん	文字コード枠を広げる 2008/6/21	Uchi
		constexpr auto nStArrNum = std::size(pszLabel);
		int nStArr[std::size(pszLabel)] = {};
		//	To Here
		int			nAllWidth = rc.right - rc.left;
		int			nSbxWidth = ::GetSystemMetrics(SM_CXVSCROLL) + ::GetSystemMetrics(SM_CXEDGE); // サイズボックスの幅
		int			nBdrWidth = ::GetSystemMetrics(SM_CXSIZEFRAME) + ::GetSystemMetrics(SM_CXEDGE) * 2; // 境界の幅
		SIZE		sz;
		HDC			hdc;

		// 2004-02-28 yasu
		// 正確な幅を計算するために、表示フォントを取得してhdcに選択させる。
		hdc = ::GetDC( m_cStatusBar.GetStatusHwnd() );
		HFONT hFont = (HFONT)::SendMessage(m_cStatusBar.GetStatusHwnd(), WM_GETFONT, 0, 0);
		if (hFont != nullptr)
		{
			hFont = (HFONT)::SelectObject(hdc, hFont);
		}
		nStArr[nStArrNum - 1] = nAllWidth;
		if( wParam != SIZE_MAXIMIZED ){
			nStArr[nStArrNum - 1] -= nSbxWidth;
		}
		for (int i = nStArrNum - 1; i > 0; --i) {
			::GetTextExtentPoint32W(hdc, PSZ_ARGS(pszLabel[i]), &sz);
			nStArr[i - 1] = nStArr[i] - ( sz.cx + nBdrWidth );
		}

		//	Nov. 8, 2003 genta
		//	初期状態ではすべての部分が「枠あり」だが，メッセージエリアは枠を描画しないようにしている
		//	ため，初期化時の枠が変な風に残ってしまう．初期状態で枠を描画させなくするため，
		//	最初に「枠無し」状態を設定した後でバーの分割を行う．
		if( bUpdateStatus ){
			m_cStatusBar.SetStatusText(0, SBT_NOBORDERS, L"");
		}

		ApiWrap::StatusBar_SetParts( m_cStatusBar.GetStatusHwnd(), nStArrNum, nStArr );
		if (hFont != nullptr)
		{
			::SelectObject(hdc, hFont);
		}
		::ReleaseDC( m_cStatusBar.GetStatusHwnd(), hdc );

		::UpdateWindow( m_cStatusBar.GetStatusHwnd() );	// 2006.06.17 ryoji 即時描画でちらつきを減らす
		::GetWindowRect( m_cStatusBar.GetStatusHwnd(), &rc );
		nStatusBarHeight = rc.bottom - rc.top;
		bMiniMapSizeBox = false;
	}
	::GetClientRect( GetHwnd(), &rcClient );

	//@@@ From 2003.05.31 MIK
	//タブウインドウ追加に伴い，ファンクションキー表示位置も調整

	//タブウインドウ
	int nTabHeightBottom = 0;
	nTabWndHeight = 0;
	if( m_cTabWnd.GetHwnd() )
	{
		// タブ多段はSizeBox/ウィンドウ幅で高さが変わる可能性がある
		ETabPosition tabPosition = m_pShareData->m_Common.m_sTabBar.m_eTabPosition;
		bool bHidden = false;
		if( tabPosition == TabPosition_Top ){
			// 上から下に移動するとゴミが表示されるので一度非表示にする
			if( m_cTabWnd.m_eTabPosition != TabPosition_None && m_cTabWnd.m_eTabPosition != TabPosition_Top ){
				bHidden = true;
				::ShowWindow( m_cTabWnd.GetHwnd(), SW_HIDE );
			}
			m_cTabWnd.SizeBox_ONOFF( false );
			::GetWindowRect( m_cTabWnd.GetHwnd(), &rc );
			nTabWndHeight = rc.bottom - rc.top;
			if( m_pShareData->m_Common.m_sWindow.m_nFUNCKEYWND_Place == 0 ){
				::MoveWindow( m_cTabWnd.GetHwnd(), 0, nToolBarHeight + nFuncKeyWndHeight, cx, nTabWndHeight, TRUE );
			}else{
				::MoveWindow( m_cTabWnd.GetHwnd(), 0, nToolBarHeight, cx, nTabWndHeight, TRUE );
			}
			m_cTabWnd.OnSize();
			::GetWindowRect( m_cTabWnd.GetHwnd(), &rc );
			if( nTabWndHeight != rc.bottom - rc.top ){
				nTabWndHeight = rc.bottom - rc.top;
				if( m_pShareData->m_Common.m_sWindow.m_nFUNCKEYWND_Place == 0 ){
					::MoveWindow( m_cTabWnd.GetHwnd(), 0, nToolBarHeight + nFuncKeyWndHeight, cx, nTabWndHeight, TRUE );
				}else{
					::MoveWindow( m_cTabWnd.GetHwnd(), 0, nToolBarHeight, cx, nTabWndHeight, TRUE );
				}
			}
		}else if( tabPosition == TabPosition_Bottom ){
			// 上から下に移動するとゴミが表示されるので一度非表示にする
			if( m_cTabWnd.m_eTabPosition != TabPosition_None && m_cTabWnd.m_eTabPosition != TabPosition_Bottom ){
				bHidden = true;
				ShowWindow( m_cTabWnd.GetHwnd(), SW_HIDE );
			}
			bool	bSizeBox = true;
			if( nullptr != m_cStatusBar.GetStatusHwnd() ){
				bSizeBox = false;
			}
			if (1 == m_pShareData->m_Common.m_sWindow.m_nFUNCKEYWND_Place &&
				m_cFuncKeyWnd.GetHwnd()) {
					bSizeBox = false;
			}
			if( wParam == SIZE_MAXIMIZED ){
				bSizeBox = false;
			}
			m_cTabWnd.SizeBox_ONOFF( bSizeBox );
			::GetWindowRect( m_cTabWnd.GetHwnd(), &rc );
			nTabWndHeight = rc.bottom - rc.top;
			::MoveWindow( m_cTabWnd.GetHwnd(), 0,
				cy - nFuncKeyWndHeight - nStatusBarHeight - nTabWndHeight, cx, nTabWndHeight, TRUE );
			m_cTabWnd.OnSize();
			::GetWindowRect( m_cTabWnd.GetHwnd(), &rc );
			if( nTabWndHeight != rc.bottom - rc.top ){
				nTabWndHeight = rc.bottom - rc.top;
				::MoveWindow( m_cTabWnd.GetHwnd(), 0,
					cy - nFuncKeyWndHeight - nStatusBarHeight - nTabWndHeight, cx, nTabWndHeight, TRUE );
			}
			nTabHeightBottom = rc.bottom - rc.top;
			nTabWndHeight = 0;
			bMiniMapSizeBox = false;
		}
		if( bHidden ){
			::ShowWindow( m_cTabWnd.GetHwnd(), SW_SHOW );
		}
		m_cTabWnd.m_eTabPosition = tabPosition;
	}

	//	2005.04.23 genta ファンクションキー非表示の時は移動しない
	if( m_cFuncKeyWnd.GetHwnd() != nullptr ){
		if( m_pShareData->m_Common.m_sWindow.m_nFUNCKEYWND_Place == 0 )
		{	/* ファンクションキー表示位置／0:上 1:下 */
			::MoveWindow(
				m_cFuncKeyWnd.GetHwnd(),
				0,
				nToolBarHeight,
				cx,
				nFuncKeyWndHeight, TRUE );
		}
		else if( m_pShareData->m_Common.m_sWindow.m_nFUNCKEYWND_Place == 1 )
		{	/* ファンクションキー表示位置／0:上 1:下 */
			::MoveWindow(
				m_cFuncKeyWnd.GetHwnd(),
				0,
				cy - nFuncKeyWndHeight - nStatusBarHeight,
				cx,
				nFuncKeyWndHeight, TRUE
			);

			bool	bSizeBox = true;
			if( nullptr != m_cStatusBar.GetStatusHwnd() ){
				bSizeBox = false;
			}
			if( wParam == SIZE_MAXIMIZED ){
				bSizeBox = false;
			}
			m_cFuncKeyWnd.SizeBox_ONOFF( bSizeBox );
			bMiniMapSizeBox = false;
		}
		::UpdateWindow( m_cFuncKeyWnd.GetHwnd() );	// 2006.06.17 ryoji 即時描画でちらつきを減らす
	}

	int nFuncListWidth = 0;
	int nFuncListHeight = 0;
	if( m_cDlgFuncList.GetHwnd() && m_cDlgFuncList.IsDocking() )
	{
		::SendMessageAny( m_cDlgFuncList.GetHwnd(), WM_SIZE, wParam, lParam );
		::GetWindowRect( m_cDlgFuncList.GetHwnd(), &rc );
		nFuncListWidth = rc.right - rc.left;
		nFuncListHeight = rc.bottom - rc.top;
	}

	EDockSide eDockSideFL = m_cDlgFuncList.GetDockSide();
	int nTop = nToolBarHeight + nTabWndHeight;
	if( m_pShareData->m_Common.m_sWindow.m_nFUNCKEYWND_Place == 0)
		nTop += nFuncKeyWndHeight;
	int nHeight = cy - nToolBarHeight - nFuncKeyWndHeight - nTabWndHeight - nTabHeightBottom - nStatusBarHeight;
	if (m_hwndCurlSyntaxErrorList && m_bCurlSyntaxErrorListVisible) {
		const int panelHeight = std::min<int>(static_cast<int>(DpiScaleY(m_nCurlSyntaxErrorListHeight)), std::max<int>(0, nHeight / 2));
		const int summaryHeight = std::min<int>(static_cast<int>(DpiScaleY(22)), panelHeight);
		const int panelTop = nTop + nHeight - panelHeight;
		if (m_hwndCurlSyntaxErrorSummary) {
			::MoveWindow(m_hwndCurlSyntaxErrorSummary, 0, panelTop, cx, summaryHeight, TRUE);
		}
		::MoveWindow(m_hwndCurlSyntaxErrorList, 0, panelTop + summaryHeight, cx,
			std::max(0, panelHeight - summaryHeight), TRUE);
		nHeight -= panelHeight;
	}
	if( m_cDlgFuncList.GetHwnd() && m_cDlgFuncList.IsDocking() )
	{
		::MoveWindow(
			m_cDlgFuncList.GetHwnd(),
			(eDockSideFL == DOCKSIDE_RIGHT)? cx - nFuncListWidth: 0,
			(eDockSideFL == DOCKSIDE_BOTTOM)? nTop + nHeight - nFuncListHeight: nTop,
			(eDockSideFL == DOCKSIDE_LEFT || eDockSideFL == DOCKSIDE_RIGHT)? nFuncListWidth: cx,
			(eDockSideFL == DOCKSIDE_TOP || eDockSideFL == DOCKSIDE_BOTTOM)? nFuncListHeight: nHeight,
			TRUE
		);
		if( eDockSideFL == DOCKSIDE_RIGHT || eDockSideFL == DOCKSIDE_BOTTOM ){
			bMiniMapSizeBox = false;
		}
	}

	// ミニマップ
	int nMiniMapWidth = 0;
	if( m_cMiniMapView.GetHwnd() ){
		nMiniMapWidth = ::DpiScaleX(GetDllShareData().m_Common.m_sWindow.m_nMiniMapWidth);
		::MoveWindow( m_cMiniMapView.GetHwnd(),
			(eDockSideFL == DOCKSIDE_RIGHT)? cx - nFuncListWidth - nMiniMapWidth: cx - nMiniMapWidth,
			(eDockSideFL == DOCKSIDE_TOP)? nTop + nFuncListHeight: nTop,
			nMiniMapWidth,
			(eDockSideFL == DOCKSIDE_TOP || eDockSideFL == DOCKSIDE_BOTTOM)? nHeight - nFuncListHeight: nHeight,
			TRUE
		);
		m_cMiniMapView.SplitBoxOnOff( FALSE, FALSE, bMiniMapSizeBox );
	}

	::MoveWindow(
		m_cSplitterWnd.GetHwnd(),
		(eDockSideFL == DOCKSIDE_LEFT)? nFuncListWidth: 0,
		(eDockSideFL == DOCKSIDE_TOP)? nTop + nFuncListHeight: nTop,	//@@@ 2003.05.31 MIK
		((eDockSideFL == DOCKSIDE_LEFT || eDockSideFL == DOCKSIDE_RIGHT)? cx - nFuncListWidth: cx) - nMiniMapWidth,
		(eDockSideFL == DOCKSIDE_TOP || eDockSideFL == DOCKSIDE_BOTTOM)? nHeight - nFuncListHeight: nHeight,	//@@@ 2003.05.31 MIK
		TRUE
	);
	UpdateCSVTableLayout();
	UpdateRealtimeFilterLayout();
	//@@@ To 2003.05.31 MIK

	/* 印刷プレビューモードか */
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	if( !m_pPrintPreview ){
		return 0L;
	}
	return m_pPrintPreview->OnSize(wParam, lParam);
}

/* WM_PAINT 描画処理 */
LRESULT CEditWnd::OnPaint(
	HWND			hwnd,	// handle of window
	UINT			uMsg,	// message identifier
	WPARAM			wParam,	// first message parameter
	LPARAM			lParam 	// second message parameter
)
{
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	/* 印刷プレビューモードか */
	if( !m_pPrintPreview ){
		PAINTSTRUCT		ps;
		::BeginPaint( hwnd, &ps );
		::EndPaint( hwnd, &ps );
		return 0L;
	}
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	return m_pPrintPreview->OnPaint(hwnd, uMsg, wParam, lParam);
}

/* 印刷プレビュー 垂直スクロールバーメッセージ処理 WM_VSCROLL */
LRESULT CEditWnd::OnVScroll( WPARAM wParam, LPARAM lParam )
{
	/* 印刷プレビューモードか */
	if( !m_pPrintPreview ){
		return 0;
	}
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	return m_pPrintPreview->OnVScroll(wParam, lParam);
}

/* 印刷プレビュー 水平スクロールバーメッセージ処理 */
LRESULT CEditWnd::OnHScroll( WPARAM wParam, LPARAM lParam )
{
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	/* 印刷プレビューモードか */
	if( !m_pPrintPreview ){
		return 0;
	}
	return m_pPrintPreview->OnHScroll( wParam, lParam );
}

LRESULT CEditWnd::OnLButtonDown( [[maybe_unused]] WPARAM wParam, LPARAM lParam )
{
	//by 鬼(2) キャプチャして押されたら非クライアントでもこっちに来る
	if(m_IconClicked != icNone)
		return 0;

	m_ptDragPosOrg.x = LOWORD(lParam);	// horizontal position of cursor
	m_ptDragPosOrg.y = HIWORD(lParam);	// vertical position of cursor
	m_bDragMode      = true;
	SetCapture( GetHwnd() );

	return 0;
}

LRESULT CEditWnd::OnLButtonUp( [[maybe_unused]] WPARAM wParam, [[maybe_unused]] LPARAM lParam )
{
	//by 鬼 2002/04/18
	if(m_IconClicked != icNone)
	{
		if(m_IconClicked == icDown)
		{
			m_IconClicked = icClicked;
			//by 鬼(2) タイマー(IDは適当です)
			SetTimer(GetHwnd(), IDT_SYSMENU, GetDoubleClickTime(), nullptr);
		}
		return 0;
	}

	m_bDragMode = false;
//	MYTRACE( L"m_bDragMode = FALSE (OnLButtonUp)\n");
	ReleaseCapture();
	::InvalidateRect( GetHwnd(), nullptr, TRUE );
	return 0;
}

/*!	WM_MOUSEMOVE処理
	@date 2008.05.05 novice メモリリーク修正
*/
LRESULT CEditWnd::OnMouseMove( WPARAM wParam, LPARAM lParam )
{
	//by 鬼
	if(m_IconClicked != icNone)
	{
		//by 鬼(2) 一回押された時だけ
		if(m_IconClicked == icDown)
		{
			POINT pt{};
			::GetCursorPos(&pt); //スクリーン座標

			if (HTSYSMENU == ::SendMessageW(GetHwnd(), WM_NCHITTEST, 0, pt.x | (pt.y << 16))) return 0L;

			::ReleaseCapture();

			m_IconClicked = icNone;

			if (cxx::com_pointer<IDataObject> pDataObject; SUCCEEDED(GetDocument()->GetDataObject(&pDataObject))) {
				CDropSource drop(true);

				//移動禁止なので、戻り値を見ない
				drop.DoDragDrop(pDataObject, DROPEFFECT_COPY | DROPEFFECT_LINK);
			}
		}
		return 0;
	}

//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	if (!m_pPrintPreview){
		return 0;
	}
	else {
		return m_pPrintPreview->OnMouseMove( wParam, lParam );
	}
}

LRESULT CEditWnd::OnMouseWheel( WPARAM wParam, LPARAM lParam )
{
	if( m_pPrintPreview ){
		return m_pPrintPreview->OnMouseWheel( wParam, lParam );
	}
	return Views_DispatchEvent( GetHwnd(), WM_MOUSEWHEEL, wParam, lParam );
}

/** マウスホイール処理

	@date 2007.10.16 ryoji OnMouseWheel()から処理抜き出し
*/
BOOL CEditWnd::DoMouseWheel( WPARAM wParam, LPARAM lParam )
{
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	/* 印刷プレビューモードか */
	if( !m_pPrintPreview ){
		// 2006.03.26 ryoji by assitance with John タブ上ならウィンドウ切り替え
		if( m_pShareData->m_Common.m_sTabBar.m_bChgWndByWheel && nullptr != m_cTabWnd.m_hwndTab )
		{
			POINT pt;
			pt.x = (short)LOWORD( lParam );
			pt.y = (short)HIWORD( lParam );
			int nDelta = (short)HIWORD( wParam );
			HWND hwnd = ::WindowFromPoint( pt );
			if( (hwnd == m_cTabWnd.m_hwndTab || hwnd == m_cTabWnd.GetHwnd()) )
			{
				// 現在開いている編集窓のリストを得る
				EditNode* pEditNodeArr;
				int nRowNum = CAppNodeManager::getInstance()->GetOpenedWindowArr( &pEditNodeArr, TRUE );
				if(  nRowNum > 0 )
				{
					// 自分のウィンドウを調べる
					int i, j;
					int nGroup = 0;
					for( i = 0; i < nRowNum; ++i )
					{
						if( GetHwnd() == pEditNodeArr[i].GetHwnd() )
						{
							nGroup = pEditNodeArr[i].m_nGroup;
							break;
						}
					}
					if( i < nRowNum )
					{
						if( nDelta < 0 )
						{
							// 次のウィンドウ
							for( j = i + 1; j < nRowNum; ++j )
							{
								if( nGroup == pEditNodeArr[j].m_nGroup )
									break;
							}
							if( j >= nRowNum )
							{
								for( j = 0; j < i; ++j )
								{
									if( nGroup == pEditNodeArr[j].m_nGroup )
										break;
								}
							}
						}
						else
						{
							// 前のウィンドウ
							for( j = i - 1; j >= 0; --j )
							{
								if( nGroup == pEditNodeArr[j].m_nGroup )
									break;
							}
							if( j < 0 )
							{
								for( j = nRowNum - 1; j > i; --j )
								{
									if( nGroup == pEditNodeArr[j].m_nGroup )
										break;
								}
							}
						}

						/* 次の（or 前の）ウィンドウをアクティブにする */
						if( i != j )
							ActivateFrameWindow( pEditNodeArr[j].GetHwnd() );
					}

					delete []pEditNodeArr;
				}
				return TRUE;	// 処理した
			}
		}
		return FALSE;	// 処理しなかった
	}
	return FALSE;	// 処理しなかった
}

/* 印刷ページ設定
	印刷プレビュー時にも、そうでないときでも呼ばれる可能性がある。
*/
BOOL CEditWnd::OnPrintPageSetting( void )
{
	/* 印刷設定（CANCEL押したときに破棄するための領域） */
	CDlgPrintSetting	cDlgPrintSetting;
	BOOL				bRes;
	int					nCurrentPrintSetting;
	int					nLineNumberColumns;

	nCurrentPrintSetting = GetDocument()->m_cDocType.GetDocumentAttribute().m_nCurrentPrintSetting;
	if( m_pPrintPreview ){
		nLineNumberColumns = GetActiveView().GetTextArea().DetectWidthOfLineNumberArea_calculate(m_pPrintPreview->m_pLayoutMgr_Print); // 印刷プレビュー時は文書の桁数 2013.5.10 aroka
	}else{
		nLineNumberColumns = 3; // ファイルメニューからの設定時は最小値 2013.5.10 aroka
	}

	bRes = cDlgPrintSetting.DoModal(
		G_AppInstance(),
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
		GetHwnd(),
		&nCurrentPrintSetting, /* 現在選択している印刷設定 */
		m_pShareData->m_PrintSettingArr, // 現在の設定はダイアログ側で保持する 2013.5.1 aroka
		nLineNumberColumns // 行番号表示用に桁数を渡す 2013.5.10 aroka
	);

	if( FALSE != bRes ){
		bool bChangePrintSettingNo = false;
		/* 現在選択されているページ設定の番号が変更されたか */
		if( GetDocument()->m_cDocType.GetDocumentAttribute().m_nCurrentPrintSetting != nCurrentPrintSetting )
		{
			/* 変更フラグ(タイプ別設定) */
			STypeConfig* type = new STypeConfig();
			CDocTypeManager().GetTypeConfig( GetDocument()->m_cDocType.GetDocumentType(), *type );
			type->m_nCurrentPrintSetting = nCurrentPrintSetting;
			CDocTypeManager().SetTypeConfig( GetDocument()->m_cDocType.GetDocumentType(), *type );
			delete type;
			GetDocument()->m_cDocType.GetDocumentAttributeWrite().m_nCurrentPrintSetting = nCurrentPrintSetting; // 今の設定にも反映
			CAppNodeGroupHandle(0).SendMessageToAllEditors(
				MYWM_CHANGESETTING,
				(WPARAM)GetDocument()->m_cDocType.GetDocumentType().GetIndex(),
				(LPARAM)PM_CHANGESETTING_TYPE,
				CEditWnd::getInstance()->GetHwnd()
			);
			bChangePrintSettingNo = true;
		}

//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
		//	印刷プレビュー時のみ。
		if ( m_pPrintPreview ){
			/* 現在の印刷設定 */
			// 2013.08.27 印刷設定番号が変更された時に対応できていなかった
			if( bChangePrintSettingNo ){
				m_pPrintPreview->SetPrintSetting( &m_pShareData->m_PrintSettingArr[GetDocument()->m_cDocType.GetDocumentAttribute().m_nCurrentPrintSetting] );
			}

			/* 印刷プレビュー スクロールバー初期化 */
			//m_pPrintPreview->InitPreviewScrollBar();

			/* 印刷設定の反映 */
			// m_pPrintPreview->OnChangePrintSetting( );

			//::InvalidateRect( GetHwnd(), NULL, TRUE );
		}
		CAppNodeGroupHandle(0).SendMessageToAllEditors(
			MYWM_CHANGESETTING,
			(WPARAM)0,
			(LPARAM)PM_PRINTSETTING,
			CEditWnd::getInstance()->GetHwnd()
		);
	}
//@@@ 2002.01.14 YAZAKI 印刷プレビューをCPrintPreviewに独立させたことによる変更
	::UpdateWindow( GetHwnd() /* m_pPrintPreview->GetPrintPreviewBarHANDLE() */);
	return bRes;
}

///////////////////////////// by 鬼

LRESULT CEditWnd::OnNcLButtonDown(WPARAM wp, LPARAM lp)
{
	LRESULT Result;
	if(wp == HTSYSMENU)
	{
		SetCapture(GetHwnd());
		m_IconClicked = icDown;
		Result = 0;
	}
	else
		Result = DefWindowProc(GetHwnd(), WM_NCLBUTTONDOWN, wp, lp);

	return Result;
}

LRESULT CEditWnd::OnNcLButtonUp(WPARAM wp, LPARAM lp)
{
	LRESULT Result;
	if(m_IconClicked != icNone)
	{
		//念のため
		ReleaseCapture();
		m_IconClicked = icNone;
		Result = 0;
	}
	else if(wp == HTSYSMENU)
		Result = 0;
	else{
		//	2004.05.23 Moca メッセージミス修正
		//	フレームのダブルクリック時後にウィンドウサイズ
		//	変更モードなっていた
		Result = DefWindowProc(GetHwnd(), WM_NCLBUTTONUP, wp, lp);
	}

	return Result;
}

LRESULT CEditWnd::OnLButtonDblClk(WPARAM wp, LPARAM lp) //by 鬼(2)
{
	LRESULT Result;
	if(m_IconClicked != icNone)
	{
		ReleaseCapture();
		m_IconClicked = icDoubleClicked;

		SendMessage(GetHwnd(), WM_SYSCOMMAND, SC_CLOSE, 0);

		Result = 0;
	}
	else {
		//	2004.05.23 Moca メッセージミス修正
		Result = DefWindowProc(GetHwnd(), WM_LBUTTONDBLCLK, wp, lp);
	}

	return Result;
}

/*! ドロップダウンメニュー(開く) */	//@@@ 2002.06.15 MIK
int	CEditWnd::CreateFileDropDownMenu( HWND hwnd )
{
	int			nId;
	HMENU		hMenu;
	HMENU		hMenuPopUp;
	POINT		po;
	RECT		rc;
	int			nIndex;

	// メニュー表示位置を決める	// 2007.03.25 ryoji
	// ※ TBN_DROPDOWN 時の NMTOOLBAR::iItem や NMTOOLBAR::rcButton にはドロップダウンメニュー(開く)ボタンが
	//    複数あるときはどれを押した時も１個目のボタン情報が入るようなのでマウス位置からボタン位置を求める
	::GetCursorPos( &po );
	::ScreenToClient( hwnd, &po );
	nIndex = ApiWrap::Toolbar_Hittest( hwnd, &po );
	if( nIndex < 0 ){
		return 0;
	}
	ApiWrap::Toolbar_GetItemRect( hwnd, nIndex, &rc );
	po.x = rc.left;
	po.y = rc.bottom;
	::ClientToScreen( hwnd, &po );
	GetMonitorWorkRect( po, &rc );
	if( po.x < rc.left )
		po.x = rc.left;
	if( po.y < rc.top )
		po.y = rc.top;

	m_cMenuDrawer.ResetContents();

	/* 空メニューを作る */
	hMenu = ::CreatePopupMenu();

	/* MRUリストのファイルのリストをメニューにする */
	const CMRUFile cMRU;
	hMenu = cMRU.CreateMenu( hMenu, &m_cMenuDrawer );
	if( cMRU.MenuLength() > 0 )
	{
		m_cMenuDrawer.MyAppendMenuSep( hMenu, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr, FALSE );
	}

	/* 最近使ったフォルダーのメニューを作成 */
	const CMRUFolder cMRUFolder;
	hMenuPopUp = cMRUFolder.CreateMenu( &m_cMenuDrawer );
	if ( cMRUFolder.MenuLength() > 0 )
	{
		//	アクティブ
		m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING | MF_POPUP, (UINT_PTR)hMenuPopUp, LS(F_FOLDER_USED_RECENTLY), L"" );
	}
	else
	{
		//	非アクティブ
		m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING | MF_POPUP | MF_GRAYED, (UINT_PTR)hMenuPopUp, LS(F_FOLDER_USED_RECENTLY), L"" );
	}

	m_cMenuDrawer.MyAppendMenuSep( hMenu, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr, FALSE );

	/* 履歴の管理のメニューを作成 */
	m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, F_FAVORITE, L"", L"M", FALSE );
	m_cMenuDrawer.MyAppendMenuSep( hMenu, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr, FALSE );

	m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, F_FILENEW, L"", L"N", FALSE );
	m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, F_FILENEW_NEWWINDOW, L"", L"M", FALSE );
	m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, F_FILEOPEN, L"", L"O", FALSE );

	nId = ::TrackPopupMenu(
		hMenu,
		TPM_TOPALIGN
		| TPM_LEFTALIGN
		| TPM_RETURNCMD
		| TPM_LEFTBUTTON
		,
		po.x,
		po.y,
		0,
		GetHwnd(),	// 2009.02.03 ryoji アクセスキー有効化のため hwnd -> GetHwnd() に変更
		nullptr
	);

	::DestroyMenu( hMenu );

	return nId;
}

/*!
	@brief ウィンドウのアイコン設定

	指定されたアイコンをウィンドウに設定する．
	以前のアイコンは破棄する．

	@param hIcon [in] 設定するアイコン
	@param flag [in] アイコン種別．ICON_BIGまたはICON_SMALL.
	@author genta
	@date 2002.09.10
*/
void CEditWnd::SetWindowIcon(HICON hIcon, int flag) const
{
	if (const auto hOld = (HICON)::SendMessageW(GetHwnd(), WM_SETICON, flag, LPARAM(hIcon));
		hOld != nullptr ){
		::DestroyIcon( hOld );
	}
}

/*!
	標準アイコンの取得

	@param hIconBig   [out] 大きいアイコンのハンドル
	@param hIconSmall [out] 小さいアイコンのハンドル

	@author genta
	@date 2002.09.10
	@date 2002.12.02 genta 新設した共通関数を使うように
*/
void CEditWnd::GetDefaultIcon( HICON* hIconBig, HICON* hIconSmall ) const
{
	*hIconBig   = GetAppIcon( G_AppInstance(), ICON_DEFAULT_APP, FN_APP_ICON, false );
	*hIconSmall = GetAppIcon( G_AppInstance(), ICON_DEFAULT_APP, FN_APP_ICON, true );
}

/*!
	アイコンの取得

	指定されたファイル名に対応するアイコン(大・小)を取得して返す．

	@param szFile     [in] ファイル名
	@param hIconBig   [out] 大きいアイコンのハンドル
	@param hIconSmall [out] 小さいアイコンのハンドル

	@retval true 関連づけられたアイコンが見つかった
	@retval false 関連づけられたアイコンが見つからなかった

	@author genta
	@date 2002.09.10
*/
bool CEditWnd::GetRelatedIcon(const WCHAR* szFile, HICON* hIconBig, HICON* hIconSmall) const
{
	if( nullptr != szFile && szFile[0] != L'\0' ){
		WCHAR szExt[_MAX_EXT];
		WCHAR FileType[1024];

		// (.で始まる)拡張子の取得
		_wsplitpath_s( szFile, nullptr, 0, nullptr, 0, nullptr, 0, szExt, std::size(szExt) );

		if( ReadRegistry(HKEY_CLASSES_ROOT, szExt, nullptr, FileType, int(std::size(FileType)) - 13)){
			wcscat( FileType, L"\\DefaultIcon" );
			if( ReadRegistry(HKEY_CLASSES_ROOT, FileType, nullptr, nullptr, 0)){
				// 関連づけられたアイコンを取得する
				SHFILEINFO shfi;
				SHGetFileInfo( szFile, 0, &shfi, sizeof(shfi), SHGFI_ICON | SHGFI_LARGEICON );
				*hIconBig = shfi.hIcon;
				SHGetFileInfo( szFile, 0, &shfi, sizeof(shfi), SHGFI_ICON | SHGFI_SMALLICON );
				*hIconSmall = shfi.hIcon;
				return true;
			}
		}
	}

	//	標準のアイコンを返す
	GetDefaultIcon( hIconBig, hIconSmall );
	return false;
}

/*
	@brief メニューバー表示用フォントの初期化

	メニューバー表示用フォントの初期化を行う．

	@date 2002.12.04 CEditViewのコンストラクタから移動
*/
void CEditWnd::InitMenubarMessageFont(void)
{
	TEXTMETRIC	tm;
	LOGFONT		lf;

	/* LOGFONTの初期化 */
	memset_raw( &lf, 0, sizeof( lf ) );
	lf.lfHeight			= DpiPointsToPixels(-9);	// 2009.10.01 ryoji 高DPI対応（ポイント数から算出）
	lf.lfWidth			= 0;
	lf.lfEscapement		= 0;
	lf.lfOrientation	= 0;
	lf.lfWeight			= 400;
	lf.lfItalic			= 0x0;
	lf.lfUnderline		= 0x0;
	lf.lfStrikeOut		= 0x0;
	lf.lfCharSet		= 0x80;
	lf.lfOutPrecision	= 0x3;
	lf.lfClipPrecision	= 0x2;
	lf.lfQuality		= 0x1;
	lf.lfPitchAndFamily	= 0x31;
	wcscpy( lf.lfFaceName, L"ＭＳ ゴシック" );
	m_hFontCaretPosInfo = ::CreateFontIndirect( &lf );

	MemDcHolder hdc = ::CreateCompatibleDC(nullptr);
	SelectionHolder hFontOld{ hdc };
	hFontOld = ::SelectObject( hdc, m_hFontCaretPosInfo );
	::GetTextMetrics( hdc, &tm );
	m_nCaretPosInfoCharWidth = tm.tmAveCharWidth;
	m_nCaretPosInfoCharHeight = tm.tmHeight;
}

/*
	@brief メニューバーにメッセージを表示する

	事前にメニューバー表示用フォントが初期化されていなくてはならない．
	指定できる文字数は最大30文字．それ以上の場合はうち切って表示する．

	@author genta
	@date 2002.12.04
*/
void CEditWnd::PrintMenubarMessage( const WCHAR* msg )
{
	const auto hWnd = GetHwnd();

	if( nullptr == ::GetMenu( GetHwnd() ) )	// 2007.03.08 ryoji 追加
		return;

	POINT	po,poFrame;
	RECT	rc,rcFrame;
	int		nStrLen;

	// msg == NULL のときは以前の m_pszMenubarMessage で再描画
	if( msg ){
		auto len = int(wcslen(msg));
		wcsncpy( m_pszMenubarMessage, msg, MENUBAR_MESSAGE_MAX_LEN );
		if( len < MENUBAR_MESSAGE_MAX_LEN ){
			wmemset( m_pszMenubarMessage + len, L' ', MENUBAR_MESSAGE_MAX_LEN - len );	//  null終端は不要
		}
	}

	WindowDcHolder hdc{ hWnd };
	hdc = ::GetWindowDC(hWnd);
	SelectionHolder hFontOld{ hdc };
	poFrame.x = 0;
	poFrame.y = 0;
	::ClientToScreen( GetHwnd(), &poFrame );
	::GetWindowRect( GetHwnd(), &rcFrame );
	po.x = rcFrame.right - rcFrame.left;
	po.y = poFrame.y - rcFrame.top;
	hFontOld = ::SelectObject( hdc, m_hFontCaretPosInfo );
	nStrLen = MENUBAR_MESSAGE_MAX_LEN;
	rc.left = po.x - nStrLen * m_nCaretPosInfoCharWidth - ( ::GetSystemMetrics( SM_CXSIZEFRAME ) + 2 );
	rc.right = rc.left + nStrLen * m_nCaretPosInfoCharWidth + 2;
	rc.top = po.y - m_nCaretPosInfoCharHeight - 2;
	rc.bottom = rc.top + m_nCaretPosInfoCharHeight;
	::SetTextColor( hdc, DarkMode::getTextColor() );
	::SetBkColor( hdc, DarkMode::getDlgBackgroundColor());
	{
		const WCHAR* pchText = m_pszMenubarMessage;
		const ULONG cchText = nStrLen;
		const INT nMaxExtent = rc.right - rc.left;
		const DWORD dwFlags = ::GetFontLanguageInfo(hdc);
		INT vDx[MENUBAR_MESSAGE_MAX_LEN] = { 0 };
		WCHAR vGlyphs[(MENUBAR_MESSAGE_MAX_LEN * 3 / 2) + 16]; // エラーグリフの増分を加味した領域を確保

		GCP_RESULTS results = { sizeof(GCP_RESULTS) };
		results.lpDx = vDx;
		results.lpGlyphs = vGlyphs;
		results.nGlyphs = int(std::size(vGlyphs));
		results.nMaxFit = cchText;
		auto placement = ::GetCharacterPlacement(hdc, pchText, cchText, nMaxExtent, &results, dwFlags);

		if (placement != 0) {
			::ExtTextOut(hdc, rc.left, rc.top, ETO_CLIPPED | ETO_OPAQUE, &rc, m_pszMenubarMessage, nStrLen, vDx);
		}
	}
}

/*!
	@brief メッセージの表示

	指定されたメッセージをステータスバーに表示する．
	ステータスバーが非表示の場合はメニューバーの右端に表示する．

	@param msg [in] 表示するメッセージ
	@date 2002.01.26 hor 新規作成
	@date 2002.12.04 genta CEditViewより移動
*/
void CEditWnd::SendStatusMessage( const WCHAR* msg )
{
	if( nullptr == m_cStatusBar.GetStatusHwnd() ){
		// メニューバーへ
		PrintMenubarMessage( msg );
	}
	else{
		// ステータスバーへ
		m_cStatusBar.SetStatusText(0, SBT_NOBORDERS, msg);
	}
}

/*! ファイル名変更通知

	@author MIK
	@date 2003.05.31 新規作成
	@date 2006.01.28 ryoji ファイル名、Grepモードパラメータを追加
*/
void CEditWnd::ChangeFileNameNotify(
	std::wstring_view tabCaption,
	std::wstring_view tabFilePath,
	bool bIsGrep
) const
{
	const auto pszTabCaption = std::data(tabCaption);
	const auto pszFilePath = std::data(tabFilePath);

	CRecentEditNode	cRecentEditNode;
	int nIndex = cRecentEditNode.FindItemByHwnd( GetHwnd() );
	bool changed = false;
	if( -1 != nIndex )
	{
		EditNode *p = cRecentEditNode.GetItem( nIndex );
		if( p )
		{
			decltype(p->m_szTabCaption) caption;
			wcsncpy_s(caption, std::size(caption), pszTabCaption, _TRUNCATE);
			if (wcscmp(caption, p->m_szTabCaption) != 0) {
				wcscpy_s(p->m_szTabCaption, caption);
				changed = true;
			}

			// 2006.01.28 ryoji ファイル名、Grepモード追加
			decltype(p->m_szFilePath) filePath;
			wcsncpy_s(filePath, std::size(filePath), pszFilePath, _TRUNCATE );
			if (wcscmp(filePath, p->m_szFilePath) != 0) {
				p->m_szFilePath = filePath;
				changed = true;
			}

			p->m_bIsGrep = bIsGrep;
		}
	}
	cRecentEditNode.Terminate();

	if (changed) {
		//ファイル名変更通知をブロードキャストする。
		int nGroup = CAppNodeManager::getInstance()->GetEditNode( GetHwnd() )->GetGroup();
		CAppNodeGroupHandle(nGroup).PostMessageToAllEditors(
			MYWM_TAB_WINDOW_NOTIFY,
			(WPARAM)TWNT_FILE,
			(LPARAM)GetHwnd(),
			GetHwnd()
		);
	}

	return;
}

/*! 常に手前に表示
	@param top  0:トグル動作 1:最前面 2:最前面解除 その他:なにもしない
	@date 2004.09.21 Moca
*/
void CEditWnd::WindowTopMost(int top) const
{
	if( 0 == top ){
		DWORD dwExstyle = (DWORD)::GetWindowLongPtr( GetHwnd(), GWL_EXSTYLE );
		if( dwExstyle & WS_EX_TOPMOST ){
			top = 2; // 最前面である -> 解除
		}else{
			top = 1;
		}
	}

	HWND hwndInsertAfter;
	switch( top ){
	case 1:
		hwndInsertAfter = HWND_TOPMOST;
		break;
	case 2:
		hwndInsertAfter = HWND_NOTOPMOST;
		break;
	default:
		return;
	}

	::SetWindowPos( GetHwnd(), hwndInsertAfter, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE );

	// タブまとめ時は WS_EX_TOPMOST 状態を全ウィンドウで同期する	// 2007.05.18 ryoji
	if( m_pShareData->m_Common.m_sTabBar.m_bDispTabWnd && !m_pShareData->m_Common.m_sTabBar.m_bDispTabWndMultiWin ){
		HWND hwnd;
		int i;
		for( i = 0, hwndInsertAfter = GetHwnd(); i < m_pShareData->m_sNodes.m_nEditArrNum; i++ ){
			hwnd = m_pShareData->m_sNodes.m_pEditArr[i].GetHwnd();
			if( hwnd != GetHwnd() && IsSakuraMainWindow( hwnd ) ){
				if( !CAppNodeManager::IsSameGroup( GetHwnd(), hwnd ) )
					continue;
				::SetWindowPos( hwnd, hwndInsertAfter, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE );
				hwndInsertAfter = hwnd;
			}
		}
	}
}

// タイマーの更新を開始／停止する。 20060128 aroka
// ツールバー表示はタイマーにより更新しているが、
// アプリのフォーカスが外れたときにウィンドウからON/OFFを
//	呼び出してもらうことにより、余計な負荷を停止したい。
void CEditWnd::Timer_ONOFF(bool bStart) const
{
	if( nullptr != GetHwnd() ){
		if( bStart ){
			/* タイマーを起動 */
			if( 0 == ::SetTimer( GetHwnd(), IDT_TOOLBAR, 300, nullptr ) ){
				WarningMessage( GetHwnd(), LS(STR_ERR_DLGEDITWND03) );
			}
		} else {
			/* タCマーを削除 */
			::KillTimer( GetHwnd(), IDT_TOOLBAR );
		}
	}
	return;
}

/*!	@brief ウィンドウ一覧をポップアップ表示

	@param[in] bMousePos true: マウス位置にポップアップ表示する

	@date 2006.03.23 fon OnListBtnClickをベースに新規作成
	@date 2006.05.10 ryoji ポップアップ位置変更、その他微修正
	@date 2007.02.28 ryoji フルパス指定のパラメータを削除
	@date 2009.06.02 ryoji m_cMenuDrawerの初期化漏れ修正
*/
LRESULT CEditWnd::PopupWinList( bool bMousePos )
{
	POINT pt;

	// ポップアップ位置をアクティブビューの上辺に設定
	RECT rc;

	if( bMousePos ){
		::GetCursorPos( &pt );	// マウスカーソル位置に変更
	}
	else {
		::GetWindowRect( GetActiveView().GetHwnd(), &rc );
		pt.x = rc.right - 150;
		if( pt.x < rc.left )
			pt.x = rc.left;
		pt.y = rc.top;
	}

	// ウィンドウ一覧メニューをポップアップ表示する
	if( nullptr != m_cTabWnd.GetHwnd() ){
		m_cTabWnd.TabListMenu( pt );
	}
	else{
		m_cMenuDrawer.ResetContents();	// 2009.06.02 ryoji 追加
		EditNode*	pEditNodeArr;
		HMENU hMenu = ::CreatePopupMenu();	// 2006.03.23 fon
		int nRowNum = CAppNodeManager::getInstance()->GetOpenedWindowArr( &pEditNodeArr, TRUE );
		WinListMenu( hMenu, pEditNodeArr, nRowNum, TRUE );
		// メニューを表示する
		RECT rcWork;
		GetMonitorWorkRect( pt, &rcWork );	// モニタのワークエリア
		int nId = ::TrackPopupMenu( hMenu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_LEFTBUTTON | TPM_RETURNCMD,
									( pt.x > rcWork.left )? pt.x: rcWork.left,
									( pt.y < rcWork.bottom )? pt.y: rcWork.bottom,
									0, GetHwnd(), nullptr);
		delete [] pEditNodeArr;
		::DestroyMenu( hMenu );
		::SendMessage( GetHwnd(), WM_COMMAND, (WPARAM)nId, (LPARAM)nullptr );
	}

	return 0L;
}

/*! @brief 現在開いている編集窓のリストをメニューにする
	@date  2006.03.23 fon CEditWnd::InitMenuから移動。////が元からあるコメント。//>は追加コメントアウト。
	@date 2009.06.02 ryoji アイテム数が多いときはアクセスキーを 1-9,A-Z の範囲で再使用する（従来は36個未満を仮定）
*/
LRESULT CEditWnd::WinListMenu( HMENU hMenu, EditNode* pEditNodeArr, int nRowNum, [[maybe_unused]] BOOL bFull )
{
	int			i;
	WCHAR		szMenu[_MAX_PATH * 2 + 3];
	const EditInfo*	pfi;

	if( nRowNum > 0 ){
		CFileNameManager::getInstance()->TransformFileName_MakeCache();

		NONCLIENTMETRICS met;
		met.cbSize = CCSIZEOF_STRUCT(NONCLIENTMETRICS, lfMessageFont);
		::SystemParametersInfo(SPI_GETNONCLIENTMETRICS, met.cbSize, &met, 0);
		CDCFont dcFont(met.lfMenuFont, GetHwnd());
		for( i = 0; i < nRowNum; ++i ){
			/* トレイからエディタへの編集ファイル名要求通知 */
			::SendMessage( pEditNodeArr[i].GetHwnd(), MYWM_GETFILEINFO, 0, 0 );
////	From Here Oct. 4, 2000 JEPRO commented out & modified	開いているファイル数がわかるように履歴とは違って1から数える
			pfi = (EditInfo*)&m_pShareData->m_sWorkBuffer.m_EditInfo_MYWM_GETFILEINFO;
			CFileNameManager::getInstance()->GetMenuFullLabel_WinList( szMenu, int(std::size(szMenu)), pfi, pEditNodeArr[i].m_nId, i, dcFont.GetHDC() );
			m_cMenuDrawer.MyAppendMenu( hMenu, MF_BYPOSITION | MF_STRING, IDM_SELWINDOW + pEditNodeArr[i].m_nIndex, szMenu, L"" );
			if( GetHwnd() == pEditNodeArr[i].GetHwnd() ){
				::CheckMenuItem( hMenu, IDM_SELWINDOW + pEditNodeArr[i].m_nIndex, MF_BYCOMMAND | MF_CHECKED );
			}
		}
	}
	return 0L;
}

//2007.09.08 kobake 追加
//!ツールチップのテキストを取得
void CEditWnd::GetTooltipText(WCHAR* pszBuf, size_t nBufCount, UINT_PTR idFrom) const
{
	const auto nID = int(idFrom);

	// 機能文字列の取得 -> pszBuf
	GetDocument()->m_cFuncLookup.Funccode2Name( nID, pszBuf, nBufCount );
	size_t nLen = wcsnlen( pszBuf, nBufCount );

	// 機能に対応するキー名の取得(複数)
	CNativeW**	ppcAssignedKeyList;
	int nAssignedKeyNum = CKeyBind::GetKeyStrList(
		G_AppInstance(),
		m_pShareData->m_Common.m_sKeyBind.m_nKeyNameArrNum,
		m_pShareData->m_Common.m_sKeyBind.m_pKeyNameArr,
		&ppcAssignedKeyList,
		nID
	);

	// pszBufへ結合
	if( 0 < nAssignedKeyNum ){
		for( int j = 0; j < nAssignedKeyNum; ++j ){
			const WCHAR* pszKey = ppcAssignedKeyList[j]->GetStringPtr();
			auto nKeyLen = int(wcslen(pszKey));
			if ( nLen + 9 + nKeyLen < nBufCount ){
				wcscat_s( pszBuf, nBufCount, L"\n        " );
				wcscat_s( pszBuf, nBufCount, pszKey );
				nLen += 9 + nKeyLen;
			}
			delete ppcAssignedKeyList[j];
		}
		delete [] ppcAssignedKeyList;
	}
}

/*! タイマーの処理
	@date 2002.01.03 YAZAKI m_tbMyButtonなどをCShareDataからCMenuDrawerへ移動したことによる修正。
	@date 2003.08.29 wmlhq, ryoji nTimerCountの導入
	@date 2006.01.28 aroka ツールバー更新を OnToolbarTimerに移動した
	@date 2007.04.03 ryoji パラメータ無しにした
*/
void CEditWnd::OnEditTimer( void )
{
	//static	int	nLoopCount = 0; // wmlhq m_nTimerCountに移行
	// タイマーの呼び出し間隔を 500msに変更。300*10→500*6にする。 20060128 aroka
	IncrementTimerCount(6);

	// 2006.01.28 aroka ツールバー更新関連は OnToolbarTimerに移動した。

	//	Aug. 29, 2003 wmlhq, ryoji
	if( m_nTimerCount == 0 && GetCapture() == nullptr ){
		// ファイルのタイムスタンプのチェック処理
		GetDocument()->m_cAutoReloadAgent.CheckFileTimeStamp();

#if 0	// 2011.02.11 ryoji 書込禁止の監視を廃止（復活させるなら「更新の監視」付随ではなく別オプションにしてほしい）
		// ファイル書込可能のチェック処理
		if(GetDocument()->m_cAutoReloadAgent._ToDoChecking()){
			bool bOld = GetDocument()->m_cDocLocker.IsDocWritable();
			GetDocument()->m_cDocLocker.CheckWritable(false);
			if(bOld != GetDocument()->m_cDocLocker.IsDocWritable()){
				this->UpdateCaption();
			}
		}
#endif
	}

	GetDocument()->m_cAutoSaveAgent.CheckAutoSave();
}

// -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- //
//                        ビュー管理                           //
// -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- //

/*!
	CEditViewの画面バッファを削除
	@date 2007.09.09 Moca 新規作成
*/
void CEditWnd::Views_DeleteCompatibleBitmap()
{
	// CEditView群へ転送する
	for( int i = 0; i < GetAllViewCount(); i++ ){
		if( GetView(i).GetHwnd() ){
			GetView(i).DeleteCompatibleBitmap();
		}
	}
	m_cMiniMapView.DeleteCompatibleBitmap();
}

LRESULT CEditWnd::Views_DispatchEvent(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	switch( msg ){
	case WM_ENTERMENULOOP:
	case WM_EXITMENULOOP:
		for( int i = 0; i < GetAllViewCount(); i++){
			GetView(i).DispatchEvent( hwnd, msg, wParam, lParam );
		}
		return 0L;
	default:
		return GetActiveView().DispatchEvent( hwnd, msg, wParam, lParam );
	}
}

/*
	分割指示。2つ目以降のビューを作る
	@param nViewCount  既存のビューも含めたビューの合計要求数
*/
bool CEditWnd::CreateEditViewBySplit(int nViewCount )
{
	if( m_nEditViewMaxCount < nViewCount ){
		return false;
	}
	if( GetAllViewCount() < nViewCount ){
		for( int i = GetAllViewCount(); i < nViewCount; i++ ){
			assert( nullptr == m_pcEditViewArr[i] );
			m_pcEditViewArr[i] = std::make_unique<CEditView>();
			m_pcEditViewArr[i]->Create( m_cSplitterWnd.GetHwnd(), GetDocument(), i, FALSE, false );
		}
		m_nEditViewCount = nViewCount;

		std::vector<HWND> hWndArr;
		hWndArr.reserve(nViewCount + 1);
		for( int i = 0; i < nViewCount; i++ ){
			hWndArr.push_back( GetView(i).GetHwnd() );
		}
		hWndArr.push_back( nullptr );

		m_cSplitterWnd.SetChildWndArr( &hWndArr[0] );
	}
	return true;
}

/*
	ビューの再初期化
	@date 2010.04.10 CEditDoc::InitAllViewから移動
*/
void CEditWnd::InitAllViews()
{
	/* 先頭へカーソルを移動 */
	for( int i = 0; i < GetAllViewCount(); ++i ){
		//	Apr. 1, 2001 genta
		// 移動履歴の消去
		GetView(i).m_cHistory->Flush();

		/* 現在の選択範囲を非選択状態に戻す */
		GetView(i).GetSelectionInfo().DisableSelectArea( false );

		GetView(i).OnChangeSetting();
		GetView(i).GetCaret().MoveCursor( CLayoutPoint(0, 0), true );
		GetView(i).GetCaret().m_nCaretPosX_Prev = CLayoutInt(0);
	}
	m_cMiniMapView.OnChangeSetting();
}

void CEditWnd::Views_RedrawAll()
{
	//アクティブ以外を再描画してから…
	for( int v = 0; v < GetAllViewCount(); ++v ){
		if( m_nActivePaneIndex != v ){
			GetView(v).RedrawAll();
		}
	}
	m_cMiniMapView.RedrawAll();
	//アクティブを再描画
	GetActiveView().RedrawAll();
}

void CEditWnd::Views_Redraw()
{
	//アクティブ以外を再描画してから…
	for( int v = 0; v < GetAllViewCount(); ++v ){
		if( m_nActivePaneIndex != v )
			GetView(v).Redraw();
	}
	m_cMiniMapView.Redraw();
	//アクティブを再描画
	GetActiveView().Redraw();
}

/* アクティブなペインを設定 */
void  CEditWnd::SetActivePane( int nIndex )
{
	assert_warning( nIndex < GetAllViewCount() );
	DEBUG_TRACE( L"CEditWnd::SetActivePane %d\n", nIndex );

	/* アクティブなビューを切り替える */
	int nOldIndex = m_nActivePaneIndex;
	m_nActivePaneIndex = nIndex;
	m_pcEditView = m_pcEditViewArr[m_nActivePaneIndex].get();

	// フォーカスを移動する	// 2007.10.16 ryoji
	GetView(nOldIndex).GetCaret().m_cUnderLine.CaretUnderLineOFF( true );	//	2002/05/11 YAZAKI
	if( ::GetActiveWindow() == GetHwnd()
		&& ::GetFocus() != GetActiveView().GetHwnd() )
	{
		// ::SetFocus()でフォーカスを切り替える
		::SetFocus( GetActiveView().GetHwnd() );
	}else{
		// 2010.04.08 ryoji
		// 起動と同時にエディットボックスにフォーカスのあるダイアログを表示すると当該エディットボックスに
		// キャレットが表示されない問題(*1)を修正するのため、内部的な切り替えをするのはアクティブペインが
		// 切り替わるときだけにした。← CEditView::OnKillFocus()は自スレッドのキャレットを破棄するので
		// (*1) -GREPDLGオプションによるGREPダイアログ表示や開ファイル後自動実行マクロでのInputBox表示
		if( m_nActivePaneIndex != nOldIndex ){
			// アクティブでないときに::SetFocus()するとアクティブになってしまう
			// （不可視なら可視になる）ので内部的に切り替えるだけにする
			GetView(nOldIndex).OnKillFocus();
			GetActiveView().OnSetFocus();
		}
	}

	GetActiveView().RedrawAll();	/* フォーカス移動時の再描画 */

	m_cSplitterWnd.SetActivePane( nIndex );
	RefreshCurlSyntaxErrorList();
	m_cToolbar.UpdateToolbar();

	if( nullptr != m_cDlgFind.GetHwnd() ){		/* 「検索」ダイアログ */
		/* モードレス時：検索対象となるビューの変更 */
		m_cDlgFind.ChangeView( (LPARAM)&GetActiveView() );
	}
	if( nullptr != m_cDlgReplace.GetHwnd() ){	/* 「置換」ダイアログ */
		/* モードレス時：検索対象となるビューの変更 */
		m_cDlgReplace.ChangeView( (LPARAM)&GetActiveView() );
	}
	if( nullptr != m_cHokanMgr.GetHwnd() ){	/* 「入力補完」ダイアログ */
		/* モードレス時：検索対象となるビューの変更 */
		m_cHokanMgr.ChangeView( (LPARAM)&GetActiveView() );
	}
	if( nullptr != m_cDlgFuncList.GetHwnd() ){	/* 「アウトライン」ダイアログ */ // 20060201 aroka
		/* モードレス時：現在位置表示の対象となるビューの変更 */
		m_cDlgFuncList.ChangeView( (LPARAM)&GetActiveView() );
	}

	return;
}

/** すべてのペインの描画スイッチを設定する

	@param bDraw [in] 描画スイッチの設定値

	@date 2008.06.08 ryoji 新規作成
*/
bool CEditWnd::SetDrawSwitchOfAllViews( bool bDraw )
{
	bool bDrawSwitchOld = GetActiveView().GetDrawSwitch();

	for (int i = 0; i < GetAllViewCount(); ++i) {
		GetView(i).SetDrawSwitch( bDraw );
	}
	m_cMiniMapView.SetDrawSwitch( bDraw );
	return bDrawSwitchOld;
}

/** すべてのペインをRedrawする

	スクロールバーの状態更新はパラメータでフラグ制御 or 別関数にしたほうがいい？
	@date 2007.07.22 ryoji スクロールバーの状態更新を追加

	@param pcViewExclude [in] Redrawから除外するビュー
	@date 2008.06.08 ryoji pcViewExclude パラメータ追加
*/
void CEditWnd::RedrawAllViews( CEditView* pcViewExclude )
{
	for (int i = 0; i < GetAllViewCount(); ++i) {
		const auto pcView = &GetView(i);
		if( pcView == pcViewExclude )
			continue;
		if( i == m_nActivePaneIndex ){
			pcView->RedrawAll();
		}else{
			pcView->Redraw();
			pcView->AdjustScrollBars();
		}
	}
	m_cMiniMapView.Redraw();
	m_cMiniMapView.AdjustScrollBars();
}

void CEditWnd::Views_DisableSelectArea([[maybe_unused]] bool bRedraw)
{
	for( int i = 0; i < GetAllViewCount(); ++i ){
		if( GetView(i).GetSelectionInfo().IsTextSelected() ){	/* テキストが選択されているか */
			/* 現在の選択範囲を非選択状態に戻す */
			GetView(i).GetSelectionInfo().DisableSelectArea( true );
		}
	}
}

/* すべてのペインで、行番号表示に必要な幅を再設定する（必要なら再描画する） */
BOOL CEditWnd::DetectWidthOfLineNumberAreaAllPane( bool bRedraw )
{
	if( 1 == GetAllViewCount() ){
		return GetActiveView().GetTextArea().DetectWidthOfLineNumberArea( bRedraw );
	}
	// 以下2,4分割限定

	if ( GetActiveView().GetTextArea().DetectWidthOfLineNumberArea( bRedraw ) ){
		/* ActivePaneで計算したら、再設定・再描画が必要と判明した */
		if ( m_cSplitterWnd.GetAllSplitCols() == 2 ){
			GetView(m_nActivePaneIndex^1).GetTextArea().DetectWidthOfLineNumberArea( bRedraw );
		}
		else {
			//	表示されていないので再描画しない
			GetView(m_nActivePaneIndex^1).GetTextArea().DetectWidthOfLineNumberArea( false );
		}
		if ( m_cSplitterWnd.GetAllSplitRows() == 2 ){
			GetView(m_nActivePaneIndex^2).GetTextArea().DetectWidthOfLineNumberArea( bRedraw );
			if ( m_cSplitterWnd.GetAllSplitCols() == 2 ){
				GetView((m_nActivePaneIndex^1)^2).GetTextArea().DetectWidthOfLineNumberArea( bRedraw );
			}
		}
		else {
			GetView(m_nActivePaneIndex^2).GetTextArea().DetectWidthOfLineNumberArea( false );
			GetView((m_nActivePaneIndex^1)^2).GetTextArea().DetectWidthOfLineNumberArea( false );
		}
		return TRUE;
	}
	return FALSE;
}

/** 右端で折り返す
	@param nViewColNum	[in] 右端で折り返すペインの番号
	@retval 折り返しを変更したかどうか
	@date 2008.06.08 ryoji 新規作成
*/
BOOL CEditWnd::WrapWindowWidth( int nPane )
{
	// 右端で折り返す
	CKetaXInt nWidth = GetView(nPane).ViewColNumToWrapColNum( GetView(nPane).GetTextArea().m_nViewColNum );
	if( GetDocument()->m_cLayoutMgr.GetMaxLineKetas() != nWidth ){
		ChangeLayoutParam( false, GetDocument()->m_cLayoutMgr.GetTabSpaceKetas(), GetDocument()->m_cLayoutMgr.m_tsvInfo.m_nTsvMode, nWidth );
		ClearViewCaretPosInfo();
		return TRUE;
	}
	return FALSE;
}

/** 折り返し方法関連の更新
	@retval 画面更新したかどうか
	@date 2008.06.10 ryoji 新規作成
*/
BOOL CEditWnd::UpdateTextWrap( void )
{
	// この関数はコマンド実行ごとに処理の最終段階で利用する
	// （アンドゥ登録＆全ビュー更新のタイミング）
	if( GetDocument()->m_nTextWrapMethodCur == WRAP_WINDOW_WIDTH ){
		BOOL bWrap = WrapWindowWidth( 0 );	// 右端で折り返す
		if( bWrap ){
			// WrapWindowWidth() で追加した更新リージョンで画面更新する
			for( int i = 0; i < GetAllViewCount(); i++ ){
				::UpdateWindow( GetView(i).GetHwnd() );
			}
			if( m_cMiniMapView.GetHwnd() ){
				::UpdateWindow( m_cMiniMapView.GetHwnd() );
			}
		}
		return bWrap;	// 画面更新＝折り返し変更
	}
	return FALSE;	// 画面更新しなかった
}

/*!	レイアウトパラメータの変更

	具体的にはタブ幅と折り返し位置を変更する．
	現在のドキュメントのレイアウトのみを変更し，共通設定は変更しない．

	@date 2005.08.14 genta 新規作成
	@date 2008.06.18 ryoji レイアウト変更途中はカーソル移動の画面スクロールを見せない（画面のちらつき抑止）
*/
void CEditWnd::ChangeLayoutParam( bool bShowProgress, CKetaXInt nTabSize, int nTsvMode, CKetaXInt nMaxLineKetas )
{
	HWND		hwndProgress = nullptr;
	if( bShowProgress && nullptr != this ){ // TODO: Remove "this" check
		hwndProgress = m_cStatusBar.GetProgressHwnd();
		//	Status Barが表示されていないときはm_hwndProgressBar == NULL
	}

	if( hwndProgress ){
		::ShowWindow( hwndProgress, SW_SHOW );
	}

	//	座標の保存
	CLogicPointEx* posSave = SavePhysPosOfAllView();

	//	レイアウトの更新
	GetDocument()->m_cLayoutMgr.ChangeLayoutParam( nTabSize, nTsvMode, nMaxLineKetas );
	ClearViewCaretPosInfo();

	//	座標の復元
	//	レイアウト変更途中はカーソル移動の画面スクロールを見せない	// 2008.06.18 ryoji
	const bool bDrawSwitchOld = SetDrawSwitchOfAllViews( false );
	RestorePhysPosOfAllView( posSave );
	SetDrawSwitchOfAllViews( bDrawSwitchOld );

	for( int i = 0; i < GetAllViewCount(); i++ ){
		if( GetView(i).GetHwnd() ){
			InvalidateRect( GetView(i).GetHwnd(), nullptr, TRUE );
			GetView(i).AdjustScrollBars();	// 2008.06.18 ryoji
		}
	}
	if( m_cMiniMapView.GetHwnd() ){
		InvalidateRect( m_cMiniMapView.GetHwnd(), nullptr, TRUE );
		m_cMiniMapView.AdjustScrollBars();
	}
	GetActiveView().GetCaret().ShowCaretPosInfo();	// 2009.07.25 ryoji

	if( hwndProgress ){
		::ShowWindow( hwndProgress, SW_HIDE );
	}
}

/*!
	レイアウトの変更に先立って，全てのViewの座標を物理座標に変換して保存する．

	@return データを保存した配列へのポインタ

	@note 取得した値はレイアウト変更後にCEditWnd::RestorePhysPosOfAllViewへ渡す．
	渡し忘れるとメモリリークとなる．

	@date 2005.08.11 genta  新規作成
	@date 2007.09.06 kobake 戻り値をCLogicPoint*に変更
	@date 2011.12.28 CLogicPointをCLogicPointExに変更。改行より右側でも復帰できるように
*/
CLogicPointEx* CEditWnd::SavePhysPosOfAllView()
{
	const int NUM_OF_VIEW = GetAllViewCount();
	const int NUM_OF_POS = 6;

	CLogicPointEx* pptPosArray = new CLogicPointEx[NUM_OF_VIEW * NUM_OF_POS];

	for( int i = 0; i < NUM_OF_VIEW; ++i ){
		CLayoutPoint tmp = CLayoutPoint(CLayoutInt(0), GetView(i).m_pcTextArea->GetViewTopLine());
		if (const auto layoutLine = GetDocument()->m_cLayoutMgr.SearchLineByLayoutY(tmp.GetY2())) {
			CLogicInt nLineCenter = layoutLine->GetLogicOffset() + layoutLine->GetLengthWithoutEOL() / 2;
			pptPosArray[i * NUM_OF_POS + 0].x = nLineCenter;
			pptPosArray[i * NUM_OF_POS + 0].y = layoutLine->GetLogicLineNo();
		}else{
			pptPosArray[i * NUM_OF_POS + 0].x = CLogicInt(0);
			pptPosArray[i * NUM_OF_POS + 0].y = CLogicInt(0);
		}
		pptPosArray[i * NUM_OF_POS + 0].ext = CLayoutInt(0);
		if( GetView(i).GetSelectionInfo().m_sSelectBgn.GetFrom().y >= 0 ){
			GetDocument()->m_cLayoutMgr.LayoutToLogicEx(
				GetView(i).GetSelectionInfo().m_sSelectBgn.GetFrom(),
				&pptPosArray[i * NUM_OF_POS + 1]
			);
		}
		if( GetView(i).GetSelectionInfo().m_sSelectBgn.GetTo().y >= 0 ){
			GetDocument()->m_cLayoutMgr.LayoutToLogicEx(
				GetView(i).GetSelectionInfo().m_sSelectBgn.GetTo(),
				&pptPosArray[i * NUM_OF_POS + 2]
			);
		}
		if( GetView(i).GetSelectionInfo().m_sSelect.GetFrom().y >= 0 ){
			GetDocument()->m_cLayoutMgr.LayoutToLogicEx(
				GetView(i).GetSelectionInfo().m_sSelect.GetFrom(),
				&pptPosArray[i * NUM_OF_POS + 3]
			);
		}
		if( GetView(i).GetSelectionInfo().m_sSelect.GetTo().y >= 0 ){
			GetDocument()->m_cLayoutMgr.LayoutToLogicEx(
				GetView(i).GetSelectionInfo().m_sSelect.GetTo(),
				&pptPosArray[i * NUM_OF_POS + 4]
			);
		}
		GetDocument()->m_cLayoutMgr.LayoutToLogicEx(
			GetView(i).GetCaret().GetCaretLayoutPos(),
			&pptPosArray[i * NUM_OF_POS + 5]
		);
	}
	return pptPosArray;
}

/*!	座標の復元

	CEditWnd::SavePhysPosOfAllViewで保存したデータを元に座標値を再計算する．

	@date 2005.08.11 genta  新規作成
	@date 2007.09.06 kobake 引数をCLogicPoint*に変更
	@date 2011.12.28 CLogicPointをCLogicPointExに変更。改行より右側でも復帰できるように
*/
void CEditWnd::RestorePhysPosOfAllView( CLogicPointEx* pptPosArray )
{
	const int NUM_OF_VIEW = GetAllViewCount();
	const int NUM_OF_POS = 6;

	for( int i = 0; i < NUM_OF_VIEW; ++i ){
		CLayoutPoint tmp;
		GetDocument()->m_cLayoutMgr.LogicToLayoutEx(
			pptPosArray[i * NUM_OF_POS + 0],
			&tmp
		);
		GetView(i).m_pcTextArea->SetViewTopLine(tmp.GetY2());

		if( GetView(i).GetSelectionInfo().m_sSelectBgn.GetFrom().y >= 0 ){
			GetDocument()->m_cLayoutMgr.LogicToLayoutEx(
				pptPosArray[i * NUM_OF_POS + 1],
				GetView(i).GetSelectionInfo().m_sSelectBgn.GetFromPointer()
			);
		}
		if( GetView(i).GetSelectionInfo().m_sSelectBgn.GetTo().y >= 0 ){
			GetDocument()->m_cLayoutMgr.LogicToLayoutEx(
				pptPosArray[i * NUM_OF_POS + 2],
				GetView(i).GetSelectionInfo().m_sSelectBgn.GetToPointer()
			);
		}
		if( GetView(i).GetSelectionInfo().m_sSelect.GetFrom().y >= 0 ){
			GetDocument()->m_cLayoutMgr.LogicToLayoutEx(
				pptPosArray[i * NUM_OF_POS + 3],
				GetView(i).GetSelectionInfo().m_sSelect.GetFromPointer()
			);
		}
		if( GetView(i).GetSelectionInfo().m_sSelect.GetTo().y >= 0 ){
			GetDocument()->m_cLayoutMgr.LogicToLayoutEx(
				pptPosArray[i * NUM_OF_POS + 4],
				GetView(i).GetSelectionInfo().m_sSelect.GetToPointer()
			);
		}
		CLayoutPoint ptPosXY;
		GetDocument()->m_cLayoutMgr.LogicToLayoutEx(
			pptPosArray[i * NUM_OF_POS + 5],
			&ptPosXY
		);
		GetView(i).GetCaret().MoveCursor( ptPosXY, false ); // 2013.06.05 bScrollをtrue=>falase
		GetView(i).GetCaret().m_nCaretPosX_Prev = GetView(i).GetCaret().GetCaretLayoutPos().GetX2();

		CLayoutInt nLeft = CLayoutInt(0);
		if( GetView(i).GetTextArea().m_nViewColNum < GetView(i).GetRightEdgeForScrollBar() ){
			nLeft = GetView(i).GetRightEdgeForScrollBar() - GetView(i).GetTextArea().m_nViewColNum;
		}
		if( nLeft < GetView(i).GetTextArea().GetViewLeftCol() ){
			GetView(i).GetTextArea().SetViewLeftCol( nLeft );
		}

		GetView(i).GetCaret().ShowEditCaret();
	}
	GetActiveView().GetCaret().ShowCaretPosInfo();
	delete[] pptPosArray;
}

/*!
	@brief マウスの状態をクリアする（ホイールスクロール有無状態をクリア）

	@note ホイール操作によるページスクロール・横スクロール対応のために追加。
		  ページスクロール・横スクロールありフラグをOFFする。

	@date 2009.01.17 nasukoji	新規作成
*/
void CEditWnd::ClearMouseState( void )
{
	SetPageScrollByWheel( FALSE );		// ホイール操作によるページスクロール有無
	SetHScrollByWheel( FALSE );			// ホイール操作による横スクロール有無
}

/*! ウィンドウ毎にアクセラレータテーブルを作成する
	@date 2009.08.15 Hidetaka Sakai, nasukoji
	@date 2013.10.19 novice 共有メモリの代わりにWine実行判定処理を呼び出す

	@note Wineでは別プロセスで作成したアクセラレータテーブルを使用することができない。
	      IsWine()によりプロセス毎にアクセラレータテーブルが作成されるようになる
	      ため、ショートカットキーやカーソルキーが正常に処理されるようになる。
*/
void CEditWnd::CreateAccelTbl( void )
{
	m_hAccel = CKeyBind::CreateAccerelator(
		m_pShareData->m_Common.m_sKeyBind.m_nKeyNameArrNum,
		m_pShareData->m_Common.m_sKeyBind.m_pKeyNameArr
	);

	if( nullptr == m_hAccel ){
		ErrorMessage(
			nullptr,
			LS(STR_ERR_DLGEDITWND01)
		);
	}
}

/*! ウィンドウ毎に作成したアクセラレータテーブルを破棄する
	@datet 2009.08.15 Hidetaka Sakai, nasukoji
*/
void CEditWnd::DeleteAccelTbl( void )
{
	if( m_hAccel ){
		m_hAccel = nullptr;
	}
}

//プラグインコマンドをエディタに登録する
void CEditWnd::RegisterPluginCommand( int idCommand )
{
	CPlug* plug = CJackManager::getInstance()->GetCommandById( idCommand );
	RegisterPluginCommand( plug );
}

//プラグインコマンドをエディタに登録する（一括）
void CEditWnd::RegisterPluginCommand()
{
	const CPlug::Array& plugs = CJackManager::getInstance()->GetPlugs( PP_COMMAND );
	for( CPlug::ArrayIter it = plugs.begin(); it != plugs.end(); it++ ) {
		RegisterPluginCommand( *it );
	}
}

//プラグインコマンドをエディタに登録する
void CEditWnd::RegisterPluginCommand( CPlug* plug )
{
	int iBitmap = CMenuDrawer::TOOLBAR_ICON_PLUGCOMMAND_DEFAULT - 1;
	if( !plug->m_sIcon.empty() ){
		iBitmap = m_cMenuDrawer.m_pcIcons->Add( plug->m_cPlugin.GetFilePath( plug->m_sIcon ).c_str() );
	}

	m_cMenuDrawer.AddToolButton( iBitmap, plug->GetFunctionCode() );
}

const LOGFONT& CEditWnd::GetLogfont(bool bTempSetting)
{
	if( bTempSetting && GetDocument()->m_blfCurTemp ){
		return GetDocument()->m_lfCur;
	}
	if (const auto bUseTypeFont = GetDocument()->m_cDocType.GetDocumentAttribute().m_bUseTypeFont) {
		return GetDocument()->m_cDocType.GetDocumentAttribute().m_lf;
	}
	return m_pShareData->m_Common.m_sView.m_lf;
}

int CEditWnd::GetFontPointSize(bool bTempSetting)
{
	if( bTempSetting && GetDocument()->m_blfCurTemp ){
		return GetDocument()->m_nPointSizeCur;
	}
	if (const auto bUseTypeFont = GetDocument()->m_cDocType.GetDocumentAttribute().m_bUseTypeFont) {
		return GetDocument()->m_cDocType.GetDocumentAttribute().m_nPointSize;
	}
	return m_pShareData->m_Common.m_sView.m_nPointSize;
}
ECharWidthCacheMode CEditWnd::GetLogfontCacheMode()
{
	if( GetDocument()->m_blfCurTemp ){
		return CWM_CACHE_LOCAL;
	}
	if (const auto bUseTypeFont = GetDocument()->m_cDocType.GetDocumentAttribute().m_bUseTypeFont) {
		return CWM_CACHE_LOCAL;
	}
	return CWM_CACHE_SHARE;
}

/*!
	@brief 現在のズーム倍率を取得
	@return 1.0を等倍とするズーム倍率
*/
double CEditWnd::GetFontZoom()
{
	if( GetDocument()->m_blfCurTemp ){
		return GetDocument()->m_nCurrentZoom;
	}else{
		return 1.0;
	}
}

void CEditWnd::ClearViewCaretPosInfo()
{
	for( int v = 0; v < GetAllViewCount(); ++v ){
		GetView(v).GetCaret().ClearCaretPosInfoCache();
	}
}
