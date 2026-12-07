/*! @file */
//2008.XX.XX kobake CShareDataから分離
/*
	Copyright (C) 2008, kobake
	Copyright (C) 2018-2022, Sakura Editor Organization

	SPDX-License-Identifier: Zlib
*/

#include "StdAfx.h"
#include "env/CShareData_IO.h"
#include "doc/CDocTypeSetting.h" // ColorInfo !!
#include "CShareData.h"
#include "util/string_ex2.h"
#include "util/window.h"
#include "view/CEditView.h" // SColorStrategyInfo
#include "view/colors/CColorStrategy.h"
#include "view/colors/CWordMarker.h"
#include "window/EnhancementToolbarSettings.h"
#include "curl/CurlSyntaxCheckService.h"
#include "parse/CSVTableSettings.h"
#include "plugin/CPlugin.h"
#include "uiparts/CMenuDrawer.h"
#include "_main/CCommandLine.h"
#include "_main/CControlProcess.h"
#include "config/app_constants.h"

void ShareData_IO_Sub_LogFont( CDataProfile& cProfile, const WCHAR* pszSecName,
	const WCHAR* pszKeyLf, const WCHAR* pszKeyPointSize, const WCHAR* pszKeyFaceName, LOGFONT& lf, INT& nPointSize );

template <typename T>
void SetValueLimit(T& target, int minval, int maxval)
{
	target = t_max<T>(minval, t_min<T>(maxval, target));
}

template <typename T>
void SetValueLimit(T& target, int maxval)
{
	SetValueLimit( target, 0, maxval );
}

/*!
	入出力に使うINIファイルのパスを取得する
	出力時はマルチユーザー設定を考慮したパスを返す。
	マルチユーザー用のiniファイルが実在する場合はそれを返す。
	上記以外はexeファイルの拡張子をiniに変えたパスを返す。
 */
std::filesystem::path GetIniFileNameForIO(bool bWrite)
{
	const auto iniPath = GetExeFileName().replace_extension(L".ini");
	if (const auto privateIniPath = GetIniFileName();
		bWrite || fexist(privateIniPath.c_str()))
	{
		return privateIniPath;
	}
	return iniPath;
}

/* 共有データのロード */
bool CShareData_IO::LoadShareData()
{
	return ShareData_IO_2( true );
}

/* 共有データの保存 */
void CShareData_IO::SaveShareData()
{
	ShareData_IO_2( false );
}

