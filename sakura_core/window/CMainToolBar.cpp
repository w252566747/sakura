/*! @file */
/*
	Copyright (C) 2007, kobake, ryoji
	Copyright (C) 2008, kobake
	Copyright (C) 2010, Uchi, Moca
	Copyright (C) 2012, aroka, Uchi
	Copyright (C) 2018-2022, Sakura Editor Organization

	SPDX-License-Identifier: Zlib
*/
#include "StdAfx.h"
#include "window/CMainToolBar.h"
#include "window/CEditWnd.h"
#include "dlg/CDlgInput1.h"
#include "CEditApp.h"
#include "util/os.h"
#include "util/window.h"
#include "uiparts/CImageListMgr.h"
#include "uiparts/CMenuDrawer.h"
#include "apiwrap/CommonControl.h"
#include "apiwrap/StdControl.h"
#include "CSelectLang.h"
#include "apiwrap/DarkMode.h"
#include "view/CEditView.h"
#include "doc/CEditDoc.h"
#include "env/CDocTypeManager.h"
#include "func/Funccode.h"
#include "config/system_constants.h"
#include "window/EnhancementToolbarSettings.h"
#include "view/colors/EColorIndexType.h"
#include "view/colors/CWordMarker.h"

#include <algorithm>
#include <cwchar>
#include <utility>

namespace {
constexpr UINT WORDMARKER_BUTTON_BASE = 0x7D00;
constexpr UINT WORDMARKER_AUTO_BUTTON = WORDMARKER_BUTTON_BASE + 32;
constexpr UINT WORDMARKER_CLEAR_BUTTON = WORDMARKER_BUTTON_BASE + 33;
constexpr UINT WORDMARKER_OVERFLOW_BUTTON = WORDMARKER_BUTTON_BASE + 34;
constexpr UINT WORDMARKER_PREVIOUS_BUTTON = WORDMARKER_BUTTON_BASE + 35;
constexpr UINT WORDMARKER_NEXT_BUTTON = WORDMARKER_BUTTON_BASE + 36;
constexpr UINT WORDMARKER_SPACER_BUTTON = WORDMARKER_BUTTON_BASE + 37;
constexpr UINT WORDMARKER_MENU_REMOVE_BASE = WORDMARKER_BUTTON_BASE + 64;
constexpr UINT WORDMARKER_MENU_AUTO = WORDMARKER_MENU_REMOVE_BASE + 32;
constexpr UINT WORDMARKER_MENU_PREVIOUS = WORDMARKER_MENU_REMOVE_BASE + 33;
constexpr UINT WORDMARKER_MENU_NEXT = WORDMARKER_MENU_REMOVE_BASE + 34;
constexpr UINT WORDMARKER_MENU_CLEAR = WORDMARKER_MENU_REMOVE_BASE + 35;
constexpr UINT CURL_SYNTAX_BUTTON = 0x7CFF;
constexpr UINT RAINBOW_BRACKET_BUTTON = 0x7CFD;
// Keep the feature toggle separate from F_CODEFOLD_TOGGLE, which folds the
// block containing the caret in the editor command set.
constexpr UINT CODEFOLD_BUTTON = 0x7CF5;
constexpr UINT RAINBOW_UNMATCHED_MENU = 0x7CDE;
constexpr UINT RAINBOW_CURRENT_LEVEL_MENU = 0x7CDD;
constexpr UINT CSV_TABLE_COMMAND = F_CSV_TABLE_VIEW;
constexpr UINT CSV_CHECK_COMMAND = F_CSV_CHECK;
constexpr UINT CSV_OPTIONS_COMMAND = F_CSV_OPTIONS;
constexpr UINT CSV_FILTER_COMMAND = F_CSV_FILTER;
constexpr UINT CSV_SORT_COMMAND = F_CSV_SORT;
constexpr UINT CSV_EDIT_COMMAND = F_CSV_EDIT;
constexpr UINT REALTIME_FILTER_BUTTON = 0x7CF6;
constexpr UINT ENHANCEMENT_TOOLBAR_ID = 0x7CFE;
constexpr UINT TOOLBAR_MENU_CURL_SYNTAX = 0xE601;
constexpr UINT TOOLBAR_MENU_RAINBOW = 0xE602;
constexpr UINT TOOLBAR_MENU_MARKER = 0xE603;
constexpr UINT TOOLBAR_MENU_FILTER = 0xE604;
constexpr UINT TOOLBAR_MENU_CODEFOLD = 0xE605;
constexpr UINT TOOLBAR_MENU_MARKER_NAVIGATION = 0xE606;
constexpr UINT WM_APP_ENHANCEMENT_TOOLBAR_VISIBILITY_CHANGED = WM_APP + 1533;
constexpr UINT CSV_MENU_AUTO = 1;
constexpr UINT CSV_MENU_COMMA = 2;
constexpr UINT CSV_MENU_TAB = 3;
constexpr UINT CSV_MENU_SEMICOLON = 4;
constexpr UINT CSV_MENU_PIPE = 5;
constexpr UINT CSV_MENU_HEADER = 6;
constexpr UINT CSV_MENU_CUSTOM = 7;
constexpr UINT CSV_MENU_AUTOSIZE = 8;

HBITMAP CreateNativeNavigationIconBitmap(const CImageListMgr* icons, int imageNo, int width, int height)
{
	if (!icons || imageNo < 0) return nullptr;
	BITMAPINFO info{};
	info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	info.bmiHeader.biWidth = width;
	info.bmiHeader.biHeight = -height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	info.bmiHeader.biCompression = BI_RGB;
	HDC screenDc = ::GetDC(nullptr);
	DWORD* pixels = nullptr;
	HBITMAP bitmap = ::CreateDIBSection(screenDc, &info, DIB_RGB_COLORS,
		reinterpret_cast<void**>(&pixels), nullptr, 0);
	if (screenDc) ::ReleaseDC(nullptr, screenDc);
	if (!bitmap || !pixels) return bitmap;
	std::fill_n(reinterpret_cast<uint32_t*>(pixels), static_cast<size_t>(width) * height, 0u);
	if (!icons->DrawToolIcon(reinterpret_cast<uint32_t*>(pixels), imageNo, true, width, height)) {
		::DeleteObject(bitmap);
		return nullptr;
	}
	return bitmap;
}

HBITMAP CreateMarkerSwatchBitmap(COLORREF color, int width, int height)
{
	BITMAPINFO info{};
	info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	info.bmiHeader.biWidth = width;
	info.bmiHeader.biHeight = -height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	info.bmiHeader.biCompression = BI_RGB;
	HDC screenDc = ::GetDC(nullptr);
	DWORD* pixels = nullptr;
	HBITMAP bitmap = ::CreateDIBSection(screenDc, &info, DIB_RGB_COLORS,
		reinterpret_cast<void**>(&pixels), nullptr, 0);
	if (screenDc) ::ReleaseDC(nullptr, screenDc);
	if (!bitmap || !pixels) return bitmap;
	const DWORD edge = RGB(72, 72, 72);
	for (int y = 0; y < height; ++y) {
		for (int x = 0; x < width; ++x) {
			const bool border = x == 1 || y == 1 || x == width - 2 || y == height - 2;
			const bool inside = x >= 2 && y >= 2 && x < width - 2 && y < height - 2;
			const COLORREF pixel = border ? edge : inside ? color : RGB(0, 0, 0);
			const DWORD alpha = border || inside ? 0xff000000 : 0;
			pixels[y * width + x] = alpha | GetRValue(pixel) << 16 | GetGValue(pixel) << 8 | GetBValue(pixel);
		}
	}
	return bitmap;
}

bool IsCustomDrawEnhancementButton(UINT command)
{
	return command == CURL_SYNTAX_BUTTON || command == RAINBOW_BRACKET_BUTTON ||
		command == CODEFOLD_BUTTON || command == REALTIME_FILTER_BUTTON ||
		(command >= WORDMARKER_BUTTON_BASE && command <= WORDMARKER_OVERFLOW_BUTTON);
}


COLORREF GetToolbarTextColor()
{
	return RGB(0, 0, 0);
}

void DrawCustomEnhancementButton(HWND toolbar, NMTBCUSTOMDRAW* customDraw)
{
	const UINT command = static_cast<UINT>(customDraw->nmcd.dwItemSpec);
	const int index = static_cast<int>(::SendMessage(toolbar, TB_COMMANDTOINDEX, command, 0));
	if (index < 0) return;

	TBBUTTON button{};
	if (!::SendMessage(toolbar, TB_GETBUTTON, index, reinterpret_cast<LPARAM>(&button))) return;

	RECT rect{};
	if (!::SendMessage(toolbar, TB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&rect))) {
		rect = customDraw->nmcd.rc;
	}
	const bool enabled = (::SendMessage(toolbar, TB_ISBUTTONENABLED, command, 0) & 0x01) != 0;
	const bool checked = (::SendMessage(toolbar, TB_ISBUTTONCHECKED, command, 0) & 0x01) != 0;
	const bool pressed = (customDraw->nmcd.uItemState & CDIS_SELECTED) != 0;
	const bool hot = (customDraw->nmcd.uItemState & CDIS_HOT) != 0;
	const bool centeredTextOnly = command == CURL_SYNTAX_BUTTON ||
		command == RAINBOW_BRACKET_BUTTON ||
		command == CODEFOLD_BUTTON || command == REALTIME_FILTER_BUTTON;
	// The filter button uses its checked state for the persistent filtering mode,
	// but is intentionally momentary in the toolbar: it must rise again after
	// each click. The other check buttons stay sunken while their feature is on.
	const bool latched = checked && command != REALTIME_FILTER_BUTTON;
	const bool sunken = latched || pressed;
	if ((latched || pressed || hot) && !centeredTextOnly) {
		HBRUSH brush = ::CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
		if (brush) {
			RECT backgroundRect{ rect.left + 1, rect.top + 1, rect.right - 1, rect.bottom - 1 };
			::FillRect(customDraw->nmcd.hdc, &backgroundRect, brush);
			::DeleteObject(brush);
		}
		RECT edgeRect = rect;
		::DrawEdge(customDraw->nmcd.hdc, &edgeRect,
			sunken ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT);
	}

	std::wstring label;
	const LRESULT labelLength = ::SendMessageW(toolbar, TB_GETBUTTONTEXTW, command, 0);
	if (labelLength > 0 && labelLength < 256) {
		label.resize(static_cast<size_t>(labelLength) + 1);
		const LRESULT copied = ::SendMessageW(toolbar, TB_GETBUTTONTEXTW, command,
			reinterpret_cast<LPARAM>(label.data()));
		label.resize(copied > 0 ? static_cast<size_t>(copied) : 0);
	}

	RECT textRect = rect;
	const HIMAGELIST imageList = reinterpret_cast<HIMAGELIST>(
		::SendMessage(toolbar, TB_GETIMAGELIST, 0, 0));
	int imageWidth = 0;
	int imageHeight = 0;
	if (!centeredTextOnly && button.iBitmap >= 0 && imageList &&
		::ImageList_GetIconSize(imageList, &imageWidth, &imageHeight)) {
		const int offset = sunken ? DpiScaleX(1) : 0;
		const int imageX = rect.left + DpiScaleX(5) + offset;
		const int imageY = rect.top + ((rect.bottom - rect.top) - imageHeight) / 2 + offset;
		const UINT drawStyle = enabled ? ILD_TRANSPARENT : ILD_BLEND50;
		::ImageList_Draw(imageList, button.iBitmap, customDraw->nmcd.hdc, imageX, imageY, drawStyle);
		textRect.left = imageX + imageWidth + DpiScaleX(4);
		textRect.right -= DpiScaleX(4);
		textRect.left += offset;
		textRect.right += offset;
		textRect.top += sunken ? DpiScaleY(1) : 0;
		textRect.bottom += sunken ? DpiScaleY(1) : 0;
	} else {
		const int inset = DpiScaleX(centeredTextOnly ? 2 : 4);
		textRect.left += inset;
		textRect.right -= inset;
	}

	if (!label.empty() && !centeredTextOnly) {
		const HFONT font = reinterpret_cast<HFONT>(::SendMessage(toolbar, WM_GETFONT, 0, 0));
		const int saved = ::SaveDC(customDraw->nmcd.hdc);
		if (saved) {
			if (font) ::SelectObject(customDraw->nmcd.hdc, font);
			::SetBkMode(customDraw->nmcd.hdc, TRANSPARENT);
			::SetTextColor(customDraw->nmcd.hdc, GetToolbarTextColor());
			::DrawTextW(customDraw->nmcd.hdc, label.c_str(), static_cast<int>(label.size()), &textRect,
				DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
			::RestoreDC(customDraw->nmcd.hdc, saved);
		}
	}
}

void DrawCenteredEnhancementToolbarLabels(HWND toolbar)
{
	if (!::IsWindow(toolbar)) return;
	HDC dc = ::GetDC(toolbar);
	if (!dc) return;
	const int saved = ::SaveDC(dc);
	if (saved) {
		const HFONT font = reinterpret_cast<HFONT>(::SendMessage(toolbar, WM_GETFONT, 0, 0));
		if (font) ::SelectObject(dc, font);
		::SetBkMode(dc, TRANSPARENT);
		::SetTextColor(dc, RGB(0, 0, 0));
		const std::pair<UINT, const wchar_t*> textButtons[] = {
			{ CURL_SYNTAX_BUTTON, L"構文チェック" },
			{ RAINBOW_BRACKET_BUTTON, L"括弧色" },
			{ CODEFOLD_BUTTON, L"折りたたみ" },
			{ REALTIME_FILTER_BUTTON, L"フィルター" }
		};
		for (const auto& [command, label] : textButtons) {
			if (::SendMessage(toolbar, TB_ISBUTTONHIDDEN, command, 0)) continue;
			const int index = static_cast<int>(::SendMessage(toolbar, TB_COMMANDTOINDEX, command, 0));
			if (index < 0) continue;
			RECT itemRect{};
			if (!::SendMessage(toolbar, TB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&itemRect))) continue;
			const bool checked = (::SendMessage(toolbar, TB_ISBUTTONCHECKED, command, 0) & 0x01) != 0;
			const bool pressed = (::SendMessage(toolbar, TB_GETSTATE, command, 0) & TBSTATE_PRESSED) != 0;
			const bool hot = static_cast<int>(::SendMessage(toolbar, TB_GETHOTITEM, 0, 0)) == index;
			const bool latched = checked && command != REALTIME_FILTER_BUTTON;
			if (latched || pressed || hot) {
				HBRUSH brush = ::CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
				if (brush) {
					RECT backgroundRect{ itemRect.left + 1, itemRect.top + 1,
						itemRect.right - 1, itemRect.bottom - 1 };
					::FillRect(dc, &backgroundRect, brush);
					::DeleteObject(brush);
				}
				RECT edgeRect = itemRect;
				::DrawEdge(dc, &edgeRect, latched || pressed ? EDGE_SUNKEN : EDGE_RAISED, BF_RECT);
			}
			::DrawTextW(dc, label, -1, &itemRect,
				DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
		}
		::RestoreDC(dc, saved);
	}
	::ReleaseDC(toolbar, dc);
}
}

