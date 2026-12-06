/*! @file */
/*
	Copyright (C) 2008, kobake
	Copyright (C) 2018-2022, Sakura Editor Organization

	SPDX-License-Identifier: Zlib
*/
#ifndef SAKURA_CMAINTOOLBAR_FEA7E388_DFEC_4E15_94CC_90A7E779797B_H_
#define SAKURA_CMAINTOOLBAR_FEA7E388_DFEC_4E15_94CC_90A7E779797B_H_
#pragma once

#include "recent/CRecentSearch.h"
#include "window/EnhancementToolbarSettings.h"
#include <vector>

class CEditWnd;
class CImageListMgr;

class CMainToolBar{
public:
	CMainToolBar(CEditWnd* pOwner);

	void Create( CImageListMgr* pcIcons );

	//作成・破棄
	void CreateToolBar( void );		//!< ツールバー作成
	void DestroyToolBar( void );	//!< ツールバー破棄

	//メッセージ
	bool EatMessage(MSG* msg);		//!< メッセージ処理。なんか処理したなら true を返す。
	void ProcSearchBox( MSG* );		//!< 検索コンボボックスのメッセージ処理

	//イベント
	void OnToolbarTimer( void );	//!< タイマーの処理 20060128 aroka
	void UpdateToolbar( void );		//!< ツールバーの表示を更新する		// 2008.09.23 nasukoji

	//共有データとの同期
	void AcceptSharedSearchKey();

	//取得
	HWND GetToolbarHwnd() const{ return m_hwndToolBar; }
	HWND GetRebarHwnd() const{ return m_hwndReBar; }
	HWND GetSearchHwnd() const{ return m_hwndSearchBox; }
	bool GetEnhancementTooltipText(HWND hwndTooltip, UINT_PTR idFrom, WCHAR* buffer, size_t bufferSize) const;
	bool HandleEnhancementToolbarNotify(NMHDR* header, LRESULT* result);
	bool HandleEnhancementToolbarDrawItem(DRAWITEMSTRUCT* drawItem);
	size_t GetSearchKey(std::wstring& buffer); //!< 検索キーを取得。戻り値は検索キーの文字数。

	//操作
	void SetFocusSearchBox( void ) const;		/* ツールバー検索ボックスへフォーカスを移動 */	// 2006.06.04 yukihane

private:
	static LRESULT CALLBACK ToolBarWndProc( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData );
	void RefreshMarkerControls();
	void RefreshCurlSyntaxControl();
	void LoadEnhancementToolbarSettings();
	void ApplyEnhancementToolbarVisibility(enhancementtoolbar::Group group, bool visible);
	void UpdateMarkerVisibility();
	void LayoutMarkerControls();
	void ShowEnhancementToolbarMenu(POINT clientPoint);
	void HandleMarkerControl(UINT controlId);
	void HandleMarkerColorChange(UINT controlId);
	void ShowCSVOptionsMenu();

	CEditWnd*	m_pOwner;
	HWND		m_hwndToolBar = nullptr;

	//子ウィンドウ
	HWND		m_hwndReBar = nullptr;		//!< Rebar ウィンドウ	//@@@ 2006.06.17 ryoji
	HWND		m_hwndSearchBox = nullptr;	//!< 検索コンボボックス
	HWND		m_hwndEnhancementToolBar = nullptr;
	HIMAGELIST	m_hEnhancementImageList = nullptr;
	int		m_nEnhancementMarkerStart = -1;
	bool		m_bLayingOutMarkerControls = false;
	std::vector<int>		m_markerButtonWidths;
	int		m_markerAutoButtonWidth = 0;
	int		m_markerClearButtonWidth = 0;
	int		m_markerOverflowButtonWidth = 0;
	int		m_nLastMarkerAvailableWidth = -1;
	size_t		m_nVisibleMarkerCount = static_cast<size_t>(-1);
	std::wstring	m_markerOverflowLabel;
	COLORREF	m_markerAutoColor = 0;
	bool		m_bCurlSyntaxControlInitialized = false;
	bool		m_bEnhancementToolbarSettingsLoaded = false;
	bool		m_bCurlSyntaxSupported = false;
	bool		m_bCurlSyntaxEnabled = false;
	std::vector<std::wstring>		m_markerButtonWords;
	std::vector<COLORREF>		m_markerButtonBackColors;
	std::vector<bool>		m_markerButtonEnabled;
	std::wstring		m_markerAutoWord;
	bool		m_markerAutoButtonVisible = false;

	//フォント
	HFONT		m_hFontSearchBox = nullptr;	//!< 検索コンボボックスのフォント

	CRecentSearch			m_cRecentSearch;
	CImageListMgr*			m_pcIcons = nullptr;
	HIMAGELIST				m_hImageList = nullptr;
	HIMAGELIST				m_hDisabledImageList = nullptr;
};
#endif /* SAKURA_CMAINTOOLBAR_FEA7E388_DFEC_4E15_94CC_90A7E779797B_H_ */