/*!
	共有データの読み込み/保存 2

	@param[in] bRead true: 読み込み / false: 書き込み
	@return 設定データの読み込み/保存が成功したかどうか

	@date 2004-01-11 D.S.Koba CProfile変更によるコード簡略化
	@date 2005-04-05 D.S.Koba 各セクションの入出力を関数として分離
*/
bool CShareData_IO::ShareData_IO_2( bool bRead )
{
	//MY_RUNNINGTIMER( cRunningTimer, "CShareData_IO::ShareData_IO_2" );
	if (bRead) curlsyntax::SetRealtimeEnabled(false);
	CShareData* pcShare = CShareData::getInstance();

	CDataProfile	cProfile;

	// Feb. 12, 2006 D.S.Koba
	if( bRead ){
		cProfile.SetReadingMode();
	} else {
		cProfile.SetWritingMode();
	}

	WCHAR	szIniFileName[_MAX_PATH + 1];
	const auto iniPath = GetIniFileNameForIO(!bRead);
	::wcsncpy_s(szIniFileName, iniPath.c_str(), _TRUNCATE);

//	MYTRACE( L"Iniファイル処理-1 所要時間(ミリ秒) = %d\n", cRunningTimer.Read() );

	if( bRead ){
		CEditView::SetMaxMultiCursors(CEditView::MAX_MULTI_CURSORS);
		enhancementtoolbar::SetVisibilityMask(enhancementtoolbar::DEFAULT_VISIBILITY_MASK);
		enhancementtoolbar::SetEnabledMask(enhancementtoolbar::DEFAULT_ENABLED_MASK);
		curlsyntax::SetFeatureEnabled(true);
		CEditView::SetRainbowUnmatchedHighlightEnabled(false);
		CEditView::SetRainbowCurrentLevelHighlightEnabled(false);
		CEditView::SetScrollBarMarkerVisibility(CScrollBarMarkerModel::VISIBILITY_MASK);
		for (unsigned kind = 0; kind < CScrollBarMarkerModel::KIND_COUNT; ++kind)
			CEditView::SetScrollBarMarkerColor(kind, 0xffffffffu);
		if( !cProfile.ReadProfile( szIniFileName ) ){
			/* 設定ファイルが存在しない */
			LANGID langId = GetUserDefaultUILanguage();
			// Windowsの表示言語が日本語でない場合は言語設定を英語にする
			if (langId != MAKELANGID( LANG_JAPANESE, SUBLANG_JAPANESE_JAPAN )) {
				DLLSHAREDATA* pShareData = &GetDllShareData();
				wcscpy(pShareData->m_Common.m_sWindow.m_szLanguageDll, L"sakura_lang_en_US.dll");
				cProfile.IOProfileData(L"Common", L"szLanguageDll", StringBufferW(pShareData->m_Common.m_sWindow.m_szLanguageDll));
				std::vector<std::wstring> values;
				pcShare->ConvertLangValues( values, true );
				CSelectLang::ChangeLang( pShareData->m_Common.m_sWindow.m_szLanguageDll );
				pcShare->ConvertLangValues( values, false );
				pcShare->RefreshString();
			}
			return false;
		}
		std::wstring enhancementToolbarVisibility;
		if (cProfile.GetProfileData(L"EnhancementToolbar", L"VisibilityMask", enhancementToolbarVisibility)) {
			try {
				std::size_t parsedLength = 0;
				const auto parsedMask = std::stoul(enhancementToolbarVisibility, &parsedLength);
				if (parsedLength == enhancementToolbarVisibility.size()) {
					enhancementtoolbar::SetVisibilityMask(static_cast<std::uint32_t>(parsedMask));
				}
			} catch (...) { }
		}
		unsigned markerNavigationVisibilityVersion = 0;
		std::wstring markerNavigationVisibilityVersionText;
		if (cProfile.GetProfileData(L"EnhancementToolbar", L"MarkerNavigationVisibilityVersion",
			markerNavigationVisibilityVersionText)) {
			try {
				std::size_t parsedLength = 0;
				const auto parsedVersion = std::stoul(markerNavigationVisibilityVersionText, &parsedLength);
				if (parsedLength == markerNavigationVisibilityVersionText.size())
					markerNavigationVisibilityVersion = static_cast<unsigned>(parsedVersion);
			} catch (...) { }
		}
		if (enhancementtoolbar::NeedsMarkerNavigationVisibilityMigration(markerNavigationVisibilityVersion)) {
			enhancementtoolbar::SetVisible(enhancementtoolbar::Group::MarkerNavigationButtons,
				enhancementtoolbar::IsVisible(enhancementtoolbar::Group::MarkerNavigation));
		}
		std::wstring enhancementFeatureMask;
		if (cProfile.GetProfileData(L"EnhancementFeatures", L"EnabledMask", enhancementFeatureMask)) {
			try {
				std::size_t parsedLength = 0;
				const auto parsedMask = std::stoul(enhancementFeatureMask, &parsedLength);
				if (parsedLength == enhancementFeatureMask.size())
					enhancementtoolbar::SetEnabledMask(static_cast<std::uint32_t>(parsedMask));
			} catch (...) { }
		}
		unsigned enhancementFeatureDefaultsVersion = 0;
		std::wstring enhancementFeatureDefaultsVersionText;
		if (cProfile.GetProfileData(L"EnhancementFeatures", L"DefaultsVersion", enhancementFeatureDefaultsVersionText)) {
			try {
				std::size_t parsedLength = 0;
				const auto parsedVersion = std::stoul(enhancementFeatureDefaultsVersionText, &parsedLength);
				if (parsedLength == enhancementFeatureDefaultsVersionText.size())
					enhancementFeatureDefaultsVersion = static_cast<unsigned>(parsedVersion);
			} catch (...) { }
		}
		if (enhancementtoolbar::NeedsCodeFoldingDefaultMigration(enhancementFeatureDefaultsVersion)) {
			const auto codeFoldingBit = static_cast<std::uint32_t>(enhancementtoolbar::Group::CodeFolding);
			enhancementtoolbar::SetEnabledMask(enhancementtoolbar::GetEnabledMask() & ~codeFoldingBit);
		}
		curlsyntax::SetFeatureEnabled(enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::CurlSyntax));
		std::wstring maxMultiCursorCount;
		if (cProfile.GetProfileData(L"MultiCursor", L"MaxCount", maxMultiCursorCount)) {
			try {
				std::size_t parsedLength = 0;
				const auto parsedCount = std::stoul(maxMultiCursorCount, &parsedLength);
				if (parsedLength == maxMultiCursorCount.size()) {
					CEditView::SetMaxMultiCursors(static_cast<std::size_t>(parsedCount));
				}
			} catch (...) { }
		}
		std::wstring scrollBarMarkerVisibility;
		if (cProfile.GetProfileData(L"ScrollBarMarker", L"VisibilityMask", scrollBarMarkerVisibility)) {
			try {
				std::size_t parsedLength = 0;
				const auto parsedMask = std::stoul(scrollBarMarkerVisibility, &parsedLength);
				if (parsedLength == scrollBarMarkerVisibility.size()) {
					CEditView::SetScrollBarMarkerVisibility(static_cast<unsigned>(parsedMask));
				}
			} catch (...) { }
		}
		std::wstring rainbowUnmatchedHighlight;
		if (cProfile.GetProfileData(L"RainbowBracket", L"HighlightUnmatched", rainbowUnmatchedHighlight)) {
			CEditView::SetRainbowUnmatchedHighlightEnabled(
				rainbowUnmatchedHighlight == L"1" || rainbowUnmatchedHighlight == L"true");
		}
		std::wstring rainbowCurrentLevelHighlight;
		if (cProfile.GetProfileData(L"RainbowBracket", L"HighlightCurrentLevel", rainbowCurrentLevelHighlight)) {
			CEditView::SetRainbowCurrentLevelHighlightEnabled(
				rainbowCurrentLevelHighlight == L"1" || rainbowCurrentLevelHighlight == L"true");
		}
		std::wstring scrollBarMarkerColors;
		if (cProfile.GetProfileData(L"ScrollBarMarker", L"Colors", scrollBarMarkerColors)) {
			size_t begin = 0;
			for (unsigned kind = 0; kind < CScrollBarMarkerModel::KIND_COUNT && begin <= scrollBarMarkerColors.size(); ++kind) {
				const size_t end = scrollBarMarkerColors.find(L',', begin);
				const auto value = scrollBarMarkerColors.substr(begin,
					end == std::wstring::npos ? std::wstring::npos : end - begin);
				try {
					size_t parsedLength = 0;
					const auto parsedColor = std::stoul(value, &parsedLength, 16);
					if (parsedLength == value.size()) CEditView::SetScrollBarMarkerColor(kind, static_cast<unsigned>(parsedColor));
				} catch (...) { }
				if (end == std::wstring::npos) break;
				begin = end + 1;
			}
		}
		std::vector<CWordMarker::Entry> markerEntries;
		CWordMarker::Instance().SetAutomaticEnabled(true);
		CWordMarker::Instance().SetAddedWordCharacters(L"_-");
		std::wstring automaticEnabled;
		if (cProfile.GetProfileData(L"WordMarker", L"AutomaticEnabled", automaticEnabled)) {
			CWordMarker::Instance().SetAutomaticEnabled(automaticEnabled == L"1" || automaticEnabled == L"true");
		}
		std::wstring addedWordCharacters;
		if (cProfile.GetProfileData(L"WordMarker", L"ExtraWordChars", addedWordCharacters)) {
			CWordMarker::Instance().SetAddedWordCharacters(addedWordCharacters);
		}
		std::wstring markerCountValue;
		unsigned markerCount = 0;
		if (cProfile.GetProfileData(L"WordMarker", L"Count", markerCountValue)) {
			try { markerCount = static_cast<unsigned>(std::min<unsigned long>(32, std::stoul(markerCountValue))); } catch (...) { markerCount = 0; }
		}
		for (unsigned i = 0; i < markerCount; ++i) {
			std::wstring value;
			if (!cProfile.GetProfileData(L"WordMarker", std::to_wstring(i), value)) break;
			const auto separator = value.find(L'|');
			if (separator == std::wstring::npos || separator == 0 || separator + 1 >= value.size()) continue;
			try {
				std::wstring enabledValue;
				const bool enabled = !cProfile.GetProfileData(L"WordMarker", L"Enabled" + std::to_wstring(i), enabledValue) || enabledValue != L"0";
				markerEntries.push_back({value.substr(separator + 1), static_cast<unsigned>(std::stoul(value.substr(0, separator))), enabled});
			} catch (...) { }
		}
		CWordMarker::Instance().Load(markerEntries);
		std::wstring curlSyntaxEnabled;
		if (cProfile.GetProfileData(L"CurlSyntaxCheck", L"RealtimeEnabled", curlSyntaxEnabled)) {
			curlsyntax::SetRealtimeEnabled(curlSyntaxEnabled == L"1" || curlSyntaxEnabled == L"true");
		}
		std::wstring curlSyntaxErrorListHeight;
		if (cProfile.GetProfileData(L"CurlSyntaxCheck", L"ErrorListHeight", curlSyntaxErrorListHeight)) {
			try { curlsyntax::SetErrorListHeight(std::stoi(curlSyntaxErrorListHeight)); } catch (...) { }
		}
		auto& csvSettings = csvtable::GetUserSettings();
		csvSettings = {};
		std::wstring csvDelimiter;
		if (cProfile.GetProfileData(L"CSVTable", L"Delimiter", csvDelimiter)) {
			try {
				const auto value = static_cast<unsigned long>(std::stoul(csvDelimiter));
				if (value <= 0xffff && value != L'"' && value != L'\r' && value != L'\n' && value != 0)
					csvSettings.delimiter = static_cast<wchar_t>(value);
			} catch (...) { }
		}
		std::wstring csvAutoDelimiter;
		if (cProfile.GetProfileData(L"CSVTable", L"AutoDetectDelimiter", csvAutoDelimiter)) {
			csvSettings.autoDetectDelimiter = csvAutoDelimiter == L"1" || csvAutoDelimiter == L"true";
		}
		std::wstring csvHeader;
		if (cProfile.GetProfileData(L"CSVTable", L"HasHeader", csvHeader)) {
			csvSettings.hasHeader = csvHeader == L"1" || csvHeader == L"true";
		}
		std::wstring csvColumnWidths;
		if (cProfile.GetProfileData(L"CSVTable", L"ColumnWidths", csvColumnWidths)) {
			for (size_t begin = 0; begin <= csvColumnWidths.size() && csvSettings.columnWidths.size() < 512;) {
				const size_t end = csvColumnWidths.find(L',', begin);
				const std::wstring value = csvColumnWidths.substr(begin,
					end == std::wstring::npos ? std::wstring::npos : end - begin);
				int width = 0;
				try { width = std::stoi(value); } catch (...) { }
				csvSettings.columnWidths.push_back(width >= 24 && width <= 4000 ? width : 0);
				if (end == std::wstring::npos) break;
				begin = end + 1;
			}
		}

		// バージョンアップ時はバックアップファイルを作成する	// 2011.01.28 ryoji
		WCHAR iniVer[256];
		DWORD mH, mL, lH, lL;
		mH = mL = lH = lL = 0;	// ※ 古～い ini だと "szVersion" は無い
		if( cProfile.IOProfileData(L"Other", L"szVersion", StringBufferW(iniVer)) )
			swscanf( iniVer, L"%u.%u.%u.%u", &mH, &mL, &lH, &lL );
		DWORD dwMS = (DWORD)MAKELONG(mL, mH);
		DWORD dwLS = (DWORD)MAKELONG(lL, lH);
		DLLSHAREDATA* pShareData = &GetDllShareData();
		if( pShareData->m_sVersion.m_dwProductVersionMS > dwMS
			|| (pShareData->m_sVersion.m_dwProductVersionMS == dwMS && pShareData->m_sVersion.m_dwProductVersionLS > dwLS) )
		{
			WCHAR szBkFileName[std::size(szIniFileName) + 4];
			::wcsncpy_s(szBkFileName, szIniFileName, _TRUNCATE);
			::wcsncat_s(szBkFileName, L".bak", _TRUNCATE);
			::CopyFile(szIniFileName, szBkFileName, FALSE);
		}
	}