bool CMainToolBar::HandleEnhancementToolbarNotify(NMHDR* header, LRESULT* result)
{
	if (!header || !result || header->hwndFrom != m_hwndEnhancementToolBar ||
		header->code != NM_CUSTOMDRAW || !::IsWindow(m_hwndEnhancementToolBar)) return false;

	auto* customDraw = reinterpret_cast<NMTBCUSTOMDRAW*>(header);
	if (customDraw->nmcd.dwDrawStage == CDDS_PREPAINT) {
		*result = CDRF_NOTIFYITEMDRAW;
		return true;
	}
	if (customDraw->nmcd.dwDrawStage != CDDS_ITEMPREPAINT) return false;

	UINT command = static_cast<UINT>(customDraw->nmcd.dwItemSpec);
	if (!IsCustomDrawEnhancementButton(command)) {
		const LRESULT buttonCount = ::SendMessage(m_hwndEnhancementToolBar, TB_BUTTONCOUNT, 0, 0);
		if (customDraw->nmcd.dwItemSpec < static_cast<UINT_PTR>(buttonCount)) {
			TBBUTTON button{};
			if (::SendMessage(m_hwndEnhancementToolBar, TB_GETBUTTON,
				static_cast<WPARAM>(customDraw->nmcd.dwItemSpec), reinterpret_cast<LPARAM>(&button))) {
				command = button.idCommand;
			}
		}
	}
	if (!IsCustomDrawEnhancementButton(command)) return false;

	NMTBCUSTOMDRAW buttonDraw = *customDraw;
	buttonDraw.nmcd.dwItemSpec = command;
	// Custom marker controls are drawn in the toolbar's item-paint pass so their
	// checked/hot state stays synchronized with the native control repaint.
	DrawCustomEnhancementButton(m_hwndEnhancementToolBar, &buttonDraw);
	*result = CDRF_SKIPDEFAULT;
	return true;
}

CMainToolBar::CMainToolBar(CEditWnd* pOwner)
: m_pOwner(pOwner)
{
}

void CMainToolBar::Create( CImageListMgr* pcIcons )
{
	m_pcIcons = pcIcons;
}

/*! 検索ボックスでの処理 */
void CMainToolBar::ProcSearchBox( MSG *msg )
{
	if( msg->message == WM_KEYDOWN /* && ::GetParent( msg->hwnd ) == m_hwndSearchBox */ )
	{
		if( msg->wParam == VK_RETURN )  //リターンキー
		{
			//検索キーワードを取得
			std::wstring strText;
			if( 0 < GetSearchKey(strText) )	//キー文字列がある
			{
				if( strText.size() < _MAX_PATH ){
					//検索キーを登録
					CSearchKeywordManager().AddToSearchKeyArr( strText.c_str() );
				}
				m_pOwner->GetActiveView().m_strCurSearchKey = std::move(strText);
				m_pOwner->GetActiveView().m_bCurSearchUpdate = true;
				m_pOwner->GetActiveView().ChangeCurRegexp();

				//検索ボックスを更新	// 2010/6/6 Uchi
				AcceptSharedSearchKey();

				//::SetFocus( m_hWnd );	//先にフォーカスを移動しておかないとキャレットが消える
				m_pOwner->GetActiveView().SetFocus();

				// 検索開始時のカーソル位置登録条件を変更 02/07/28 ai start
				m_pOwner->GetActiveView().m_ptSrchStartPos_PHY = m_pOwner->GetActiveView().GetCaret().GetCaretLogicPos();
				// 02/07/28 ai end

				//次を検索
				m_pOwner->OnCommand( (WORD)0 /*メニュー*/, (WORD)F_SEARCH_NEXT, nullptr );
			}
		}
		else if( msg->wParam == VK_TAB )	//タブキー
		{
			//フォーカスを移動
			//	2004.10.27 MIK IME表示位置のずれ修正
			::SetFocus( m_pOwner->GetHwnd()  );
		}
	}
}

