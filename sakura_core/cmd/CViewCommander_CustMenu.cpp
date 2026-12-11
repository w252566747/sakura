/*!	@file
@brief CViewCommanderクラスのコマンド(カスタムメニュー)関数群

	2012/12/20	CViewCommander.cppから分離
*/
/*
	Copyright (C) 1998-2001, Norio Nakatani
	Copyright (C) 2000-2001, genta
	Copyright (C) 2002, YAZAKI, genta
	Copyright (C) 2006, fon
	Copyright (C) 2007, ryoji, maru, Uchi
	Copyright (C) 2008, ryoji, nasukoji
	Copyright (C) 2009, ryoji, nasukoji
	Copyright (C) 2018-2022, Sakura Editor Organization

	This source code is designed for sakura editor.
	Please contact the copyright holders to use this code for other purpose.
*/

#include "StdAfx.h"
#include <algorithm>
#include "CViewCommander.h"
#include "CViewCommander_inline.h"

#include "apiwrap/StdApi.h"
#include "view/colors/CWordMarker.h"
#include <commdlg.h>

/* 右クリックメニュー */
void CViewCommander::Command_MENU_RBUTTON( void )
{
	const std::uint64_t markerGenerationBefore = CWordMarker::Instance().Generation();
	/* ポップアップメニュー(右クリック) */
	auto nId = m_pCommanderView->CreatePopUpMenu_R();
	if( 0 == nId ){
		return;
	}
	switch( nId ){
	case IDM_COPYDICINFO:
	{
		CNativeW cInfo = m_pCommanderView->m_cTipWnd.GetInfoText();

		// 貼り付けで扱いやすいように、改行記号を CR+LF に置換する
		cInfo.Replace( L"\n", L"\r\n" );

		/* クリップボードにデータを設定 */
		m_pCommanderView->MySetClipboardData( cInfo.GetStringPtr(), cInfo.GetStringLength(), false );

		break;
	}
	case IDM_JUMPDICT:
		/* キーワード辞書ファイルを開く */
		if(m_pCommanderView->m_pTypeData->m_bUseKeyWordHelp){		/* キーワード辞書セレクトを使用する */	// 2006.04.10 fon
			//	Feb. 17, 2007 genta 相対パスを実行ファイル基準で開くように
			m_pCommanderView->TagJumpSub(
				m_pCommanderView->m_pTypeData->m_KeyHelpArr[m_pCommanderView->m_cTipWnd.m_nSearchDict].m_szPath,
				CMyPoint(1, m_pCommanderView->m_cTipWnd.m_nSearchLine),
				0,
				true
			);
		}
		break;
	case IDM_WORDMARKER_TOGGLE:
	{
		CNativeW selected;
		auto& markers = CWordMarker::Instance();
		if (m_pCommanderView->GetSelectionInfo().IsTextSelected() &&
			m_pCommanderView->GetSelectedDataSimple(selected) && selected.GetStringLength() > 0) {
			const std::wstring word(selected.GetStringPtr(), selected.GetStringLength());
			const bool alreadyAdded = std::any_of(markers.Entries().begin(), markers.Entries().end(),
				[&word](const CWordMarker::Entry& entry) { return entry.word == word; });
			if (!alreadyAdded) {
				const auto& colors = GetDocument()->m_cDocType.GetDocumentAttribute().m_ColorInfoArr;
				std::vector<unsigned> palette;
				std::vector<COLORREF> seenColors;
				for (int i = COLORIDX_SEARCH + 1; i <= COLORIDX_SEARCHTAIL; ++i) {
					const auto& attr = colors[i].m_sColorAttr;
					if (attr.m_cTEXT != attr.m_cBACK &&
						std::find(seenColors.begin(), seenColors.end(), attr.m_cBACK) == seenColors.end()) {
						palette.push_back(static_cast<unsigned>(i - COLORIDX_SEARCH));
						seenColors.push_back(attr.m_cBACK);
					}
				}
				markers.Toggle(word, markers.NextColor(palette));
			}
			m_pCommanderView->Redraw();
		}
		break;
	}
	case IDM_WORDMARKER_CLEAR:
		CWordMarker::Instance().ClearFixed();
		m_pCommanderView->Redraw();
		break;

	default:
		if (nId >= IDM_WORDMARKER_REMOVE_BASE && nId < IDM_WORDMARKER_REMOVE_BASE + 32) {
			auto& markers = CWordMarker::Instance();
			const size_t index = nId - IDM_WORDMARKER_REMOVE_BASE;
			if (index < markers.Entries().size()) {
				const auto entry = markers.Entries()[index];
				markers.Toggle(entry.word, entry.color);
				m_pCommanderView->Redraw();
			}
			break;
		}
		if (nId >= IDM_WORDMARKER_COLOR_BASE && nId < IDM_WORDMARKER_COLOR_BASE + 32) {
			auto& markers = CWordMarker::Instance();
			const size_t index = nId - IDM_WORDMARKER_COLOR_BASE;
			if (index < markers.Entries().size()) {
				const auto& colors = GetDocument()->m_cDocType.GetDocumentAttribute().m_ColorInfoArr;
				std::vector<unsigned> palette;
				std::vector<COLORREF> seenColors;
				for (int i = COLORIDX_SEARCH + 1; i <= COLORIDX_SEARCHTAIL; ++i) {
					const auto& attr = colors[i].m_sColorAttr;
					const auto slot = static_cast<unsigned>(i - COLORIDX_SEARCH);
					if (attr.m_cTEXT != attr.m_cBACK &&
						std::find(seenColors.begin(), seenColors.end(), attr.m_cBACK) == seenColors.end()) {
						palette.push_back(slot);
						seenColors.push_back(attr.m_cBACK);
					}
				}
				markers.SetColor(index, markers.NextColor(palette));
				m_pCommanderView->Redraw();
			}
			break;
		}
		if (nId >= IDM_WORDMARKER_PICK_COLOR_BASE && nId < IDM_WORDMARKER_PICK_COLOR_BASE + 32) {
			auto& markers = CWordMarker::Instance();
			const size_t index = nId - IDM_WORDMARKER_PICK_COLOR_BASE;
			if (index < markers.Entries().size()) {
				const auto& colors = GetDocument()->m_cDocType.GetDocumentAttribute().m_ColorInfoArr;
				const unsigned oldCode = markers.Entries()[index].color;
				COLORREF initialColor = RGB(220, 245, 220);
				if (CWordMarker::IsCustomColor(oldCode)) {
					initialColor = static_cast<COLORREF>(CWordMarker::DecodeCustomColor(oldCode));
				} else {
					const int preferred = oldCode > 0 && oldCode <= static_cast<unsigned>(COLORIDX_SEARCHTAIL - COLORIDX_SEARCH)
						? COLORIDX_SEARCH + static_cast<int>(oldCode) : -1;
					if (preferred >= 0 &&
						colors[preferred].m_sColorAttr.m_cTEXT != colors[preferred].m_sColorAttr.m_cBACK) {
						initialColor = colors[preferred].m_sColorAttr.m_cBACK;
					} else {
						for (int color = COLORIDX_SEARCH + 1; color <= COLORIDX_SEARCHTAIL; ++color) {
							if (colors[color].m_sColorAttr.m_cTEXT != colors[color].m_sColorAttr.m_cBACK) {
								initialColor = colors[color].m_sColorAttr.m_cBACK;
								break;
							}
						}
					}
				}
				static COLORREF customColors[16]{};
				CHOOSECOLORW chooser{};
				chooser.lStructSize = sizeof(chooser);
				chooser.hwndOwner = m_pCommanderView->GetHwnd();
				chooser.rgbResult = initialColor;
				chooser.lpCustColors = customColors;
				chooser.Flags = CC_FULLOPEN | CC_RGBINIT;
				if (::ChooseColorW(&chooser)) {
					markers.SetColor(index, CWordMarker::EncodeCustomColor(chooser.rgbResult));
					m_pCommanderView->Redraw();
				}
			}
			break;
		}
		/* コマンドコードによる処理振り分け */
		::PostMessageCmd( GetMainWindow(), WM_COMMAND, MAKELONG( nId, 0 ),  (LPARAM)nullptr );
		break;
	}
	if (CWordMarker::Instance().Generation() != markerGenerationBefore && GetDocument()) {
		// Marker colors are baked into the document layout's color strategy state.
		// A paint-only Redraw leaves old colors visible until that line is rescanned.
		GetDocument()->OnChangeSetting(true, false);
	}
	GetEditWindow()->UpdateMarkerToolbar();
	// Add Start 2026-12-11 Codex: Propagate fixed-marker menu changes to other windows.
	GetEditWindow()->BroadcastFixedMarkers();
	// Add End 2026-12-11 Codex
	return;
}

/* カスタムメニュー表示 */
int CViewCommander::Command_CUSTMENU( int nMenuIdx )
{
	HMENU		hMenu;

	GetEditWindow()->GetMenuDrawer().ResetContents();

	//	Oct. 3, 2001 genta

	if( nMenuIdx < 0 || MAX_CUSTOM_MENU <= nMenuIdx ){
		return 0;
	}
	if( 0 == GetDllShareData().m_Common.m_sCustomMenu.m_nCustMenuItemNumArr[nMenuIdx] ){
		return 0;
	}
	hMenu = ::CreatePopupMenu();
	return m_pCommanderView->CreatePopUpMenuSub( hMenu, nMenuIdx, nullptr, KEYHELP_RMENU_NONE );
}