//	MYTRACE( L"Iniファイル処理 0 所要時間(ミリ秒) = %d\n", cRunningTimer.Read() );

	CMenuDrawer* pcMenuDrawer = new CMenuDrawer; // 2010/7/4 Uchi

	if( bRead ){
		DLLSHAREDATA* pShareData = &GetDllShareData();
		cProfile.IOProfileData(L"Common", L"szLanguageDll", StringBufferW(pShareData->m_Common.m_sWindow.m_szLanguageDll));
		CSelectLang::ChangeLang( pShareData->m_Common.m_sWindow.m_szLanguageDll );
		pcShare->RefreshString();
	}

	// Feb. 12, 2006 D.S.Koba
	ShareData_IO_Mru( cProfile );
	ShareData_IO_Keys( cProfile );
	ShareData_IO_Grep( cProfile );
	ShareData_IO_Folders( cProfile );
	ShareData_IO_Cmd( cProfile );
	ShareData_IO_Nickname( cProfile );
	ShareData_IO_Common( cProfile );
	ShareData_IO_Plugin( cProfile, pcMenuDrawer );		// Move here	2010/6/24 Uchi
	ShareData_IO_Toolbar( cProfile, pcMenuDrawer );
	ShareData_IO_CustMenu( cProfile );
	ShareData_IO_Font( cProfile );
	ShareData_IO_KeyBind( cProfile );
	ShareData_IO_Print( cProfile );
	ShareData_IO_Types( cProfile );
	ShareData_IO_KeyWords( cProfile );
	ShareData_IO_Macro( cProfile );
	ShareData_IO_Statusbar( cProfile );		// 2008/6/21 Uchi
	ShareData_IO_MainMenu( cProfile );		// 2010/5/15 Uchi
	ShareData_IO_Other( cProfile );

	delete pcMenuDrawer;					// 2010/7/4 Uchi
	pcMenuDrawer = nullptr;

	if( !bRead ){
		cProfile.SetProfileData(L"EnhancementToolbar", L"VisibilityMask",
			std::to_wstring(enhancementtoolbar::GetVisibilityMask()));
		cProfile.SetProfileData(L"EnhancementToolbar", L"MarkerNavigationVisibilityVersion",
			std::to_wstring(enhancementtoolbar::MARKER_NAVIGATION_VISIBILITY_VERSION));
		cProfile.SetProfileData(L"EnhancementFeatures", L"EnabledMask",
			std::to_wstring(enhancementtoolbar::GetEnabledMask()));
		cProfile.SetProfileData(L"EnhancementFeatures", L"DefaultsVersion",
			std::to_wstring(enhancementtoolbar::DEFAULTS_VERSION));
		const auto& markers = CWordMarker::Instance().Entries();
		for (size_t i = 0; i < markers.size() && i < 32; ++i) {
			cProfile.SetProfileData(L"WordMarker", std::to_wstring(i),
				std::to_wstring(markers[i].color) + L"|" + markers[i].word);
			cProfile.SetProfileData(L"WordMarker", L"Enabled" + std::to_wstring(i), markers[i].enabled ? L"1" : L"0");
		}
		cProfile.SetProfileData(L"WordMarker", L"Count", std::to_wstring(std::min<size_t>(markers.size(), 32)));
		cProfile.SetProfileData(L"WordMarker", L"AutomaticEnabled", CWordMarker::Instance().IsAutomaticEnabled() ? L"1" : L"0");
		cProfile.SetProfileData(L"WordMarker", L"ExtraWordChars", CWordMarker::Instance().AddedWordCharacters());
		cProfile.SetProfileData(L"CurlSyntaxCheck", L"RealtimeEnabled", curlsyntax::IsRealtimePreferenceEnabled() ? L"1" : L"0");
		cProfile.SetProfileData(L"CurlSyntaxCheck", L"ErrorListHeight", std::to_wstring(curlsyntax::GetErrorListHeight()));
		const auto& csvSettings = csvtable::GetUserSettings();
		cProfile.SetProfileData(L"CSVTable", L"Delimiter",
			std::to_wstring(static_cast<unsigned int>(csvSettings.delimiter)));
		cProfile.SetProfileData(L"CSVTable", L"AutoDetectDelimiter", csvSettings.autoDetectDelimiter ? L"1" : L"0");
		cProfile.SetProfileData(L"CSVTable", L"HasHeader", csvSettings.hasHeader ? L"1" : L"0");
		std::wstring csvColumnWidths;
		for (const int width : csvSettings.columnWidths) {
			if (!csvColumnWidths.empty()) csvColumnWidths.push_back(L',');
			csvColumnWidths += std::to_wstring(width);
		}
		cProfile.SetProfileData(L"CSVTable", L"ColumnWidths", csvColumnWidths);
		cProfile.SetProfileData(L"MultiCursor", L"MaxCount", std::to_wstring(CEditView::GetMaxMultiCursors()));
		cProfile.SetProfileData(L"RainbowBracket", L"HighlightUnmatched",
			CEditView::IsRainbowUnmatchedHighlightEnabled() ? L"1" : L"0");
		cProfile.SetProfileData(L"RainbowBracket", L"HighlightCurrentLevel",
			CEditView::IsRainbowCurrentLevelHighlightEnabled() ? L"1" : L"0");
		cProfile.SetProfileData(L"ScrollBarMarker", L"VisibilityMask",
			std::to_wstring(CEditView::GetScrollBarMarkerConfiguredVisibility()));
		std::wstring scrollBarMarkerColors;
		for (unsigned kind = 0; kind < CScrollBarMarkerModel::KIND_COUNT; ++kind) {
			if (!scrollBarMarkerColors.empty()) scrollBarMarkerColors.push_back(L',');
			wchar_t color[9]{};
			swprintf_s(color, L"%08X", CEditView::GetScrollBarMarkerColor(kind));
			scrollBarMarkerColors += color;
		}
		cProfile.SetProfileData(L"ScrollBarMarker", L"Colors", scrollBarMarkerColors);
		// 2014.12.08 sakura.iniの読み取り専用
		if( !GetDllShareData().m_Common.m_sOthers.m_bIniReadOnly ){
			cProfile.WriteProfile( szIniFileName, L" sakura.ini テキストエディタ設定ファイル" );
		}
	}