/*! サブクラス化したツールバーのウィンドウプロシージャ
	@author ryoji
	@date 2006.09.06 ryoji
*/
LRESULT CALLBACK CMainToolBar::ToolBarWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam,
	UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
{
	auto* self = reinterpret_cast<CMainToolBar*>(dwRefData);
	switch (msg) {
	case WM_NOTIFY:
		if (self && hWnd == self->m_pOwner->GetHwnd() && lParam != 0) {
			auto* header = reinterpret_cast<NMHDR*>(lParam);
			LRESULT customDrawResult = 0;
			if (self->HandleEnhancementToolbarNotify(header, &customDrawResult)) return customDrawResult;
		}
		break;
	case WM_COMMAND:
		if (self && (hWnd == self->m_pOwner->GetHwnd() || hWnd == self->m_hwndEnhancementToolBar) &&
			HIWORD(wParam) == 0 && lParam == 0) {
			const UINT command = LOWORD(wParam);
			if (command >= TOOLBAR_MENU_CURL_SYNTAX && command <= TOOLBAR_MENU_MARKER_NAVIGATION) return 0L;
		}
		if (self && HIWORD(wParam) == 0) {
			const UINT command = LOWORD(wParam);
			const bool fromEnhancementToolbar = reinterpret_cast<HWND>(lParam) == self->m_hwndEnhancementToolBar;
			const bool fromCSVMenu = hWnd == self->m_pOwner->GetHwnd() && lParam == 0 &&
				command >= CSV_EDIT_COMMAND && command <= CSV_TABLE_COMMAND;
			if (!fromEnhancementToolbar && !fromCSVMenu) break;
			if (command == CODEFOLD_BUTTON && fromEnhancementToolbar) {
				const auto foldBit = static_cast<std::uint32_t>(enhancementtoolbar::Group::CodeFolding);
				const auto enabledMask = enhancementtoolbar::GetEnabledMask();
				const bool enableFoldFeature = (enabledMask & foldBit) == 0;
				enhancementtoolbar::SetEnabledMask(enableFoldFeature
					? enabledMask | foldBit
					: enabledMask & ~foldBit);
				// Re-layout to show or hide existing folded regions, while keeping
				// their collapsed state intact. This button never folds a code block.
				if (auto* document = self->m_pOwner->GetActiveView().GetDocument())
					document->OnChangeSetting();
				const HWND tray = GetDllShareData().m_sHandles.m_hwndTray;
				if (::IsWindow(tray)) {
					::PostMessageW(tray, MYWM_SAVE_ENHANCEMENT_SETTINGS,
						static_cast<WPARAM>(enhancementtoolbar::GetVisibilityMask()),
						static_cast<LPARAM>(enhancementtoolbar::GetEnabledMask()));
				}
				self->UpdateToolbar();
				return 0;
			}
			if (command == CURL_SYNTAX_BUTTON) {
				if (!self->m_pOwner->IsCurlSyntaxDocument()) {
					self->m_pOwner->SendStatusMessage(L"Curl ソースでのみ構文チェックを実行できます。");
					return 0;
				}
				self->m_pOwner->SetCurlSyntaxRealtime(!curlsyntax::IsRealtimeEnabled());
				self->RefreshCurlSyntaxControl();
				return 0;
			}
			if (command == RAINBOW_BRACKET_BUTTON) {
				auto* document = self->m_pOwner->GetActiveView().GetDocument();
				if (!document) return 0;
				STypeConfig type;
				CDocTypeManager manager;
				const auto typeId = document->m_cDocType.GetDocumentType();
				if (!manager.GetTypeConfig(typeId, type)) return 0;
				type.m_ColorInfoArr[COLORIDX_RAINBOW_BRACKET_ENABLE].m_bDisp =
					!type.m_ColorInfoArr[COLORIDX_RAINBOW_BRACKET_ENABLE].m_bDisp;
				if (manager.SetTypeConfig(typeId, type)) {
					document->OnChangeSetting(true);
					self->RefreshCurlSyntaxControl();
				}
				return 0;
			}
			if (command == CSV_TABLE_COMMAND) {
				self->m_pOwner->ToggleCSVTableMode();
				self->RefreshCurlSyntaxControl();
				return 0;
			}
			if (command == REALTIME_FILTER_BUTTON) {
				self->m_pOwner->ToggleRealtimeFilter();
				self->RefreshCurlSyntaxControl();
				return 0;
			}
			if (command == CSV_CHECK_COMMAND) {
				self->m_pOwner->RunCSVCheck();
				self->RefreshCurlSyntaxControl();
				return 0;
			}
			if (command == CSV_OPTIONS_COMMAND) {
				self->ShowCSVOptionsMenu();
				return 0;
			}
			if (command == CSV_FILTER_COMMAND || command == CSV_SORT_COMMAND) {
				self->m_pOwner->ShowCSVColumnMenuForCurrentColumn();
				return 0;
			}
			if (command == CSV_EDIT_COMMAND) {
				if (fromCSVMenu) self->m_pOwner->ShowCSVOperationsDialog();
				else self->m_pOwner->ShowCSVTableEditMenu();
				return 0;
			}
			if ((command >= WORDMARKER_BUTTON_BASE && command <= WORDMARKER_NEXT_BUTTON) ||
				command == WORDMARKER_CLEAR_BUTTON || command == WORDMARKER_OVERFLOW_BUTTON || command == WORDMARKER_AUTO_BUTTON) {
				self->HandleMarkerControl(command);
				return 0;
			}
		}
		break;
	case WM_APP_ENHANCEMENT_TOOLBAR_VISIBILITY_CHANGED:
		if (self && hWnd == self->m_pOwner->GetHwnd()) {
			const auto group = static_cast<enhancementtoolbar::Group>(wParam);
			if (lParam != FALSE && lParam != TRUE) return 0L;
			self->ApplyEnhancementToolbarVisibility(group, lParam == TRUE);
			const HWND tray = GetDllShareData().m_sHandles.m_hwndTray;
			if (::IsWindow(tray)) {
				::PostMessageW(tray, MYWM_SAVE_ENHANCEMENT_SETTINGS,
					static_cast<WPARAM>(enhancementtoolbar::GetVisibilityMask()),
					static_cast<LPARAM>(enhancementtoolbar::GetEnabledMask()));
			}
			return 0L;
		}
		break;
	case WM_RBUTTONDOWN:
		if (self && hWnd == self->m_hwndEnhancementToolBar) {
			POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			UINT hitCommand = 0;
			const int buttonCount = static_cast<int>(::SendMessage(hWnd, TB_BUTTONCOUNT, 0, 0));
			for (int index = 0; index < buttonCount; ++index) {
				TBBUTTON button{};
				RECT buttonRect{};
				if (!::SendMessage(hWnd, TB_GETBUTTON, index, reinterpret_cast<LPARAM>(&button)) ||
					(button.fsStyle & BTNS_SEP) || (button.fsState & TBSTATE_HIDDEN) ||
					!::SendMessage(hWnd, TB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&buttonRect))) continue;
				if (::PtInRect(&buttonRect, point)) {
					hitCommand = button.idCommand;
					break;
				}
			}
			if (hitCommand == RAINBOW_BRACKET_BUTTON) {
				HMENU menu = ::CreatePopupMenu();
				if (menu) {
					const bool enabled = CEditView::IsRainbowUnmatchedHighlightEnabled();
					const bool currentLevelEnabled = CEditView::IsRainbowCurrentLevelHighlightEnabled();
					::AppendMenuW(menu, MF_STRING | (enabled ? MF_CHECKED : 0), RAINBOW_UNMATCHED_MENU,
						L"対応しない括弧を強調");
					::AppendMenuW(menu, MF_STRING | (currentLevelEnabled ? MF_CHECKED : 0), RAINBOW_CURRENT_LEVEL_MENU,
						L"現在の階層を強調");
					::ClientToScreen(hWnd, &point);
					const UINT command = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
						point.x, point.y, 0, self->m_pOwner->GetHwnd(), nullptr);
					::DestroyMenu(menu);
					if (command == RAINBOW_UNMATCHED_MENU) {
						CEditView::SetRainbowUnmatchedHighlightEnabled(!enabled);
						auto* document = self->m_pOwner->GetActiveView().GetDocument();
						if (document) document->OnChangeSetting(true);
						self->RefreshCurlSyntaxControl();
					} else if (command == RAINBOW_CURRENT_LEVEL_MENU) {
						CEditView::SetRainbowCurrentLevelHighlightEnabled(!currentLevelEnabled);
						auto* document = self->m_pOwner->GetActiveView().GetDocument();
						if (document) document->OnChangeSetting(true);
						self->RefreshCurlSyntaxControl();
					}
				}
				return 0L;
			}
			if (hitCommand >= WORDMARKER_BUTTON_BASE && hitCommand < WORDMARKER_AUTO_BUTTON) {
				self->HandleMarkerColorChange(hitCommand);
				return 0L;
			}
			self->ShowEnhancementToolbarMenu(point);
			return 0L;
		}
		if (!self || hWnd != self->m_pOwner->GetHwnd()) return 0L;
		break;
	case WM_RBUTTONUP:
		if (self && hWnd == self->m_hwndEnhancementToolBar) return 0L;
		if (!self || hWnd != self->m_pOwner->GetHwnd()) return 0L;
		break;
	case WM_SIZE:
		break;
	case WM_DESTROY:
		::RemoveWindowSubclass(hWnd, &ToolBarWndProc, uIdSubclass);
		if (self && hWnd == self->m_pOwner->GetHwnd()) break;
		return 0L;
	default:
		break;
	}
	const LRESULT result = ::DefSubclassProc(hWnd, msg, wParam, lParam);
	if (self && hWnd == self->m_hwndEnhancementToolBar && msg == WM_PAINT) {
		// Paint text-only labels last against the true item bounds. This keeps
		// their alignment and black color independent of the enabled state.
		DrawCenteredEnhancementToolbarLabels(hWnd);
	}
	if (self && hWnd != self->m_hwndEnhancementToolBar &&
		(msg == WM_SIZE || msg == WM_WINDOWPOSCHANGED || msg == WM_SHOWWINDOW)) {
		self->LayoutMarkerControls();
	}
	return result;
}
/* ツールバー作成
	@date @@@ 2002.01.03 YAZAKI m_tbMyButtonなどをCShareDataからCMenuDrawerへ移動したことによる修正。
	@date 2005.08.29 aroka ツールバーの折り返し
	@date 2006.06.17 ryoji ビジュアルスタイルが有効の場合はツールバーを Rebar に入れてサイズ変更時のちらつきを無くす
*/
void CMainToolBar::CreateToolBar( void )
{
	if( m_hwndToolBar )return;

	REBARINFO		rbi;
	REBARBANDINFO	rbBand;
	int				nFlag;
	TBBUTTON		tbb;
	int				i;
	int				nIdx;
	LONG_PTR		lToolType;
	nFlag = 0;

	// 2006.06.17 ryoji
	// Rebar ウィンドウの作成
	if( IsVisualStyle() ){	// ビジュアルスタイル有効
		m_hwndReBar = ::CreateWindowEx(
			WS_EX_TOOLWINDOW,
			REBARCLASSNAME, //レバーコントロール
			nullptr,
			WS_CHILD/* | WS_VISIBLE*/ | WS_CLIPSIBLINGS | WS_CLIPCHILDREN |	// 2007.03.08 ryoji WS_VISIBLE 除去
			RBS_BANDBORDERS | CCS_NODIVIDER,
			0, 0, 0, 0,
			m_pOwner->GetHwnd(),
			nullptr,
			CEditApp::getInstance()->GetAppInstance(),
			nullptr
		);
		if (IsDarkModeActive()) {
			SetWindowTheme(m_hwndReBar, L"", L"");
			SendMessage(m_hwndReBar, RB_SETBKCOLOR, 0, DarkMode::getBackgroundColor());
		}

		if( nullptr == m_hwndReBar ){
			TopWarningMessage( m_pOwner->GetHwnd(), LS(STR_ERR_DLGEDITWND04) );
			return;
		}
		::SetWindowSubclass(m_hwndReBar, &ToolBarWndProc, 1, reinterpret_cast<DWORD_PTR>(this));

		if( GetDllShareData().m_Common.m_sToolBar.m_bToolBarIsFlat ){	/* フラットツールバーにする／しない */
			PreventVisualStyle( m_hwndReBar );	// ビジュアルスタイル非適用のフラットな Rebar にする
		}

		::ZeroMemory(&rbi, sizeof(rbi));
		rbi.cbSize = sizeof(rbi);
		ApiWrap::Rebar_SetbarInfo(m_hwndReBar, &rbi);

		nFlag = CCS_NORESIZE | CCS_NODIVIDER | CCS_NOPARENTALIGN | TBSTYLE_FLAT;	// ツールバーへの追加スタイル
	}

	/* ツールバーウィンドウの作成 */
	m_hwndToolBar = ::CreateWindowEx(
		0,
		TOOLBARCLASSNAME,
		nullptr,
		WS_CHILD/* | WS_VISIBLE*/ | WS_CLIPCHILDREN | /*WS_BORDER | */	// 2006.06.17 ryoji WS_CLIPCHILDREN 追加	// 2007.03.08 ryoji WS_VISIBLE 除去
/*		WS_EX_WINDOWEDGE| */
		TBSTYLE_TOOLTIPS |
//		TBSTYLE_WRAPABLE |
//		TBSTYLE_ALTDRAG |
//		CCS_ADJUSTABLE |
		nFlag,
		0, 0,
		0, 0,
		m_pOwner->GetHwnd(),
		(HMENU)ID_TOOLBAR,
		CEditApp::getInstance()->GetAppInstance(),
		nullptr
	);
	if( nullptr == m_hwndToolBar ){
		if( GetDllShareData().m_Common.m_sToolBar.m_bToolBarIsFlat ){	/* フラットツールバーにする／しない */
			GetDllShareData().m_Common.m_sToolBar.m_bToolBarIsFlat = FALSE;
		}
		TopWarningMessage( m_pOwner->GetHwnd(), LS(STR_ERR_DLGEDITWND05) );
		DestroyToolBar();	// 2006.06.17 ryoji
	}
	else{
		// 2006.09.06 ryoji ツールバーをサブクラス化する
		::SetWindowSubclass(m_hwndToolBar, &ToolBarWndProc, 0, reinterpret_cast<DWORD_PTR>(this));

		// pixel数をベタ書きするとHighDPI環境でずれるのでシステム値を取得して使う
		const int cxBorder = DpiScaleX( 1 );
		const int cyBorder = DpiScaleY( 1 );
		const int cxEdge = DpiScaleX( 1 );
		const int cyEdge = DpiScaleY( 1 );
		const int cxSmIcon = DpiScaleX( 16 );
		const int cySmIcon = DpiScaleY( 16 );
		const int cxToolButton = cxBorder + cxEdge + cxSmIcon + cxEdge + cxBorder;	//22
		const int cyToolButton = cyBorder + cyEdge + cySmIcon + cyEdge + cyBorder;	//22
		ApiWrap::Toolbar_SetButtonSize( m_hwndToolBar, cxToolButton, cyToolButton );	// 2009.10.01 ryoji 高DPI対応スケーリング
		ApiWrap::Toolbar_ButtonStructSize( m_hwndToolBar, sizeof(TBBUTTON) );
		/* ツールバーにボタンを追加 */
		int count = 0;	//@@@ 2002.06.15 MIK
		int nToolBarButtonNum = 0;// 2005/8/29 aroka
		//	From Here 2005.08.29 aroka
		// はじめにツールバー構造体の配列を作っておく
		const auto nButtons = GetDllShareData().m_Common.m_sToolBar.m_nToolBarButtonNum;

		TBBUTTON* pTbbArr = new TBBUTTON[nButtons];
		for (i = 0; i < nButtons; ++i) {
			nIdx = GetDllShareData().m_Common.m_sToolBar.m_nToolBarButtonIdxArr[i];
			pTbbArr[nToolBarButtonNum] = m_pOwner->GetMenuDrawer().getButton(nIdx);
			// セパレータが続くときはひとつにまとめる
			// 折り返しボタンもTBSTYLE_SEP属性を持っているので
			// 折り返しの前のセパレータは全て削除される．
			if( (pTbbArr[nToolBarButtonNum].fsStyle & TBSTYLE_SEP) && (nToolBarButtonNum!=0)){
				if( (pTbbArr[nToolBarButtonNum-1].fsStyle & TBSTYLE_SEP) ){
					pTbbArr[nToolBarButtonNum-1] = pTbbArr[nToolBarButtonNum];
					nToolBarButtonNum--;
				}
			}
			// 仮想折返しボタンがきたら直前のボタンに折返し属性を付ける
			if( pTbbArr[nToolBarButtonNum].fsState & TBSTATE_WRAP ){
				if( nToolBarButtonNum!=0 ){
					pTbbArr[nToolBarButtonNum-1].fsState |= TBSTATE_WRAP;
				}
				continue;
			}
			nToolBarButtonNum++;
		}
		//	To Here 2005.08.29 aroka

		BITMAPINFO bminfo = {};
		BITMAPINFOHEADER& bmih = bminfo.bmiHeader;
		bmih.biSize = sizeof(BITMAPINFOHEADER);
		bmih.biWidth = (LONG)cxSmIcon;
		bmih.biHeight = -(LONG)cySmIcon;
		bmih.biPlanes = 1;
		bmih.biBitCount = 32;
		bmih.biCompression = BI_RGB;
		HDC hdc = CreateCompatibleDC(nullptr);
		m_hImageList = ImageList_Create(cxSmIcon, cySmIcon, ILC_COLOR32, nButtons, 0);
		m_hDisabledImageList = ImageList_Create(cxSmIcon, cySmIcon, ILC_COLOR32, nButtons, 0);
		for (int j = 0; j < nToolBarButtonNum; ++j) {
			TBBUTTON& tbbItem = pTbbArr[j];
			if (tbbItem.fsStyle == TBSTYLE_BUTTON || tbbItem.fsStyle == TBSTYLE_DROPDOWN) {
				uint32_t* pBits;
				HBITMAP hBMP;
				{
					hBMP = ::CreateDIBSection(hdc, &bminfo, DIB_RGB_COLORS, (void**)&pBits, nullptr, 0);
					m_pcIcons->DrawToolIcon(pBits, tbbItem.iBitmap, true, cxSmIcon, cySmIcon);
					ImageList_Add(m_hImageList, hBMP, nullptr);
					::DeleteObject(hBMP);
				}
				{
					hBMP = ::CreateDIBSection(hdc, &bminfo, DIB_RGB_COLORS, (void**)&pBits, nullptr, 0);
					m_pcIcons->DrawToolIcon(pBits, tbbItem.iBitmap, false, cxSmIcon, cySmIcon);
					auto ret = ImageList_Add(m_hDisabledImageList, hBMP, nullptr);
					tbbItem.iBitmap = ret;
					::DeleteObject(hBMP);
				}
			}
		}
		::DeleteDC(hdc);

		ApiWrap::Toolbar_SetImageList(m_hwndToolBar, 0, m_hImageList);
		ApiWrap::Toolbar_SetDisabledImageList(m_hwndToolBar, 0, m_hDisabledImageList);

		for( i = 0; i < nToolBarButtonNum; ++i ){
			tbb = pTbbArr[i];

			//@@@ 2002.06.15 MIK start
			switch( tbb.fsStyle )
			{
			case TBSTYLE_DROPDOWN:	//ドロップダウン
				//拡張スタイルに設定
				ApiWrap::Toolbar_SetExtendedStyle( m_hwndToolBar, TBSTYLE_EX_DRAWDDARROWS );
				ApiWrap::Toolbar_AddButtons( m_hwndToolBar, 1, &tbb );
				count++;
				break;

			case TBSTYLE_COMBOBOX:	//コンボボックス
				{
					RECT			rc;
					TBBUTTONINFO	tbi;
					TBBUTTON		my_tbb;
					LOGFONT		lf;

					switch( tbb.idCommand )
					{
					case F_SEARCH_BOX:
						if( m_hwndSearchBox )
						{
							break;
						}
						
						//セパレータ作る
						memset_raw( &my_tbb, 0, sizeof(my_tbb) );
						my_tbb.fsStyle   = TBSTYLE_BUTTON;  //ボタンにしないと描画が乱れる 2005/8/29 aroka
						my_tbb.idCommand = tbb.idCommand;	//同じIDにしておく
						if( tbb.fsState & TBSTATE_WRAP ){   //折り返し 2005/8/29 aroka
							my_tbb.fsState |=  TBSTATE_WRAP;
						}
						ApiWrap::Toolbar_AddButtons( m_hwndToolBar, 1, &my_tbb );
						count++;

						//サイズを設定する
						tbi.cbSize = sizeof(tbi);
						tbi.dwMask = TBIF_SIZE;
						tbi.cx     = (WORD)DpiScaleX(160);	//ボックスの幅	// 2009.10.01 ryoji 高DPI対応スケーリング
						ApiWrap::Toolbar_SetButtonInfo( m_hwndToolBar, tbb.idCommand, &tbi );

						//位置とサイズを取得する
						rc.right = rc.left = rc.top = rc.bottom = 0;
						ApiWrap::Toolbar_GetItemRect( m_hwndToolBar, count-1, &rc );
						// Social Distance
						rc.left += cxBorder;
						rc.right -= cxBorder;

						//コンボボックスを作る
						m_hwndSearchBox = CreateWindow( WC_COMBOBOX, L"Combo",
								WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN
								/*| CBS_SORT*/ | CBS_AUTOHSCROLL /*| CBS_DISABLENOSCROLL*/,
								rc.left, rc.top, rc.right - rc.left, (rc.bottom - rc.top) * 10,
								m_hwndToolBar, (HMENU)(INT_PTR)tbb.idCommand, CEditApp::getInstance()->GetAppInstance(), nullptr );
						if( m_hwndSearchBox )
						{
							m_pOwner->SetCurrentFocus(0);

							lf = m_pOwner->GetLogfont();
							//memset_raw( &lf, 0, sizeof(lf) );
							lf.lfHeight			= DpiPointsToPixels(-9); // Jan. 14, 2003 genta ダイアログにあわせてちょっと小さく	// 2009.10.01 ryoji 高DPI対応（ポイント数から算出）
							lf.lfWidth			= 0;
							lf.lfEscapement		= 0;
							lf.lfOrientation	= 0;
							lf.lfWeight			= FW_NORMAL;
							lf.lfItalic			= FALSE;
							lf.lfUnderline		= FALSE;
							lf.lfStrikeOut		= FALSE;
							//lf.lfCharSet		= GetDllShareData().m_Common.m_sView.m_lf.lfCharSet;
							lf.lfOutPrecision	= OUT_TT_ONLY_PRECIS;		// Raster Font を使わないように
							//lf.lfClipPrecision	= GetDllShareData().m_Common.m_sView.m_lf.lfClipPrecision;
							//lf.lfQuality		= GetDllShareData().m_Common.m_sView.m_lf.lfQuality;
							//lf.lfPitchAndFamily	= GetDllShareData().m_Common.m_sView.m_lf.lfPitchAndFamily;
							//wcsncpy( lf.lfFaceName, GetDllShareData().m_Common.m_sView.m_lf.lfFaceName, int(std::size(lf.lfFaceName)));	// 画面のフォントに設定	2012/11/27 Uchi
							m_hFontSearchBox = ::CreateFontIndirect( &lf );
							if( m_hFontSearchBox )
							{
								::SendMessage( m_hwndSearchBox, WM_SETFONT, (WPARAM)m_hFontSearchBox, MAKELONG (TRUE, 0) );
							}

							// //入力長制限
							// Combo_LimitText( m_hwndSearchBox, (WPARAM)_MAX_PATH - 1 );

							//検索ボックスを更新	// 関数化 2010/6/6 Uchi
							AcceptSharedSearchKey();

							CDialog::SetComboBoxDeleter(m_hwndSearchBox, &m_cRecentSearch);

							// コンボボックスの垂直位置を調整する
							CMyRect rcCombo;
							::GetWindowRect( m_hwndSearchBox, &rcCombo );
							::SetWindowPos( m_hwndSearchBox, nullptr,
								rc.left,	//作ったときと同じ値を指定
								rc.top + (rc.bottom - rc.top - rcCombo.Height()) / 2,
								0,			//rcCombo.Width()のまま変えない
								0,			//rcCombo.Height()のまま変えない
								SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING );
						}
						break;

					default:
						break;
					}
				}
				break;

			case TBSTYLE_BUTTON:	//ボタン
			case TBSTYLE_SEP:		//セパレータ
			default:
				ApiWrap::Toolbar_AddButtons( m_hwndToolBar, 1, &tbb );
				count++;
				break;
			}
			//@@@ 2002.06.15 MIK end
		}
		ApiWrap::Toolbar_SetBitmapSize(m_hwndToolBar, cxSmIcon, cySmIcon);
		if( GetDllShareData().m_Common.m_sToolBar.m_bToolBarIsFlat ){	/* フラットツールバーにする／しない */
			lToolType = ::GetWindowLongPtr(m_hwndToolBar, GWL_STYLE);
			lToolType |= (TBSTYLE_FLAT);
			::SetWindowLongPtr(m_hwndToolBar, GWL_STYLE, lToolType);
			::InvalidateRect(m_hwndToolBar, nullptr, TRUE);
		}
		delete []pTbbArr;// 2005/8/29 aroka
	}

	// 2006.06.17 ryoji
	// ツールバーを Rebar に入れる
	if( m_hwndReBar && m_hwndToolBar ){
		// ツールバーの高さを取得する
		DWORD dwBtnSize = ApiWrap::Toolbar_GetButtonSize( m_hwndToolBar );
		DWORD dwRows = ApiWrap::Toolbar_GetRows( m_hwndToolBar );

		// バンド情報を設定する
		// 以前のプラットフォームに _WIN32_WINNT >= 0x0600 で定義される構造体のフルサイズを渡すと失敗する	// 2007.12.21 ryoji
		rbBand.cbSize = CCSIZEOF_STRUCT( REBARBANDINFO, wID );
		rbBand.fMask  = RBBIM_STYLE | RBBIM_CHILD | RBBIM_CHILDSIZE | RBBIM_SIZE;
		rbBand.fStyle = RBBS_CHILDEDGE;
		rbBand.hwndChild  = m_hwndToolBar;	// ツールバー
		rbBand.cxMinChild = 0;
		rbBand.cyMinChild = HIWORD(dwBtnSize) * dwRows;
		rbBand.cx         = 250;

		// バンドを追加する
		ApiWrap::Rebar_InsertBand( m_hwndReBar, -1, &rbBand );
		::ShowWindow( m_hwndToolBar, SW_SHOW );
		DarkMode::setDarkWndSafe(m_hwndReBar);
	}
	// The editor window owns the unused area to the right of the native toolbar.
	// The matching auxiliary toolbar occupies that area so Rebar clipping cannot hide it.
	::SetWindowSubclass(m_pOwner->GetHwnd(), &ToolBarWndProc, 2, reinterpret_cast<DWORD_PTR>(this));

	return;
}

void CMainToolBar::DestroyToolBar( void )
{
	if (m_pOwner && ::IsWindow(m_pOwner->GetHwnd())) {
		::RemoveWindowSubclass(m_pOwner->GetHwnd(), &ToolBarWndProc, 2);
	}
	if (::IsWindow(m_hwndEnhancementToolBar)) {
		::RemoveWindowSubclass(m_hwndEnhancementToolBar, &ToolBarWndProc, 3);
		::DestroyWindow(m_hwndEnhancementToolBar);
	}
	m_hwndEnhancementToolBar = nullptr;
	if (m_hEnhancementImageList) {
		::ImageList_Destroy(m_hEnhancementImageList);
		m_hEnhancementImageList = nullptr;
	}
	m_nEnhancementMarkerStart = -1;
	m_bCurlSyntaxControlInitialized = false;
	m_markerButtonWords.clear();
	m_markerButtonBackColors.clear();
	m_markerButtonEnabled.clear();
	m_markerAutoWord.clear();
	m_markerAutoButtonVisible = false;
	if( m_hwndToolBar )
	{
		if( m_hwndSearchBox )
		{
			if( m_hFontSearchBox )
			{
				::DeleteObject( m_hFontSearchBox );
				m_hFontSearchBox = nullptr;
			}

			::DestroyWindow( m_hwndSearchBox );
			m_hwndSearchBox = nullptr;

			m_pOwner->SetCurrentFocus(0);
		}

		::DestroyWindow( m_hwndToolBar );
		m_hwndToolBar = nullptr;

		//if( m_cTabWnd.m_pOwner->GetHwnd() ) ::UpdateWindow( m_cTabWnd.m_pOwner->GetHwnd() );
	}

	// 2006.06.17 ryoji Rebar を破棄する
	if( m_hwndReBar )
	{
		::DestroyWindow( m_hwndReBar );
		m_hwndReBar = nullptr;
	}

	if (m_hImageList)
	{
		ImageList_Destroy(m_hImageList);
		m_hImageList = nullptr;
	}
	if (m_hDisabledImageList)
	{
		ImageList_Destroy(m_hDisabledImageList);
		m_hDisabledImageList = nullptr;
	}

	return;
}

//! メッセージ処理。なんか処理したなら true を返す。
bool CMainToolBar::EatMessage(MSG* msg)
{
	if( m_hwndSearchBox && ::IsDialogMessage( m_hwndSearchBox, msg ) ){	//検索コンボボックス
		ProcSearchBox( msg );
		return true;
	}
	return false;
}

/*! ツールバー更新用タイマーの処理
	@date 2002.01.03 YAZAKI m_tbMyButtonなどをCShareDataからCMenuDrawerへ移動したことによる修正。
	@date 2003.08.29 wmlhq, ryoji nTimerCountの導入
	@date 2006.01.28 aroka OnTimerから分離
	@date 2007.04.03 ryoji パラメータ無しにした
	@date 2008.10.05 nasukoji ツールバー更新部分を外に出した
	@date 2012.11.29 aroka OnTimerから分離したときのバグ修正
*/
void CMainToolBar::OnToolbarTimer( void )
{
	// 2012.11.29 aroka ここではカウントアップ不要
	//m_pOwner->IncrementTimerCount(10);
	UpdateToolbar();	// 2008.09.23 nasukoji	ツールバーの表示を更新する
}

/*!
	@brief ツールバーの表示を更新する
	
	@note 他から呼べるようにOnToolbarTimer()より切り出した
	
	@date 2008.10.05 nasukoji
*/
void CMainToolBar::UpdateToolbar( void )
{
	// 印刷プレビュー中なら、何もしない。
	if( m_pOwner->IsInPreviewMode() )return;
	RefreshMarkerControls();
	
	// ツールバーの状態更新
	if( m_hwndToolBar )
	{
		for( int i = 0; i < GetDllShareData().m_Common.m_sToolBar.m_nToolBarButtonNum; ++i )
		{
			TBBUTTON tbb = m_pOwner->GetMenuDrawer().getButton(
				GetDllShareData().m_Common.m_sToolBar.m_nToolBarButtonIdxArr[i]
			);
			int state = ApiWrap::Toolbar_GetState( m_hwndToolBar, tbb.idCommand );
			if( state != -1 )
			{
				WORD stateToSet = state & ~(TBSTATE_ENABLED | TBSTATE_CHECKED);
				// 機能が利用可能か調べる
				if( IsFuncEnable( m_pOwner->GetDocument(), &GetDllShareData(), (EFunctionCode)tbb.idCommand ) )
				{
					stateToSet |= TBSTATE_ENABLED;
				}
				// 機能がチェック状態か調べる
				if( IsFuncChecked( m_pOwner->GetDocument(), &GetDllShareData(), (EFunctionCode)tbb.idCommand ) )
				{
					stateToSet |= TBSTATE_CHECKED;
				}
				if( state != stateToSet )
				{
					ApiWrap::Toolbar_SetState( m_hwndToolBar, tbb.idCommand, stateToSet );
				}
			}
		}
	}
}