//	MYTRACE( L"Iniファイル処理 8 所要時間(ミリ秒) = %d\n", cRunningTimer.Read() );
//	MYTRACE( L"Iniファイル処理 所要時間(ミリ秒) = %d\n", cRunningTimerStart.Read() );

	return true;
}

/*!
	@brief 共有データのMruセクションの入出力
	@param[in,out]	cProfile	INIファイル入出力クラス

	@date 2005-04-07 D.S.Koba ShareData_IO_2から分離。読み込み時の初期化を修正
*/
void CShareData_IO::ShareData_IO_Mru( CDataProfile& cProfile )
{
	DLLSHAREDATA* pShare = &GetDllShareData();

	const WCHAR* pszSecName = L"MRU";
	int			i;
	int			nSize;
	EditInfo*	pfiWork;
	WCHAR		szKeyName[64];

	cProfile.IOProfileData( pszSecName, L"_MRU_Counts", pShare->m_sHistory.m_nMRUArrNum );
	SetValueLimit( pShare->m_sHistory.m_nMRUArrNum, MAX_MRU );
	nSize = pShare->m_sHistory.m_nMRUArrNum;
	for( i = 0; i < nSize; ++i ){
		pfiWork = &pShare->m_sHistory.m_fiMRUArr[i];
		if( cProfile.IsReadingMode() ){
			pfiWork->m_nTypeId = -1;
		}
		auto_sprintf( szKeyName, L"MRU[%02d].nViewTopLine", i );
		cProfile.IOProfileData( pszSecName, szKeyName, pfiWork->m_nViewTopLine );
		auto_sprintf( szKeyName, L"MRU[%02d].nViewLeftCol", i );
		cProfile.IOProfileData( pszSecName, szKeyName, pfiWork->m_nViewLeftCol );
		auto_sprintf( szKeyName, L"MRU[%02d].nX", i );
		cProfile.IOProfileData( pszSecName, szKeyName, pfiWork->m_ptCursor.x );
		auto_sprintf( szKeyName, L"MRU[%02d].nY", i );
		cProfile.IOProfileData( pszSecName, szKeyName, pfiWork->m_ptCursor.y );
		auto_sprintf( szKeyName, L"MRU[%02d].nCharCode", i );
		cProfile.IOProfileData(pszSecName, szKeyName, pfiWork->m_nCharCode);
		auto_sprintf( szKeyName, L"MRU[%02d].szPath", i );
		cProfile.IOProfileData(pszSecName, szKeyName, StringBufferW(pfiWork->m_szPath));
		auto_sprintf( szKeyName, L"MRU[%02d].szMark2", i );
		if( !cProfile.IOProfileData(pszSecName, szKey