void CMainToolBar::RefreshMarkerControls()
{
	if (!m_hwndToolBar || !::IsWindow(m_hwndToolBar)) return;
	RefreshCurlSyntaxControl();
	if (!::IsWindow(m_hwndEnhancementToolBar)) return;

	auto& markers = CWordMarker::Instance();
	const auto& entries = markers.Entries();
	bool wordsChanged = entries.size() != m_markerButtonWords.size();
	for (size_t i = 0; !wordsChanged && i < entries.size(); ++i) wordsChanged = entries[i].word != m_markerButtonWords[i];
	const auto* automatic = markers.AutomaticWord(m_pOwner->GetActiveView().GetDocument());
	const bool hasAutomatic = automatic && !automatic->empty();
	static const std::wstring emptyWord;
	const std::wstring& autoWord = hasAutomatic ? *automatic : emptyWord;
	const auto& colors = m_pOwner->GetActiveView().GetDocument()->m_cDocType.GetDocumentAttribute().m_ColorInfoArr;
	auto resolveColor = [&](unsigned preferred) {
		if (CWordMarker::IsCustomColor(preferred)) {
			return static_cast<COLORREF>(CWordMarker::DecodeCustomColor(preferred));
		}
		if (preferred > 0 && preferred <= static_cast<unsigned>(COLORIDX_SEARCHTAIL - COLORIDX_SEARCH)) {
			const auto& attr = colors[COLORIDX_SEARCH + preferred].m_sColorAttr;
			if (attr.m_cTEXT != attr.m_cBACK) return attr.m_cBACK;
		}
		for (int index = COLORIDX_SEARCH + 1; index <= COLORIDX_SEARCHTAIL; ++index) {
			const auto& attr = colors[index].m_sColorAttr;
			if (attr.m_cTEXT != attr.m_cBACK) return attr.m_cBACK;
		}
		return colors[COLORIDX_SELECT].m_sColorAttr.m_cBACK;
	};
	std::vector<COLORREF> markerColors;
	std::vector<bool> markerEnabled;
	std::vector<COLORREF> usedMarkerColors;
	for (size_t i = 0; i < entries.size(); ++i) {
		const auto& entry = entries[i];
		COLORREF chosenColor = resolveColor(entry.color);
		if (std::find(usedMarkerColors.begin(), usedMarkerColors.end(), chosenColor) != usedMarkerColors.end()) {
			std::vector<unsigned> unavailable;
			unavailable.reserve(usedMarkerColors.size());
			for (const COLORREF color : usedMarkerColors) unavailable.push_back(static_cast<unsigned>(color));
			const unsigned replacement = markers.NextColor({}, unavailable);
			if (replacement != 0) {
				markers.SetColor(i, replacement);
				chosenColor = resolveColor(replacement);
			}
		}
		usedMarkerColors.push_back(chosenColor);
		// Disabled markers keep their chosen color, but show a neutral swatch while inactive.
		markerColors.push_back(entry.enabled ? chosenColor : RGB(210, 210, 210));
		markerEnabled.push_back(entry.enabled);
	}
	COLORREF autoColor = static_cast<COLORREF>(CWordMarker::AUTOMATIC_HIGHLIGHT_COLOR);
	const int currentButtonCount = static_cast<int>(::SendMessage(m_hwndEnhancementToolBar, TB_BUTTONCOUNT, 0, 0));
	const bool toolbarNeedsBuild = currentButtonCount <= m_nEnhancementMarkerStart;
	const bool layoutChanged = toolbarNeedsBuild || wordsChanged || hasAutomatic != m_markerAutoButtonVisible || autoWord != m_markerAutoWord;
	const bool colorsChanged = markerColors != m_markerButtonBackColors || autoColor != m_markerAutoColor;
	const bool enabledChanged = markerEnabled != m_markerButtonEnabled;
	::SendMessage(m_hwndEnhancementToolBar, TB_ENABLEBUTTON, WORDMARKER_PREVIOUS_BUTTON, hasAutomatic);
	::SendMessage(m_hwndEnhancementToolBar, TB_ENABLEBUTTON, WORDMARKER_NEXT_BUTTON, hasAutomatic);
	if (!layoutChanged) {
		if (colorsChanged && m_hEnhancementImageList) {
			const size_t visible = entries.size();
			const int iconWidth = DpiScaleX(16);
			const int iconHeight = DpiScaleY(16);
			HIMAGELIST replacement = ::ImageList_Create(iconWidth, iconHeight, ILC_COLOR32,
				std::max(2, static_cast<int>(visible + (hasAutomatic ? 1 : 0) + 2)), 1);
			auto appendArrow = [&](bool left) {
				const int functionId = left ? F_SEARCH_PREV : F_SEARCH_NEXT;
				const int imageNo = m_pOwner->GetMenuDrawer().GetIconIdByFuncId(functionId);
				HBITMAP bitmap = CreateNativeNavigationIconBitmap(m_pcIcons, imageNo, iconWidth, iconHeight);
				if (!bitmap) return I_IMAGENONE;
				const int index = replacement ? ::ImageList_Add(replacement, bitmap, nullptr) : I_IMAGENONE;
				::DeleteObject(bitmap);
				return index < 0 ? I_IMAGENONE : index;
			};
			const int previousArrowIndex = appendArrow(true);
			const int nextArrowIndex = appendArrow(false);
			std::vector<int> imageIndices;
			auto appendSwatch = [&](COLORREF color) {
				HBITMAP bitmap = CreateMarkerSwatchBitmap(color, DpiScaleX(16), DpiScaleY(16));
				if (!bitmap) return I_IMAGENONE;
				const int index = replacement ? ::ImageList_Add(replacement, bitmap, nullptr) : I_IMAGENONE;
				::DeleteObject(bitmap);
				return index < 0 ? I_IMAGENONE : index;
			};
			for (size_t i = 0; i < visible; ++i) imageIndices.push_back(appendSwatch(markerColors[i]));
			const int autoImageIndex = hasAutomatic ? appendSwatch(autoColor) : I_IMAGENONE;
			const size_t expectedImages = 2 + visible + (hasAutomatic ? 1 : 0);
			if (replacement && previousArrowIndex == 0 && nextArrowIndex == 1 && imageIndices.size() == visible &&
				std::all_of(imageIndices.begin(), imageIndices.end(), [](int index) { return index != I_IMAGENONE; }) &&
				(!hasAutomatic || autoImageIndex != I_IMAGENONE) &&
				static_cast<size_t>(::ImageList_GetImageCount(replacement)) == expectedImages) {
				HIMAGELIST oldImageList = m_hEnhancementImageList;
				::SendMessage(m_hwndEnhancementToolBar, TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(replacement));
				m_hEnhancementImageList = replacement;
				TBBUTTONINFO previousInfo{};
				previousInfo.cbSize = sizeof(previousInfo);
				previousInfo.dwMask = TBIF_IMAGE;
				previousInfo.iImage = previousArrowIndex;
				::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO, WORDMARKER_PREVIOUS_BUTTON, reinterpret_cast<LPARAM>(&previousInfo));
				TBBUTTONINFO nextInfo{};
				nextInfo.cbSize = sizeof(nextInfo);
				nextInfo.dwMask = TBIF_IMAGE;
				nextInfo.iImage = nextArrowIndex;
				::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO, WORDMARKER_NEXT_BUTTON, reinterpret_cast<LPARAM>(&nextInfo));
				for (size_t i = 0; i < visible; ++i) {
					TBBUTTONINFO info{};
					info.cbSize = sizeof(info);
					info.dwMask = TBIF_IMAGE;
					info.iImage = imageIndices[i];
					::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO,
						WORDMARKER_BUTTON_BASE + static_cast<UINT>(i), reinterpret_cast<LPARAM>(&info));
				}
				if (hasAutomatic) {
					TBBUTTONINFO info{};
					info.cbSize = sizeof(info);
					info.dwMask = TBIF_IMAGE;
					info.iImage = autoImageIndex;
					::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO,
						WORDMARKER_AUTO_BUTTON, reinterpret_cast<LPARAM>(&info));
				}
				if (oldImageList) ::ImageList_Destroy(oldImageList);
				::InvalidateRect(m_hwndEnhancementToolBar, nullptr, TRUE);
			} else if (replacement) {
				::ImageList_Destroy(replacement);
			}
		}
		if (enabledChanged) {
			const size_t visible = entries.size();
			for (size_t i = 0; i < visible; ++i) {
				::SendMessage(m_hwndEnhancementToolBar, TB_CHECKBUTTON,
					WORDMARKER_BUTTON_BASE + static_cast<UINT>(i), MAKELONG(entries[i].enabled, 0));
			}
		}
		m_markerButtonBackColors = markerColors;
		m_markerButtonEnabled = markerEnabled;
		m_markerAutoColor = autoColor;
		m_markerAutoWord = autoWord;
		m_markerAutoButtonVisible = hasAutomatic;
		LayoutMarkerControls();
		return;
	}

	const int markerStart = m_nEnhancementMarkerStart;
	int buttonCount = static_cast<int>(::SendMessage(m_hwndEnhancementToolBar, TB_BUTTONCOUNT, 0, 0));
	while (buttonCount > markerStart) {
		::SendMessage(m_hwndEnhancementToolBar, TB_DELETEBUTTON, buttonCount - 1, 0);
		--buttonCount;
	}
	if (m_hEnhancementImageList) {
		::SendMessage(m_hwndEnhancementToolBar, TB_SETIMAGELIST, 0, 0);
		::ImageList_Destroy(m_hEnhancementImageList);
		m_hEnhancementImageList = nullptr;
	}
	TBBUTTONINFO spacerInfo{};
	spacerInfo.cbSize = sizeof(spacerInfo);
	spacerInfo.dwMask = TBIF_SIZE;
	spacerInfo.cx = static_cast<WORD>(DpiScaleX(3));
	::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO, WORDMARKER_SPACER_BUTTON, reinterpret_cast<LPARAM>(&spacerInfo));
	const int iconWidth = DpiScaleX(16);
	const int iconHeight = DpiScaleY(16);
	const size_t visibleMarkerCount = entries.size();
	m_hEnhancementImageList = ::ImageList_Create(iconWidth, iconHeight, ILC_COLOR32,
		std::max(2, static_cast<int>(visibleMarkerCount + (hasAutomatic ? 1 : 0) + 2)), 1);
	auto appendArrow = [&](bool left) {
		const int functionId = left ? F_SEARCH_PREV : F_SEARCH_NEXT;
		const int imageNo = m_pOwner->GetMenuDrawer().GetIconIdByFuncId(functionId);
		HBITMAP bitmap = CreateNativeNavigationIconBitmap(m_pcIcons, imageNo, iconWidth, iconHeight);
		if (!bitmap) return I_IMAGENONE;
		const int index = m_hEnhancementImageList ? ::ImageList_Add(m_hEnhancementImageList, bitmap, nullptr) : I_IMAGENONE;
		::DeleteObject(bitmap);
		return index < 0 ? I_IMAGENONE : index;
	};
	const int previousArrowIndex = appendArrow(true);
	const int nextArrowIndex = appendArrow(false);
	TBBUTTONINFO previousInfo{};
	previousInfo.cbSize = sizeof(previousInfo);
	previousInfo.dwMask = TBIF_IMAGE;
	previousInfo.iImage = previousArrowIndex;
	::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO, WORDMARKER_PREVIOUS_BUTTON, reinterpret_cast<LPARAM>(&previousInfo));
	TBBUTTONINFO nextInfo{};
	nextInfo.cbSize = sizeof(nextInfo);
	nextInfo.dwMask = TBIF_IMAGE;
	nextInfo.iImage = nextArrowIndex;
	::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO, WORDMARKER_NEXT_BUTTON, reinterpret_cast<LPARAM>(&nextInfo));
	std::vector<int> imageIndices;
	auto appendSwatch = [&](COLORREF color) {
		HBITMAP bitmap = CreateMarkerSwatchBitmap(color, iconWidth, iconHeight);
		if (!bitmap) return I_IMAGENONE;
		const int index = m_hEnhancementImageList ? ::ImageList_Add(m_hEnhancementImageList, bitmap, nullptr) : I_IMAGENONE;
		::DeleteObject(bitmap);
		return index < 0 ? I_IMAGENONE : index;
	};
	for (size_t i = 0; i < visibleMarkerCount; ++i) imageIndices.push_back(appendSwatch(markerColors[i]));
	const int autoImageIndex = hasAutomatic ? appendSwatch(autoColor) : I_IMAGENONE;
	::SendMessage(m_hwndEnhancementToolBar, TB_SETIMAGELIST, 0, reinterpret_cast<LPARAM>(m_hEnhancementImageList));

	std::vector<std::wstring> labels;
	labels.reserve(visibleMarkerCount + (hasAutomatic ? 1 : 0) + 2);
	auto displayWord = [](const std::wstring& word) {
		return word.size() > 14 ? word.substr(0, 13) + L"…" : word;
	};
	for (size_t i = 0; i < visibleMarkerCount; ++i) labels.push_back(displayWord(entries[i].word));
	if (hasAutomatic) labels.push_back(L"自動: " + displayWord(autoWord));
	labels.push_back(L"全解除");
	labels.push_back(L"Marker +" + std::to_wstring(entries.size()));

	std::wstring stringTable;
	for (const auto& label : labels) {
		stringTable.append(label);
		stringTable.push_back(L'\0');
	}
	stringTable.push_back(L'\0');
	const int firstString = static_cast<int>(::SendMessageW(m_hwndEnhancementToolBar,
		TB_ADDSTRINGW, 0, reinterpret_cast<LPARAM>(stringTable.c_str())));
	std::vector<TBBUTTON> buttons;
	buttons.reserve(labels.size());
	for (size_t i = 0; i < visibleMarkerCount; ++i) {
		TBBUTTON button{};
		button.iBitmap = imageIndices[i];
		button.idCommand = WORDMARKER_BUTTON_BASE + static_cast<UINT>(i);
		button.fsState = TBSTATE_ENABLED | (entries[i].enabled ? TBSTATE_CHECKED : 0);
		button.fsStyle = BTNS_CHECK | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
		button.iString = firstString + static_cast<int>(i);
		buttons.push_back(button);
	}
	size_t labelIndex = visibleMarkerCount;
	if (hasAutomatic) {
		TBBUTTON button{};
		button.iBitmap = autoImageIndex;
		button.idCommand = WORDMARKER_AUTO_BUTTON;
		button.fsState = TBSTATE_ENABLED;
		button.fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
		button.iString = firstString + static_cast<int>(labelIndex++);
		buttons.push_back(button);
	}
	TBBUTTON clearButton{};
	clearButton.iBitmap = I_IMAGENONE;
	clearButton.idCommand = WORDMARKER_CLEAR_BUTTON;
	clearButton.fsState = TBSTATE_ENABLED;
	clearButton.fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
	clearButton.iString = firstString + static_cast<int>(labelIndex++);
	buttons.push_back(clearButton);
	TBBUTTON overflowButton{};
	overflowButton.iBitmap = I_IMAGENONE;
	overflowButton.idCommand = WORDMARKER_OVERFLOW_BUTTON;
	overflowButton.fsState = TBSTATE_ENABLED;
	overflowButton.fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
	overflowButton.iString = firstString + static_cast<int>(labelIndex);
	buttons.push_back(overflowButton);
	if (!buttons.empty()) {
		::SendMessage(m_hwndEnhancementToolBar, TB_ADDBUTTONS,
			static_cast<WPARAM>(buttons.size()), reinterpret_cast<LPARAM>(buttons.data()));
		// The Marker toolbar is rebuilt after the base enhancement strings have
		// already been installed. Bind each label directly so later string-table
		// additions cannot leave a stale or missing iString index on Win32.
		for (size_t index = 0; index < buttons.size(); ++index) {
			TBBUTTONINFO textInfo{};
			textInfo.cbSize = sizeof(textInfo);
			textInfo.dwMask = TBIF_TEXT;
			textInfo.pszText = const_cast<LPWSTR>(labels[index].c_str());
			::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO,
				buttons[index].idCommand, reinterpret_cast<LPARAM>(&textInfo));
		}
	}
	::SendMessage(m_hwndEnhancementToolBar, TB_AUTOSIZE, 0, 0);
	auto buttonWidthAt = [&](int index) {
		RECT item{};
		return ::SendMessage(m_hwndEnhancementToolBar, TB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&item))
			? item.right - item.left : 0;
	};
	m_markerButtonWidths.resize(entries.size());
	for (size_t i = 0; i < entries.size(); ++i) {
		m_markerButtonWidths[i] = buttonWidthAt(m_nEnhancementMarkerStart + static_cast<int>(i));
		if (m_markerButtonWidths[i] <= 0) m_markerButtonWidths[i] = DpiScaleX(120);
	}
	int fixedButtonIndex = m_nEnhancementMarkerStart + static_cast<int>(entries.size());
	m_markerAutoButtonWidth = hasAutomatic ? buttonWidthAt(fixedButtonIndex++) : 0;
	m_markerClearButtonWidth = buttonWidthAt(fixedButtonIndex++);
	m_markerOverflowButtonWidth = buttonWidthAt(fixedButtonIndex);
	if (hasAutomatic && m_markerAutoButtonWidth <= 0) m_markerAutoButtonWidth = DpiScaleX(150);
	if (m_markerClearButtonWidth <= 0) m_markerClearButtonWidth = DpiScaleX(70);
	if (m_markerOverflowButtonWidth <= 0) m_markerOverflowButtonWidth = DpiScaleX(90);
	m_nLastMarkerAvailableWidth = -1;
	m_nVisibleMarkerCount = static_cast<size_t>(-1);
	m_markerOverflowLabel.clear();

	m_markerButtonWords.clear();
	for (const auto& entry : entries) m_markerButtonWords.push_back(entry.word);
	m_markerButtonBackColors = std::move(markerColors);
	m_markerButtonEnabled = std::move(markerEnabled);
	m_markerAutoColor = autoColor;
	m_markerAutoWord = autoWord;
	m_markerAutoButtonVisible = hasAutomatic;
	LayoutMarkerControls();
}

void CMainToolBar::RefreshCurlSyntaxControl()
{
	LoadEnhancementToolbarSettings();
	if (!m_hwndToolBar || !::IsWindow(m_hwndToolBar)) return;
	if (!::IsWindow(m_hwndEnhancementToolBar)) {
		const LONG_PTR nativeStyle = ::GetWindowLongPtr(m_hwndToolBar, GWL_STYLE);
		const DWORD style = WS_CHILD | WS_CLIPSIBLINGS | TBSTYLE_LIST | TBSTYLE_TOOLTIPS |
			CCS_NORESIZE | CCS_NOPARENTALIGN | CCS_NODIVIDER | (nativeStyle & TBSTYLE_FLAT);
		m_hwndEnhancementToolBar = ::CreateWindowExW(0, TOOLBARCLASSNAMEW, nullptr, style,
			0, 0, 0, 0, m_pOwner->GetHwnd(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(ENHANCEMENT_TOOLBAR_ID)),
			CEditApp::getInstance()->GetAppInstance(), nullptr);
		if (!m_hwndEnhancementToolBar) return;
		::SendMessage(m_hwndEnhancementToolBar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
		::SendMessage(m_hwndEnhancementToolBar, TB_SETBITMAPSIZE, 0,
			MAKELONG(DpiScaleX(16), DpiScaleY(16)));
		::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONSIZE, 0,
			MAKELONG(DpiScaleX(22), DpiScaleY(22)));
		::SendMessage(m_hwndEnhancementToolBar, TB_SETEXTENDEDSTYLE,
			TBSTYLE_EX_MIXEDBUTTONS, TBSTYLE_EX_MIXEDBUTTONS);
		::SetWindowSubclass(m_hwndEnhancementToolBar, &ToolBarWndProc, 3, reinterpret_cast<DWORD_PTR>(this));
		DarkMode::setDarkWndSafe(m_hwndEnhancementToolBar);

		std::wstring labels = L"構文チェック";
		labels.push_back(L'\0');
		labels.append(L"括弧色");
		labels.push_back(L'\0');
		labels.append(L"折りたたみ");
		labels.push_back(L'\0');
		labels.append(L"フィルター");
		labels.push_back(L'\0');
		labels.append(L"前へ");
		labels.push_back(L'\0');
		labels.append(L"次へ");
		labels.push_back(L'\0');
		labels.push_back(L'\0');
		const int stringBase = static_cast<int>(::SendMessageW(m_hwndEnhancementToolBar,
			TB_ADDSTRINGW, 0, reinterpret_cast<LPARAM>(labels.c_str())));
		TBBUTTON buttons[9]{};
		buttons[0].iBitmap = DpiScaleX(3);
		buttons[0].fsStyle = BTNS_SEP;
		buttons[1].iBitmap = I_IMAGENONE;
		buttons[1].idCommand = CURL_SYNTAX_BUTTON;
		buttons[1].fsState = TBSTATE_ENABLED;
		buttons[1].fsStyle = BTNS_CHECK | BTNS_AUTOSIZE;
		buttons[1].iString = -1;
		buttons[2].iBitmap = I_IMAGENONE;
		buttons[2].idCommand = RAINBOW_BRACKET_BUTTON;
		buttons[2].fsState = TBSTATE_ENABLED;
		buttons[2].fsStyle = BTNS_CHECK | BTNS_AUTOSIZE;
		buttons[2].iString = -1;
		buttons[3].iBitmap = I_IMAGENONE;
		buttons[3].idCommand = CODEFOLD_BUTTON;
		buttons[3].fsState = TBSTATE_ENABLED;
		buttons[3].fsStyle = BTNS_CHECK | BTNS_AUTOSIZE;
		buttons[3].iString = -1;
		buttons[4].iBitmap = I_IMAGENONE;
		buttons[4].idCommand = REALTIME_FILTER_BUTTON;
		buttons[4].fsState = TBSTATE_ENABLED;
		buttons[4].fsStyle = BTNS_CHECK | BTNS_AUTOSIZE;
		buttons[4].iString = -1;
		buttons[5].iBitmap = DpiScaleX(3);
		buttons[5].fsStyle = BTNS_SEP;
		buttons[6].iBitmap = 0;
		buttons[6].idCommand = WORDMARKER_PREVIOUS_BUTTON;
		buttons[6].fsState = 0;
		buttons[6].fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
		buttons[6].iString = stringBase + 4;
		buttons[7].iBitmap = 1;
		buttons[7].idCommand = WORDMARKER_NEXT_BUTTON;
		buttons[7].fsState = 0;
		buttons[7].fsStyle = BTNS_BUTTON | BTNS_AUTOSIZE | BTNS_SHOWTEXT;
		buttons[7].iString = stringBase + 5;
		buttons[8].iBitmap = DpiScaleX(3);
		buttons[8].idCommand = WORDMARKER_SPACER_BUTTON;
		buttons[8].fsStyle = BTNS_SEP;
		::SendMessage(m_hwndEnhancementToolBar, TB_ADDBUTTONS, 9, reinterpret_cast<LPARAM>(buttons));
		HDC measureDc = ::GetDC(m_hwndEnhancementToolBar);
		if (measureDc) {
			const HFONT font = reinterpret_cast<HFONT>(::SendMessage(m_hwndEnhancementToolBar, WM_GETFONT, 0, 0));
			const HGDIOBJ oldFont = font ? ::SelectObject(measureDc, font) : nullptr;
			const auto setTextButtonWidth = [this, measureDc](UINT command, const WCHAR* text) {
				SIZE extent{};
				if (!::GetTextExtentPoint32W(measureDc, text, static_cast<int>(std::wcslen(text)), &extent)) return;
				TBBUTTONINFO info{};
				info.cbSize = sizeof(info);
				info.dwMask = TBIF_SIZE;
				info.cx = static_cast<WORD>(extent.cx + DpiScaleX(8));
				::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO, command,
					reinterpret_cast<LPARAM>(&info));
			};
			setTextButtonWidth(CURL_SYNTAX_BUTTON, L"構文チェック");
			setTextButtonWidth(RAINBOW_BRACKET_BUTTON, L"括弧色");
			setTextButtonWidth(CODEFOLD_BUTTON, L"折りたたみ");
			setTextButtonWidth(REALTIME_FILTER_BUTTON, L"フィルター");
			if (oldFont) ::SelectObject(measureDc, oldFont);
			::ReleaseDC(m_hwndEnhancementToolBar, measureDc);
		}
		m_nEnhancementMarkerStart = 9;
		::SendMessage(m_hwndEnhancementToolBar, TB_AUTOSIZE, 0, 0);
	}
	if (!m_hwndEnhancementToolBar) return;
	const auto setGroupVisibility = [this](UINT command, enhancementtoolbar::Group group) {
		::SendMessage(m_hwndEnhancementToolBar, TB_HIDEBUTTON, command,
			MAKELONG(!enhancementtoolbar::IsVisible(group), 0));
	};
	setGroupVisibility(CURL_SYNTAX_BUTTON, enhancementtoolbar::Group::CurlSyntax);
	setGroupVisibility(RAINBOW_BRACKET_BUTTON, enhancementtoolbar::Group::RainbowBracket);
	setGroupVisibility(CODEFOLD_BUTTON, enhancementtoolbar::Group::CodeFolding);
	setGroupVisibility(WORDMARKER_PREVIOUS_BUTTON, enhancementtoolbar::Group::MarkerNavigationButtons);
	setGroupVisibility(WORDMARKER_NEXT_BUTTON, enhancementtoolbar::Group::MarkerNavigationButtons);
	setGroupVisibility(REALTIME_FILTER_BUTTON, enhancementtoolbar::Group::RealtimeFilter);
	const bool supported = m_pOwner->IsCurlSyntaxDocument();
	const bool enabled = curlsyntax::IsRealtimeEnabled();
	const CEditDoc* document = m_pOwner->GetActiveView().GetDocument();
	const bool curlFeatureEnabled = enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CurlSyntax);
	const bool rainbowFeatureEnabled = enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::RainbowBracket);
	const bool codeFoldFeatureEnabled = enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CodeFolding);
	const bool markerFeatureEnabled = enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::MarkerNavigation);
	const bool filterFeatureEnabled = enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::RealtimeFilter);
	const bool rainbowEnabled = rainbowFeatureEnabled && document
		&& document->m_cDocType.GetDocumentAttribute().m_ColorInfoArr[COLORIDX_RAINBOW_BRACKET_ENABLE].m_bDisp;
	::SendMessage(m_hwndEnhancementToolBar, TB_ENABLEBUTTON, CODEFOLD_BUTTON, document != nullptr);
	::SendMessage(m_hwndEnhancementToolBar, TB_CHECKBUTTON, CODEFOLD_BUTTON,
		MAKELONG(codeFoldFeatureEnabled, 0));
	::SendMessage(m_hwndEnhancementToolBar, TB_ENABLEBUTTON, CURL_SYNTAX_BUTTON, curlFeatureEnabled);
	if (!m_bCurlSyntaxControlInitialized || supported != m_bCurlSyntaxSupported || enabled != m_bCurlSyntaxEnabled) {
		m_bCurlSyntaxControlInitialized = true;
		m_bCurlSyntaxSupported = supported;
		m_bCurlSyntaxEnabled = enabled;
		::SendMessage(m_hwndEnhancementToolBar, TB_CHECKBUTTON, CURL_SYNTAX_BUTTON, MAKELONG(enabled, 0));
	}
	::SendMessage(m_hwndEnhancementToolBar, TB_ENABLEBUTTON, RAINBOW_BRACKET_BUTTON, rainbowFeatureEnabled);
	::SendMessage(m_hwndEnhancementToolBar, TB_CHECKBUTTON, RAINBOW_BRACKET_BUTTON, MAKELONG(rainbowEnabled, 0));
	::SendMessage(m_hwndEnhancementToolBar, TB_ENABLEBUTTON, REALTIME_FILTER_BUTTON, filterFeatureEnabled);
	::SendMessage(m_hwndEnhancementToolBar, TB_CHECKBUTTON, REALTIME_FILTER_BUTTON,
		MAKELONG(m_pOwner->IsRealtimeFilterEnabled(), 0));
	for (const UINT command : { WORDMARKER_PREVIOUS_BUTTON, WORDMARKER_NEXT_BUTTON })
		::SendMessage(m_hwndEnhancementToolBar, TB_ENABLEBUTTON, command, markerFeatureEnabled);
	LayoutMarkerControls();
}

void CMainToolBar::LoadEnhancementToolbarSettings()
{
	if (m_bEnhancementToolbarSettingsLoaded || !m_pOwner) return;
	const HWND tray = GetDllShareData().m_sHandles.m_hwndTray;
	if (!::IsWindow(tray)) return;
	enhancementtoolbar::SetVisibilityMask(static_cast<std::uint32_t>(
		::SendMessageW(tray, MYWM_GET_ENHANCEMENT_TOOLBAR_VISIBILITY, 0, 0)));
	enhancementtoolbar::SetEnabledMask(static_cast<std::uint32_t>(
		::SendMessageW(tray, MYWM_GET_ENHANCEMENT_FEATURES_ENABLED, 0, 0)));
	m_bEnhancementToolbarSettingsLoaded = true;
}

void CMainToolBar::ShowEnhancementToolbarMenu(POINT clientPoint)
{
	if (!m_hwndEnhancementToolBar || !m_pOwner) return;
	HMENU menu = ::CreatePopupMenu();
	if (!menu) return;
	const auto addItem = [menu](UINT command, enhancementtoolbar::Group group, const WCHAR* label) {
		::AppendMenuW(menu, MF_STRING | (enhancementtoolbar::IsVisible(group) ? MF_CHECKED : 0), command, label);
	};
	addItem(TOOLBAR_MENU_CURL_SYNTAX, enhancementtoolbar::Group::CurlSyntax, L"構文チェックを表示");
	addItem(TOOLBAR_MENU_RAINBOW, enhancementtoolbar::Group::RainbowBracket, L"括弧色を表示");
	addItem(TOOLBAR_MENU_CODEFOLD, enhancementtoolbar::Group::CodeFolding, L"折りたたみを表示");
	addItem(TOOLBAR_MENU_FILTER, enhancementtoolbar::Group::RealtimeFilter, L"フィルターを表示");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	addItem(TOOLBAR_MENU_MARKER_NAVIGATION, enhancementtoolbar::Group::MarkerNavigationButtons,
		L"前へ／次へを表示");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	addItem(TOOLBAR_MENU_MARKER, enhancementtoolbar::Group::MarkerNavigation, L"Markerを表示");
	::ClientToScreen(m_hwndEnhancementToolBar, &clientPoint);
	// Make the toolbar own the popup so menu selection cannot be dispatched as
	// an editor command. Process the selected ID only from TrackPopupMenu's return value.
	const UINT command = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
		clientPoint.x, clientPoint.y, 0, m_hwndEnhancementToolBar, nullptr);
	::DestroyMenu(menu);
	enhancementtoolbar::Group group{};
	switch (command) {
	case TOOLBAR_MENU_CURL_SYNTAX: group = enhancementtoolbar::Group::CurlSyntax; break;
	case TOOLBAR_MENU_RAINBOW: group = enhancementtoolbar::Group::RainbowBracket; break;
	case TOOLBAR_MENU_FILTER: group = enhancementtoolbar::Group::RealtimeFilter; break;
	case TOOLBAR_MENU_CODEFOLD: group = enhancementtoolbar::Group::CodeFolding; break;
	case TOOLBAR_MENU_MARKER_NAVIGATION: group = enhancementtoolbar::Group::MarkerNavigationButtons; break;
	case TOOLBAR_MENU_MARKER: group = enhancementtoolbar::Group::MarkerNavigation; break;
	default: return;
	}
	const bool visible = !enhancementtoolbar::IsVisible(group);
	// Defer profile I/O and toolbar relayout until the current toolbar mouse
	// message has unwound. Mutating a common-controls toolbar from inside its
	// own right-click handler can destroy the owning editor window.
	::PostMessageW(m_pOwner->GetHwnd(), WM_APP_ENHANCEMENT_TOOLBAR_VISIBILITY_CHANGED,
		static_cast<WPARAM>(group), static_cast<LPARAM>(visible));
}

void CMainToolBar::ApplyEnhancementToolbarVisibility(enhancementtoolbar::Group group, bool visible)
{
	if (!::IsWindow(m_hwndEnhancementToolBar)) return;
	const auto setButtonVisibility = [this, visible](UINT command) {
		::SendMessage(m_hwndEnhancementToolBar, TB_HIDEBUTTON, command, MAKELONG(!visible, 0));
	};
	switch (group) {
	case enhancementtoolbar::Group::CurlSyntax:
	case enhancementtoolbar::Group::RainbowBracket:
	case enhancementtoolbar::Group::MarkerNavigation:
	case enhancementtoolbar::Group::MarkerNavigationButtons:
	case enhancementtoolbar::Group::RealtimeFilter:
	case enhancementtoolbar::Group::CodeFolding:
		break;
	default:
		return;
	}
	enhancementtoolbar::SetVisible(group, visible);
	switch (group) {
	case enhancementtoolbar::Group::CurlSyntax:
		setButtonVisibility(CURL_SYNTAX_BUTTON);
		break;
	case enhancementtoolbar::Group::RainbowBracket:
		setButtonVisibility(RAINBOW_BRACKET_BUTTON);
		break;
	case enhancementtoolbar::Group::CodeFolding:
		setButtonVisibility(CODEFOLD_BUTTON);
		break;
	case enhancementtoolbar::Group::RealtimeFilter:
		setButtonVisibility(REALTIME_FILTER_BUTTON);
		break;
	case enhancementtoolbar::Group::MarkerNavigation:
		m_nLastMarkerAvailableWidth = -1;
		m_nVisibleMarkerCount = static_cast<size_t>(-1);
		break;
	case enhancementtoolbar::Group::MarkerNavigationButtons:
		setButtonVisibility(WORDMARKER_PREVIOUS_BUTTON);
		setButtonVisibility(WORDMARKER_NEXT_BUTTON);
		break;
	}
	LayoutMarkerControls();
}

void CMainToolBar::ShowCSVOptionsMenu()
{
	if (!m_pOwner || !m_pOwner->IsCSVTableMode()) return;
	HMENU menu = ::CreatePopupMenu();
	if (!menu) return;
	::AppendMenuW(menu, MF_STRING, CSV_MENU_AUTO, L"区切り文字を自動判定");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING, CSV_MENU_COMMA, L"カンマ (,)");
	::AppendMenuW(menu, MF_STRING, CSV_MENU_TAB, L"タブ");
	::AppendMenuW(menu, MF_STRING, CSV_MENU_SEMICOLON, L"セミコロン (;)");
	::AppendMenuW(menu, MF_STRING, CSV_MENU_PIPE, L"縦棒 (|)");
	::AppendMenuW(menu, MF_STRING, CSV_MENU_CUSTOM, L"その他の1文字...");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING, CSV_MENU_HEADER, L"ヘッダーあり");
	::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
	::AppendMenuW(menu, MF_STRING, CSV_MENU_AUTOSIZE, L"列幅を自動調整（先頭 200 件）");
	const wchar_t delimiter = m_pOwner->GetCSVDelimiter();
	const bool autoDetect = m_pOwner->IsCSVAutoDelimiterEnabled();
	::CheckMenuItem(menu, CSV_MENU_AUTO, MF_BYCOMMAND | (autoDetect ? MF_CHECKED : MF_UNCHECKED));
	const UINT delimiterCommand = delimiter == L'\t' ? CSV_MENU_TAB
		: delimiter == L';' ? CSV_MENU_SEMICOLON
		: delimiter == L'|' ? CSV_MENU_PIPE : CSV_MENU_COMMA;
	::CheckMenuRadioItem(menu, CSV_MENU_COMMA, CSV_MENU_PIPE, delimiterCommand, MF_BYCOMMAND);
	if (!autoDetect && delimiter != L',' && delimiter != L'\t' &&
		delimiter != L';' && delimiter != L'|') {
		::CheckMenuItem(menu, CSV_MENU_CUSTOM, MF_BYCOMMAND | MF_CHECKED);
	}
	for (UINT item = CSV_MENU_COMMA; item <= CSV_MENU_PIPE; ++item) {
		::EnableMenuItem(menu, item, MF_BYCOMMAND | (autoDetect ? MF_GRAYED : MF_ENABLED));
	}
	::CheckMenuItem(menu, CSV_MENU_HEADER,
		MF_BYCOMMAND | (m_pOwner->IsCSVHeaderEnabled() ? MF_CHECKED : MF_UNCHECKED));

	POINT point{};
	::GetCursorPos(&point);
	::SetForegroundWindow(m_pOwner->GetHwnd());
	const UINT command = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
		point.x, point.y, 0, m_pOwner->GetHwnd(), nullptr);
	::DestroyMenu(menu);
	switch (command) {
	case CSV_MENU_AUTO: m_pOwner->SetCSVDelimiter(delimiter, true); break;
	case CSV_MENU_COMMA: m_pOwner->SetCSVDelimiter(L',', false); break;
	case CSV_MENU_TAB: m_pOwner->SetCSVDelimiter(L'\t', false); break;
	case CSV_MENU_SEMICOLON: m_pOwner->SetCSVDelimiter(L';', false); break;
	case CSV_MENU_PIPE: m_pOwner->SetCSVDelimiter(L'|', false); break;
	case CSV_MENU_CUSTOM: {
		WCHAR value[16]{};
		CDlgInput1 dialog;
		if (dialog.DoModal(CEditApp::getInstance()->GetAppInstance(), m_pOwner->GetHwnd(),
			L"CSV区切り文字", L"区切り文字を1文字入力してください（Tab は \\t）。",
			_countof(value) - 1, value)) {
			wchar_t delimiter = 0;
			if (wcscmp(value, L"\\t") == 0) delimiter = L'\t';
			else if (value[0] != L'\0' && value[1] == L'\0') delimiter = value[0];
			if (delimiter == 0 || delimiter == L'"' || delimiter == L'\r' || delimiter == L'\n') {
				m_pOwner->SendStatusMessage(L"CSV 区切り文字は引用符以外の1文字にしてください。");
			} else {
				m_pOwner->SetCSVDelimiter(delimiter, false);
			}
		}
		break;
	}
	case CSV_MENU_HEADER: m_pOwner->ToggleCSVHeader(); break;
	case CSV_MENU_AUTOSIZE: m_pOwner->AutoSizeCSVTableColumns(); break;
	default: break;
	}
}

bool CMainToolBar::GetEnhancementTooltipText(HWND hwndTooltip, UINT_PTR idFrom, WCHAR* buffer, size_t bufferSize) const
{
	if (!buffer || bufferSize == 0 || !::IsWindow(m_hwndEnhancementToolBar) ||
		::SendMessage(m_hwndEnhancementToolBar, TB_GETTOOLTIPS, 0, 0) != reinterpret_cast<LRESULT>(hwndTooltip)) return false;
	std::wstring text;
	const UINT id = static_cast<UINT>(idFrom);
	if (id == CURL_SYNTAX_BUTTON) {
		text = L"Curl 構文チェックの切替";
	} else if (id == RAINBOW_BRACKET_BUTTON) {
		text = L"括弧の色分けを切り替えます（タイプ別設定）";
	} else if (id == CODEFOLD_BUTTON) {
		text = L"コード折りたたみ機能の有効／無効を切り替えます";
	} else if (id == REALTIME_FILTER_BUTTON) {
		text = L"文書を変更せず、条件に一致する行だけを表示します";
	} else if (id == WORDMARKER_PREVIOUS_BUTTON) {
		text = L"前へ：前の自動 Marker に移動";
	} else if (id == WORDMARKER_NEXT_BUTTON) {
		text = L"次へ：次の自動 Marker に移動";
	} else if (id >= WORDMARKER_BUTTON_BASE && id < WORDMARKER_AUTO_BUTTON) {
		const size_t index = id - WORDMARKER_BUTTON_BASE;
		text = L"固定 Marker";
		if (index < m_markerButtonWords.size()) text += L"「" + m_markerButtonWords[index] + L"」";
		text += L"の表示／非表示（右クリックで色変更）";
	} else if (id == WORDMARKER_AUTO_BUTTON) {
		text = L"自動 Marker を解除";
	} else if (id == WORDMARKER_CLEAR_BUTTON) {
		text = L"固定・自動 Marker をすべて解除";
	} else if (id == WORDMARKER_OVERFLOW_BUTTON) {
		text = L"Marker 一覧を表示";
	} else {
		return false;
	}
	wcsncpy_s(buffer, bufferSize, text.c_str(), _TRUNCATE);
	return true;
}

void CMainToolBar::UpdateMarkerVisibility()
{
	if (!::IsWindow(m_hwndEnhancementToolBar) || m_nEnhancementMarkerStart < 0 ||
		static_cast<int>(::SendMessage(m_hwndEnhancementToolBar, TB_BUTTONCOUNT, 0, 0)) <= m_nEnhancementMarkerStart) return;
	if (!enhancementtoolbar::IsVisible(enhancementtoolbar::Group::MarkerNavigation)) {
		const int count = static_cast<int>(::SendMessage(m_hwndEnhancementToolBar, TB_BUTTONCOUNT, 0, 0));
		for (int index = m_nEnhancementMarkerStart; index < count; ++index) {
			TBBUTTON button{};
			if (::SendMessage(m_hwndEnhancementToolBar, TB_GETBUTTON, index, reinterpret_cast<LPARAM>(&button))) {
				::SendMessage(m_hwndEnhancementToolBar, TB_HIDEBUTTON, button.idCommand, MAKELONG(TRUE, 0));
			}
		}
		return;
	}
	for (const UINT command : { WORDMARKER_AUTO_BUTTON, WORDMARKER_CLEAR_BUTTON, WORDMARKER_OVERFLOW_BUTTON }) {
		::SendMessage(m_hwndEnhancementToolBar, TB_HIDEBUTTON, command, MAKELONG(FALSE, 0));
	}
	RECT client{};
	if (!::GetClientRect(m_hwndEnhancementToolBar, &client)) return;
	LONG anchorRight = 0;
	for (int index = 0; index < m_nEnhancementMarkerStart; ++index) {
		TBBUTTON button{};
		RECT item{};
		if (::SendMessage(m_hwndEnhancementToolBar, TB_GETBUTTON, index, reinterpret_cast<LPARAM>(&button)) &&
			button.idCommand != WORDMARKER_SPACER_BUTTON &&
			!(button.fsState & TBSTATE_HIDDEN) &&
			::SendMessage(m_hwndEnhancementToolBar, TB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&item))) {
			anchorRight = std::max(anchorRight, item.right);
		}
	}
	const int availableWidth = std::max(0, static_cast<int>(client.right - anchorRight - DpiScaleX(6)));
	if (availableWidth == m_nLastMarkerAvailableWidth && m_nVisibleMarkerCount != static_cast<size_t>(-1)) return;
	m_nLastMarkerAvailableWidth = availableWidth;

	const size_t markerCount = m_markerButtonWidths.size();
	const int buttonCount = static_cast<int>(::SendMessage(m_hwndEnhancementToolBar, TB_BUTTONCOUNT, 0, 0));
	const int overflowIndex = buttonCount - 1;
	size_t visibleCount = markerCount;
	std::wstring overflowLabel;
	int overflowWidth = 0;
	int markerWidth = 0;
	for (size_t i = 0; i < markerCount; ++i) markerWidth += m_markerButtonWidths[i];
	for (;;) {
		const size_t hiddenCount = markerCount - visibleCount;
		overflowLabel = hiddenCount ? L"Marker +" + std::to_wstring(hiddenCount) : L"Marker";
		TBBUTTONINFO textInfo{};
		textInfo.cbSize = sizeof(textInfo);
		textInfo.dwMask = TBIF_TEXT;
		textInfo.pszText = const_cast<LPWSTR>(overflowLabel.c_str());
		::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO, WORDMARKER_OVERFLOW_BUTTON, reinterpret_cast<LPARAM>(&textInfo));
		RECT overflowRect{};
		if (::SendMessage(m_hwndEnhancementToolBar, TB_GETITEMRECT, overflowIndex, reinterpret_cast<LPARAM>(&overflowRect))) {
			overflowWidth = overflowRect.right - overflowRect.left;
			if (overflowWidth > 0) m_markerOverflowButtonWidth = overflowWidth;
		} else {
			overflowWidth = m_markerOverflowButtonWidth;
		}
		if (overflowWidth <= 0) overflowWidth = DpiScaleX(90);
		const int requiredWidth = markerWidth + m_markerAutoButtonWidth + m_markerClearButtonWidth + overflowWidth;
		if (requiredWidth <= availableWidth || visibleCount == 0) break;
		--visibleCount;
		markerWidth -= m_markerButtonWidths[visibleCount];
	}

	const bool visibilityChanged = visibleCount != m_nVisibleMarkerCount;
	if (visibilityChanged) {
		for (size_t i = 0; i < markerCount; ++i) {
			TBBUTTONINFO stateInfo{};
			stateInfo.cbSize = sizeof(stateInfo);
			stateInfo.dwMask = TBIF_STATE;
			stateInfo.fsState = TBSTATE_ENABLED |
				(i < m_markerButtonEnabled.size() && m_markerButtonEnabled[i] ? TBSTATE_CHECKED : 0) |
				(i >= visibleCount ? TBSTATE_HIDDEN : 0);
			::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO,
				WORDMARKER_BUTTON_BASE + static_cast<UINT>(i), reinterpret_cast<LPARAM>(&stateInfo));
		}
	}
	m_nVisibleMarkerCount = visibleCount;
	m_markerOverflowLabel = std::move(overflowLabel);
	m_markerOverflowButtonWidth = overflowWidth;
}

void CMainToolBar::LayoutMarkerControls()
{
	HWND parent = m_pOwner ? m_pOwner->GetHwnd() : nullptr;
	if (!m_hwndToolBar || !::IsWindow(m_hwndToolBar) || !::IsWindow(m_hwndEnhancementToolBar) ||
		!parent || !::IsWindow(parent)) return;
	if (m_bLayingOutMarkerControls) return;
	m_bLayingOutMarkerControls = true;
	struct LayoutGuard {
		bool& active;
		~LayoutGuard() { active = false; }
	} layoutGuard{ m_bLayingOutMarkerControls };
	RECT client{};
	::GetClientRect(parent, &client);
	RECT toolbar{};
	HWND toolbarRow = m_hwndReBar ? m_hwndReBar : m_hwndToolBar;
	::GetWindowRect(toolbarRow, &toolbar);
	::MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&toolbar), 2);
	int leftLimit = 0;
	const int nativeCount = static_cast<int>(::SendMessage(m_hwndToolBar, TB_BUTTONCOUNT, 0, 0));
	for (int index = nativeCount - 1; index >= 0; --index) {
		RECT item{};
		if (::SendMessage(m_hwndToolBar, TB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&item))) {
			::MapWindowPoints(m_hwndToolBar, parent, reinterpret_cast<POINT*>(&item), 2);
			leftLimit = item.right + DpiScaleX(4);
			break;
		}
	}
	const int height = std::max(DpiScaleY(22), toolbar.bottom - toolbar.top);
	if (height <= 0 || leftLimit >= client.right) {
		::ShowWindow(m_hwndEnhancementToolBar, SW_HIDE);
		return;
	}
	const int width = client.right - leftLimit;
	const int y = toolbar.top + (toolbar.bottom - toolbar.top - height) / 2;
	const bool toolbarNeedsShow =
		(::GetWindowLongPtr(m_hwndEnhancementToolBar, GWL_STYLE) & WS_VISIBLE) == 0;
	RECT currentToolbar{};
	::GetWindowRect(m_hwndEnhancementToolBar, &currentToolbar);
	::MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&currentToolbar), 2);
	const bool toolbarGeometryChanged = currentToolbar.left != leftLimit || currentToolbar.top != y ||
		currentToolbar.right != leftLimit + width || currentToolbar.bottom != y + height;
	if (toolbarNeedsShow || toolbarGeometryChanged) {
		// Promote the overlay only when it first appears or returns from hidden
		// state. Subsequent size/position updates preserve z-order to avoid the
		// toolbar visibly jumping ahead of neighboring controls on each layout pass.
		const HWND insertAfter = toolbarNeedsShow ? HWND_TOP : nullptr;
		const UINT flags = SWP_NOACTIVATE | (toolbarNeedsShow ? SWP_SHOWWINDOW : SWP_NOZORDER);
		::SetWindowPos(m_hwndEnhancementToolBar, insertAfter, leftLimit, y, width, height, flags);
	}

	// Keep the current spacer while measuring. Resetting it to 3 px on each pass
	// makes the Marker group jump left and right during every layout refresh.
	TBBUTTONINFO spacer{};
	spacer.cbSize = sizeof(spacer);
	spacer.dwMask = TBIF_SIZE;
	UpdateMarkerVisibility();
	const int count = static_cast<int>(::SendMessage(m_hwndEnhancementToolBar, TB_BUTTONCOUNT, 0, 0));
	if (count > 0) {
		RECT last{};
		RECT sep{};
		if (::SendMessage(m_hwndEnhancementToolBar, TB_GETITEMRECT, count - 1, reinterpret_cast<LPARAM>(&last)) &&
			::SendMessage(m_hwndEnhancementToolBar, TB_GETITEMRECT, m_nEnhancementMarkerStart - 1, reinterpret_cast<LPARAM>(&sep))) {
			const int sepWidth = sep.right - sep.left;
			const int desiredSpacerWidth = static_cast<int>(std::clamp<LONG>(
				width - last.right + sepWidth - DpiScaleX(2), DpiScaleX(3), 60000));
			if (desiredSpacerWidth != sepWidth) {
				spacer.cx = static_cast<WORD>(desiredSpacerWidth);
				::SendMessage(m_hwndEnhancementToolBar, TB_SETBUTTONINFO, WORDMARKER_SPACER_BUTTON, reinterpret_cast<LPARAM>(&spacer));
			}
		}
	}
}

void CMainToolBar::HandleMarkerColorChange(UINT controlId)
{
	auto& markers = CWordMarker::Instance();
	if (controlId < WORDMARKER_BUTTON_BASE || controlId >= WORDMARKER_AUTO_BUTTON) return;
	const size_t markerIndex = controlId - WORDMARKER_BUTTON_BASE;
	if (markerIndex >= markers.Entries().size()) return;
	const auto& colors = m_pOwner->GetActiveView().GetDocument()->m_cDocType.GetDocumentAttribute().m_ColorInfoArr;
	// Right-click cycles through the extended marker palette. Cycling only
	// through Sakura's search-color slots made labels alternate between the few
	// slots enabled by the current theme and the first custom color.
	std::vector<unsigned> unavailable;
	for (size_t index = 0; index < markers.Entries().size(); ++index) {
		if (index == markerIndex) continue;
		const unsigned stored = markers.Entries()[index].color;
		COLORREF color = 0;
		if (CWordMarker::IsCustomColor(stored)) {
			color = static_cast<COLORREF>(CWordMarker::DecodeCustomColor(stored));
		} else if (stored > 0 && stored <= static_cast<unsigned>(COLORIDX_SEARCHTAIL - COLORIDX_SEARCH)) {
			const auto& attr = colors[COLORIDX_SEARCH + stored].m_sColorAttr;
			if (attr.m_cTEXT != attr.m_cBACK) color = attr.m_cBACK;
		}
		if (color != 0) unavailable.push_back(static_cast<unsigned>(color));
	}
	const unsigned nextColor = markers.NextColor({}, unavailable);
	if (nextColor != 0) markers.SetColor(markerIndex, nextColor);
	m_pOwner->GetActiveView().Redraw();
	RefreshMarkerControls();
}

void CMainToolBar::HandleMarkerControl(UINT controlId)
{
	auto& markers = CWordMarker::Instance();
	if (controlId == WORDMARKER_CLEAR_BUTTON) {
		markers.ClearFixed();
		markers.ClearAutomatic(m_pOwner->GetActiveView().GetDocument());
	} else if (controlId == WORDMARKER_AUTO_BUTTON) {
		markers.ClearAutomatic(m_pOwner->GetActiveView().GetDocument());
	} else if (controlId == WORDMARKER_PREVIOUS_BUTTON || controlId == WORDMARKER_NEXT_BUTTON) {
		m_pOwner->NavigateAutomaticMarker(controlId == WORDMARKER_NEXT_BUTTON);
	} else if (controlId == WORDMARKER_OVERFLOW_BUTTON) {
		HMENU menu = ::CreatePopupMenu();
		if (menu) {
			for (size_t i = 0; i < markers.Entries().size(); ++i) {
				const UINT flags = MF_STRING | (markers.Entries()[i].enabled ? MF_CHECKED : MF_UNCHECKED);
				::AppendMenuW(menu, flags, WORDMARKER_MENU_REMOVE_BASE + static_cast<UINT>(i), markers.Entries()[i].word.c_str());
			}
			if (!markers.Entries().empty()) ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
			const std::wstring autoMenuLabel = m_markerAutoButtonVisible
				? L"自動 Marker を解除: " + m_markerAutoWord : L"自動 Marker はありません";
			::AppendMenuW(menu, MF_STRING | (m_markerAutoButtonVisible ? MF_CHECKED : MF_UNCHECKED), WORDMARKER_MENU_AUTO,
				autoMenuLabel.c_str());
			::EnableMenuItem(menu, WORDMARKER_MENU_AUTO, MF_BYCOMMAND | (m_markerAutoButtonVisible ? MF_ENABLED : MF_GRAYED));
			::AppendMenuW(menu, MF_STRING, WORDMARKER_MENU_PREVIOUS, L"自動 Marker の前へ");
			::AppendMenuW(menu, MF_STRING, WORDMARKER_MENU_NEXT, L"自動 Marker の次へ");
			::EnableMenuItem(menu, WORDMARKER_MENU_PREVIOUS, MF_BYCOMMAND | (m_markerAutoButtonVisible ? MF_ENABLED : MF_GRAYED));
			::EnableMenuItem(menu, WORDMARKER_MENU_NEXT, MF_BYCOMMAND | (m_markerAutoButtonVisible ? MF_ENABLED : MF_GRAYED));
			::AppendMenuW(menu, MF_STRING, WORDMARKER_MENU_CLEAR, L"Marker をすべて解除");
			RECT rc{};
			::SendMessage(m_hwndEnhancementToolBar, TB_GETRECT, WORDMARKER_OVERFLOW_BUTTON, reinterpret_cast<LPARAM>(&rc));
			::MapWindowPoints(m_hwndEnhancementToolBar, nullptr, reinterpret_cast<POINT*>(&rc), 2);
			const UINT selected = ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, rc.left, rc.bottom, 0, m_pOwner->GetHwnd(), nullptr);
			::DestroyMenu(menu);
			if (selected >= WORDMARKER_MENU_REMOVE_BASE && selected < WORDMARKER_MENU_REMOVE_BASE + 32) {
				const size_t index = selected - WORDMARKER_MENU_REMOVE_BASE;
				if (index < markers.Entries().size()) markers.ToggleEnabled(index);
			} else if (selected == WORDMARKER_MENU_AUTO) {
				markers.ClearAutomatic(m_pOwner->GetActiveView().GetDocument());
			} else if (selected == WORDMARKER_MENU_PREVIOUS || selected == WORDMARKER_MENU_NEXT) {
				m_pOwner->NavigateAutomaticMarker(selected == WORDMARKER_MENU_NEXT);
			} else if (selected == WORDMARKER_MENU_CLEAR) {
				markers.ClearFixed();
				markers.ClearAutomatic(m_pOwner->GetActiveView().GetDocument());
			}
		}
	} else if (controlId >= WORDMARKER_BUTTON_BASE && controlId < WORDMARKER_AUTO_BUTTON) {
		const size_t index = controlId - WORDMARKER_BUTTON_BASE;
		if (index < markers.Entries().size()) markers.ToggleEnabled(index);
	}
	m_pOwner->GetActiveView().Redraw();
	RefreshMarkerControls();
}

//検索ボックスを更新
void CMainToolBar::AcceptSharedSearchKey()
{
	if( m_hwndSearchBox )
	{
		int	i;
		// 2013.05.28 Combo_ResetContentだとちらつくのでDeleteStringでリストだけ削除
		while (ApiWrap::Combo_GetCount(m_hwndSearchBox) > 0) {
			ApiWrap::Combo_DeleteString(m_hwndSearchBox, 0);
		}
		int nSize = GetDllShareData().m_sSearchKeywords.m_aSearchKeys.size();
		for( i = 0; i < nSize; i++ )
		{
			ApiWrap::Combo_AddString( m_hwndSearchBox, GetDllShareData().m_sSearchKeywords.m_aSearchKeys[i] );
		}
		const wchar_t* pszText;
		if( (GetDllShareData().m_Common.m_sSearch.m_bInheritKeyOtherView
			&& m_pOwner->GetActiveView().m_nCurSearchKeySequence < GetDllShareData().m_Common.m_sSearch.m_nSearchKeySequence)
				|| 0 == m_pOwner->GetActiveView().m_strCurSearchKey.size() ){
			if( 0 < nSize ){
				pszText = GetDllShareData().m_sSearchKeywords.m_aSearchKeys[0];
			}else{
				pszText = L"";
			}
		}else{
			pszText = m_pOwner->GetActiveView().m_strCurSearchKey.c_str();
		}
		std::wstring strText;
		GetSearchKey(strText);
		if( 0 < nSize && 0 != strText.compare(pszText) ){
			::SetWindowText(m_hwndSearchBox, pszText);
		}
	}
}

size_t CMainToolBar::GetSearchKey(std::wstring& strText)
{
	if( m_hwndSearchBox ){
		ApiWrap::Wnd_GetText( m_hwndSearchBox, strText );
	}else{
		strText.clear();
	}
	return strText.length();
}

/*!
ツールバーの検索ボックスにフォーカスを移動する.
	@date 2006.06.04 yukihane 新規作成
*/
void CMainToolBar::SetFocusSearchBox( void ) const
{
	if( m_hwndSearchBox ){
		::SetFocus(m_hwndSearchBox);
	}
}
