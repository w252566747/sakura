/*! @file */
/*
	Copyright (C) 2008, kobake
	Copyright (C) 2018-2022, Sakura Editor Organization

	SPDX-License-Identifier: Zlib
*/

#include "StdAfx.h"
#include "CEditView_Paint.h"
#include "window/CEditWnd.h"
#include "doc/CEditDoc.h"
#include "types/CTypeSupport.h"
#include "window/EnhancementToolbarSettings.h"
#include <algorithm>

namespace {
RECT GetRainbowBracketPairDirtyRect( const RECT& box, int areaLeft, int areaRight )
{
	return RECT{ areaLeft, box.top - DpiScaleY(2), areaRight, box.bottom + DpiScaleY(2) };
}
}

// -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- //
//                           括弧                              //
// -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- -- //

/*!
	@date 2003/02/18 ai
	@param flag [in] モード(true:登録, false:解除)
*/
void CEditView::SetBracketPairPos( bool flag )
{
	int	mode;

	// 03/03/06 ai すべて置換、すべて置換後のUndo&Redoがかなり遅い問題に対応
	if( m_bDoing_UndoRedo || !GetDrawSwitch() ){
		if( m_bRainbowBracketPairBoxDrawn ){
			const RECT dirtyRect = GetRainbowBracketPairDirtyRect( m_rcRainbowBracketPairBox,
				GetTextArea().GetAreaLeft(), GetTextArea().GetAreaRight() );
			::InvalidateRect( GetHwnd(), &dirtyRect, FALSE );
			m_bRainbowBracketPairBoxDrawn = false;
		}
		return;
	}

	const bool rainbowEnabled = enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::RainbowBracket)
		&& m_pTypeData->m_ColorInfoArr[COLORIDX_RAINBOW_BRACKET_ENABLE].m_bDisp;
	const auto& rainbowOptions = m_pTypeData->m_ColorInfoArr[COLORIDX_RAINBOW_BRACKET_ENABLE].m_sFontAttr;
	const bool nativePairEnabled = m_pTypeData->m_ColorInfoArr[COLORIDX_BRACKET_PAIR].m_bDisp;
	const bool rainbowPairEnabled = rainbowEnabled && rainbowOptions.m_bBoldFont;
	const bool rainbowGuideEnabled = rainbowEnabled && rainbowOptions.m_bUnderLine;
	const bool rainbowCurrentLevelEnabled = rainbowEnabled && IsRainbowCurrentLevelHighlightEnabled();
	if (flag) SetCurrentRainbowBracketLevel(-1);
	if( !nativePairEnabled && !rainbowEnabled && !rainbowCurrentLevelEnabled ){
		if( flag ){
			m_ptBracketPairPos_PHY.Set(CLogicInt(-1), CLogicInt(-1));
			m_ptBracketCaretPos_PHY.Set(CLogicInt(-1), CLogicInt(-1));
		}
		return;
	}

	// 対括弧の検索&登録
	/*
	bit0(in)  : 表示領域外を調べるか？ 0:調べない  1:調べる
	bit1(in)  : 前方文字を調べるか？   0:調べない  1:調べる
	bit2(out) : 見つかった位置         0:後ろ      1:前
	*/
	mode = 2;

	CLayoutPoint ptColLine;

	if( flag && !GetSelectionInfo().IsTextSelected() && !GetSelectionInfo().m_bDrawSelectArea
		&& SearchBracket( GetCaret().GetCaretLayoutPos(), &ptColLine, &mode ) )
	{
		// 登録指定(flag=true)			&&
		// テキストが選択されていない	&&
		// 選択範囲を描画していない		&&
		// 対応する括弧が見つかった		場合
		if ( ( ptColLine.x >= GetTextArea().GetViewLeftCol() ) && ( ptColLine.x <= GetTextArea().GetRightCol() )
			&& ( ptColLine.y >= GetTextArea().GetViewTopLine() ) && ( ptColLine.y <= GetTextArea().GetBottomLine() ) )
		{
			// 表示領域内の場合

			// レイアウト位置から物理位置へ変換(強調表示位置を登録)
			m_pcEditDoc->m_cLayoutMgr.LayoutToLogic( ptColLine, &m_ptBracketPairPos_PHY );
			m_ptBracketCaretPos_PHY.y = GetCaret().GetCaretLogicPos().y;
			if( 0 == ( mode & 4 ) ){
				// カーソルの後方文字位置
				m_ptBracketCaretPos_PHY.x = GetCaret().GetCaretLogicPos().x;
			}else{
				// カーソルの前方文字位置
				m_ptBracketCaretPos_PHY.x = GetCaret().GetCaretLogicPos().x - 1;
			}
			if( rainbowEnabled ){
				auto getRainbowBracket = [&](const CLogicPoint& pt, SRainbowBracketMark* mark, wchar_t* bracket) {
					if (m_pcEditDoc->m_cLayoutMgr.IsDisplayHiddenLine(pt.y)) return false;
					CLayoutPoint layoutPos;
					m_pcEditDoc->m_cLayoutMgr.LogicToLayout( pt, &layoutPos, CLayoutInt(0), false );
					const CLayout* layout = nullptr;
					CLogicInt lineLength;
					const wchar_t* line = m_pcEditDoc->m_cLayoutMgr.GetLineStr( layoutPos.GetY2(), &lineLength, &layout );
					if( !line || !layout ){
						return false;
					}
					const CLogicInt localPos = pt.x - layout->GetLogicOffset();
					if( localPos < 0 || localPos >= lineLength ||
						!layout->GetRainbowBracketMark( static_cast<int>(pt.x), mark ) ){
						return false;
					}
					*bracket = line[localPos];
					return true;
				};
				SRainbowBracketMark pairMark;
				SRainbowBracketMark caretMark;
				wchar_t pairBracket = 0;
				wchar_t caretBracket = 0;
				const bool havePair = getRainbowBracket( m_ptBracketPairPos_PHY, &pairMark, &pairBracket );
				const bool haveCaret = getRainbowBracket( m_ptBracketCaretPos_PHY, &caretMark, &caretBracket );
				const bool matchingRainbowPair = havePair && haveCaret &&
					IsMatchingRainbowBracketPair(pairMark, pairBracket, caretMark, caretBracket);
				// SearchBracket already found the counterpart. A missing rainbow cache
				// mark must not discard that valid pair position; drawing can fall back
				// to these coordinates while omitting level-specific decoration.
				if (matchingRainbowPair && rainbowCurrentLevelEnabled)
					SetCurrentRainbowBracketLevel(static_cast<int>(caretMark.level));
			}
			return;
		}
	}

	// 括弧の強調表示位置情報初期化
	m_ptBracketPairPos_PHY.Set(CLogicInt(-1), CLogicInt(-1));
	m_ptBracketCaretPos_PHY.Set(CLogicInt(-1), CLogicInt(-1));

	return;
}

/*!
	対括弧の強調表示
	@date 2002/09/18 ai
	@date 2003/02/18 ai 再描画対応の為大改造
*/
void CEditView::DrawBracketPair( bool bDraw )
{
	auto rectContains = [](const RECT& outer, const RECT& inner) {
		return outer.left <= inner.left && outer.top <= inner.top &&
			outer.right >= inner.right && outer.bottom >= inner.bottom;
	};
	auto drawRainbowPairBox = [this]( const RECT& box ) {
		HDC hdc = ::GetDC( GetHwnd() );
		if( !hdc ) return false;
		const int saved = ::SaveDC( hdc );
		if( !saved ){
			::ReleaseDC( GetHwnd(), hdc );
			return false;
		}
		::IntersectClipRect( hdc, GetTextArea().GetAreaLeft(), GetTextArea().GetAreaTop(),
			GetTextArea().GetAreaRight(), GetTextArea().GetAreaBottom() );
		if( m_bBracketPairPaintInProgress ){
			::IntersectClipRect( hdc, m_rcBracketPairPaintArea.left, m_rcBracketPairPaintArea.top,
				m_rcBracketPairPaintArea.right, m_rcBracketPairPaintArea.bottom );
		}
		HPEN pen = ::CreatePen( PS_SOLID, DpiScaleX(2), RGB(0, 0, 0) );
		if( !pen ){
			::RestoreDC( hdc, saved );
			::ReleaseDC( GetHwnd(), hdc );
			return false;
		}
		HGDIOBJ oldPen = ::SelectObject( hdc, pen );
		HGDIOBJ oldBrush = ::SelectObject( hdc, ::GetStockObject(NULL_BRUSH) );
		const int oldRop = ::SetROP2( hdc, R2_COPYPEN );
		::Rectangle( hdc, box.left, box.top, box.right, box.bottom );
		::SetROP2( hdc, oldRop );
		::SelectObject( hdc, oldBrush );
		::SelectObject( hdc, oldPen );
		::DeleteObject( pen );
		::RestoreDC( hdc, saved );
		::ReleaseDC( GetHwnd(), hdc );
		return true;
	};
	auto invalidateRainbowPairBox = [this]() {
		if( !m_bRainbowBracketPairBoxDrawn ) return;
		const RECT dirtyRect = GetRainbowBracketPairDirtyRect( m_rcRainbowBracketPairBox,
				GetTextArea().GetAreaLeft(), GetTextArea().GetAreaRight() );
		m_bRainbowBracketPairBoxDrawn = false;
		::InvalidateRect( GetHwnd(), &dirtyRect, FALSE );
	};

	// Outside a paint pass, ask the normal paint pipeline to erase the old box.
	// During paint, the update region itself erases it; retain the cached state
	// when this paint does not cover the old box.
	if( m_bRainbowBracketPairBoxDrawn ){
		if( m_bBracketPairPaintInProgress &&
			rectContains( m_rcBracketPairPaintArea, m_rcRainbowBracketPairBox ) )
			m_bRainbowBracketPairBoxDrawn = false;
		else
			invalidateRainbowPairBox();
	}

	// 03/03/06 ai すべて置換、すべて置換後のUndo&Redoがかなり遅い問題に対応
	if( m_bDoing_UndoRedo || !GetDrawSwitch() ){
		return;
	}
	const bool rainbowEnabled = enhancementtoolbar::IsEnabled(enhancementtoolbar::Group::RainbowBracket)
		&& m_pTypeData->m_ColorInfoArr[COLORIDX_RAINBOW_BRACKET_ENABLE].m_bDisp;
	const auto& rainbowOptions = m_pTypeData->m_ColorInfoArr[COLORIDX_RAINBOW_BRACKET_ENABLE].m_sFontAttr;
	const bool nativePairEnabled = m_pTypeData->m_ColorInfoArr[COLORIDX_BRACKET_PAIR].m_bDisp;
	const bool rainbowPairEnabled = rainbowEnabled && rainbowOptions.m_bBoldFont;
	const bool rainbowGuideEnabled = rainbowEnabled && rainbowOptions.m_bUnderLine;
	const bool highlightPair = nativePairEnabled || rainbowPairEnabled;
	// Caret transitions can leave a GDI frame behind after a partial/reentrant
	// paint. Repaint the full editor client once outside WM_PAINT so stale frames
	// from any previous pair are erased before the newly resolved pair is drawn.
	if( !bDraw && rainbowEnabled && !m_bBracketPairPaintInProgress ){
		::InvalidateRect( GetHwnd(), nullptr, FALSE );
		m_bRainbowBracketPairBoxDrawn = false;
	}
	if( !highlightPair && !rainbowEnabled ){
		invalidateRainbowPairBox();
		return;
	}

	// 括弧の強調表示位置が未登録の場合は終了
	if( m_ptBracketPairPos_PHY.HasNegative() || m_ptBracketCaretPos_PHY.HasNegative() ){
		invalidateRainbowPairBox();
		return;
	}

	// 描画指定(bDraw=true)				かつ
	// ( テキストが選択されている		又は
	//   選択範囲を描画している			又は
	//   フォーカスを持っていない		又は
	//   アクティブなペインではない )	場合は終了
	if( bDraw
	 &&( GetSelectionInfo().IsTextSelected() || GetSelectionInfo().m_bDrawSelectArea || !m_bDrawBracketPairFlag
	 || ( GetEditWnd().GetActivePane() != m_nMyIndex ) ) ){
		invalidateRainbowPairBox();
		return;
	}

	CGraphics gr(::GetDC(GetHwnd()));
	bool bCaretChange = false;
	bool rainbowPairBoxFound = false;
	gr.SetTextBackTransparent(true);

	for( int i = 0; highlightPair && i < 2; i++ )
	{
		// i=0:対括弧,i=1:カーソル位置の括弧
		// 2011.11.23 ryoji 対括弧 -> カーソル位置の括弧 の順に処理順序を変更
		//   ＃ { と } が異なる行にある場合に { を BS で消すと } の強調表示が解除されない問題（Wiki BugReport/89）の対策
		//   ＃ この順序変更によりカーソル位置が括弧でなくなっていても対括弧があれば対括弧側の強調表示は解除される

		CLayoutPoint	ptColLine;

		if( i == 0 ){
			if (m_pcEditDoc->m_cLayoutMgr.IsDisplayHiddenLine(m_ptBracketPairPos_PHY.y)) continue;
			m_pcEditDoc->m_cLayoutMgr.LogicToLayout( m_ptBracketPairPos_PHY, &ptColLine, CLayoutInt(0), false );
		}else{
			if (m_pcEditDoc->m_cLayoutMgr.IsDisplayHiddenLine(m_ptBracketCaretPos_PHY.y)) continue;
			m_pcEditDoc->m_cLayoutMgr.LogicToLayout( m_ptBracketCaretPos_PHY, &ptColLine, CLayoutInt(0), false );
		}

		if ( ( ptColLine.x >= GetTextArea().GetViewLeftCol() ) && ( ptColLine.x <= GetTextArea().GetRightCol() )
			&& ( ptColLine.y >= GetTextArea().GetViewTopLine() ) && ( ptColLine.y <= GetTextArea().GetBottomLine() ) )
		{	// 表示領域内の場合
			if( !bDraw && GetSelectionInfo().m_bDrawSelectArea && ( 0 == IsCurrentPositionSelected( ptColLine ) ) )
			{	// 選択範囲描画済みで消去対象の括弧が選択範囲内の場合
				continue;
			}
			const CLayout* pcLayout;
			CLogicInt		nLineLen;
			const wchar_t*	pLine = m_pcEditDoc->m_cLayoutMgr.GetLineStr( ptColLine.GetY2(), &nLineLen, &pcLayout );
			if( pLine )
			{
				EColorIndexType		nColorIndex;
				bool hasRainbowBracketForeColor = false;
				COLORREF rainbowBracketForeColor = 0;
				CLogicInt	OutputX = LineColumnToIndex( pcLayout, ptColLine.GetX2() );
				if( bDraw )	{
					nColorIndex = COLORIDX_BRACKET_PAIR;
					if( rainbowEnabled ){
						DispPos _sPos(0,0);
						SColorStrategyInfo _sInfo;
						_sInfo.m_pDispPos = &_sPos;
						_sInfo.m_pcView = this;
						const CColor3Setting cColor = GetColorIndex( pcLayout, ptColLine.GetY2(), OutputX, &_sInfo );
						hasRainbowBracketForeColor = cColor.hasDirectTextForeColor;
						rainbowBracketForeColor = cColor.directTextForeColor;
					}
				}
				else{
					if( IsBracket( pLine, OutputX, CLogicInt(1) ) ){
						DispPos _sPos(0,0); // 注意：この値はダミー。CheckChangeColorでの参照位置は不正確
						SColorStrategyInfo _sInfo;
						SColorStrategyInfo* pInfo = &_sInfo;
						pInfo->m_pDispPos = &_sPos;
						pInfo->m_pcView = this;

						// 03/10/24 ai 折り返し行のColorIndexが正しく取得できない問題に対応
						// 2009.02.07 ryoji GetColorIndex に渡すインデックスの仕様変更（元はこっちの仕様だった模様）
						CColor3Setting cColor = GetColorIndex( pcLayout, ptColLine.GetY2(), OutputX, pInfo );
						nColorIndex = cColor.eColorIndex2;
						hasRainbowBracketForeColor = cColor.hasDirectTextForeColor;
						rainbowBracketForeColor = cColor.directTextForeColor;
					}
					else{
						SetBracketPairPos( false );
						break;
					}
				}
				CTypeSupport    cCuretLineBg(this,COLORIDX_CARETLINEBG);
				EColorIndexType nColorIndexBg = (cCuretLineBg.IsDisp() && ptColLine.GetY2() == GetCaret().GetCaretLayoutPos().GetY2()
					? COLORIDX_CARETLINEBG
					: CTypeSupport(this,COLORIDX_EVENLINEBG).IsDisp() && ptColLine.GetY2() % 2 == 1
						? COLORIDX_EVENLINEBG
						: COLORIDX_TEXT);
				// 03/03/03 ai カーソルの左に括弧があり括弧が強調表示されている状態でShift+←で選択開始すると
				//             選択範囲内に反転表示されない部分がある問題の修正
				CLayoutInt caretX = GetCaret().GetCaretLayoutPos().GetX2();
				bool bCaretHide = (!bCaretChange && (ptColLine.x == caretX || ptColLine.x + 1 == caretX) && GetCaret().GetCaretShowFlag());
				if( bCaretHide ){
					bCaretChange = true;
					GetCaret().HideCaret_( GetHwnd() );	// キャレットが一瞬消えるのを防止
				}
				{
					int nWidth  = GetTextMetrics().GetHankakuDx();
					int nHeight = GetTextMetrics().GetHankakuDy();
					int nLeft = (GetTextArea().GetDocumentLeftClientPointX()) + GetTextMetrics().GetCharPxWidth(ptColLine.x);
					int nTop  = (Int)( ptColLine.GetY2() - GetTextArea().GetViewTopLine() ) * nHeight + GetTextArea().GetAreaTop();
					CLayoutXInt charsWidth = m_pcEditDoc->m_cLayoutMgr.GetLayoutXOfChar(pLine, nLineLen, OutputX);

					//色設定
					CTypeSupport cTextType(this,COLORIDX_TEXT);
					cTextType.SetGraphicsState_WhileThisObj(gr);
					// 2013.05.24 背景色がテキストの背景色と同じならカーソル行の背景色を適用
					CTypeSupport cColorIndexType(this,nColorIndex);
					CTypeSupport cColorIndexBgType(this,nColorIndexBg);
					CTypeSupport* pcColorBack = &cColorIndexType;
					if( cColorIndexType.GetBackColor() == cTextType.GetBackColor() && nColorIndexBg != COLORIDX_TEXT ){
						pcColorBack = &cColorIndexBgType;
					}

					SetCurrentColor( gr, nColorIndex, nColorIndex, nColorIndexBg, false, 0,
						hasRainbowBracketForeColor, rainbowBracketForeColor, hasRainbowBracketForeColor );
					bool bTrans = false;
					// DEBUG_TRACE( L"DrawBracket %d %d " , ptColLine.y, ptColLine.x );
					if( IsBkBitmap() &&
							cTextType.GetBackColor() == pcColorBack->GetBackColor() ){
						bTrans = true;
						RECT rcChar;
						rcChar.left  = nLeft;
						rcChar.top = nTop;
						rcChar.right = nLeft + GetTextMetrics().GetCharPxWidth(charsWidth);
						rcChar.bottom = nTop + nHeight;
						HDC hdcBgImg = ::CreateCompatibleDC(gr);
						HBITMAP hBmpOld = (HBITMAP)::SelectObject(hdcBgImg, m_pcEditDoc->m_hBackImg);
						DrawBackImage(gr, rcChar, hdcBgImg);
						::SelectObject(hdcBgImg, hBmpOld);
						::DeleteDC(hdcBgImg);
					}
					DispPos sPos(nWidth, nHeight);
					sPos.InitDrawPos(CMyPoint(nLeft, nTop));
					GetTextDrawer().DispText(gr, &sPos, 0, &pLine[OutputX], 1, bTrans);
					GetTextDrawer().DispNoteLine(gr, nTop, nTop + nHeight, nLeft, nLeft + (Int)charsWidth * nWidth);
					// 2006.04.30 Moca 対括弧の縦線対応
					GetTextDrawer().DispVerticalLines(gr, nTop, nTop + nHeight, ptColLine.x, ptColLine.x + charsWidth); //※括弧が全角幅である場合を考慮
					cTextType.RewindGraphicsState(gr);
				}

				if( ( GetEditWnd().GetActivePane() == m_nMyIndex )
					&& ( ( ptColLine.y == GetCaret().GetCaretLayoutPos().GetY() ) || ( ptColLine.y - 1 == GetCaret().GetCaretLayoutPos().GetY() ) ) ){	// 03/02/27 ai 行の間隔が"0"の時にアンダーラインが欠ける事がある為修正
					GetCaret().m_cUnderLine.CaretUnderLineON( true, false );
				}
			}
		}
	}

	// Draw a reversible dotted guide between the matching code brackets. The cached
	// rainbow marks ensure strings and comments cannot become either endpoint.
	if( rainbowEnabled ){
		auto getBracketInfo = [&](const CLogicPoint& logicPos, CLayoutPoint* layoutPos,
			SRainbowBracketMark* mark, wchar_t* bracket) {
			if (m_pcEditDoc->m_cLayoutMgr.IsDisplayHiddenLine(logicPos.y)) return false;
			m_pcEditDoc->m_cLayoutMgr.LogicToLayout( logicPos, layoutPos, CLayoutInt(0), false );
			const CLayout* layout = nullptr;
			CLogicInt lineLength;
			const wchar_t* line = m_pcEditDoc->m_cLayoutMgr.GetLineStr( layoutPos->GetY2(), &lineLength, &layout );
			if( !line || !layout ) return false;
			const CLogicInt localPos = logicPos.x - layout->GetLogicOffset();
			if( localPos < 0 || localPos >= lineLength ||
				!layout->GetRainbowBracketMark( static_cast<int>(logicPos.x), mark ) ) return false;
			*bracket = line[localPos];
			return true;
		};

		CLayoutPoint caretLayout;
		CLayoutPoint pairLayout;
		SRainbowBracketMark caretMark;
		SRainbowBracketMark pairMark;
		wchar_t caretBracket = 0;
		wchar_t pairBracket = 0;
		if( getBracketInfo( m_ptBracketCaretPos_PHY, &caretLayout, &caretMark, &caretBracket ) &&
			getBracketInfo( m_ptBracketPairPos_PHY, &pairLayout, &pairMark, &pairBracket ) &&
			IsMatchingRainbowBracketPair(caretMark, caretBracket, pairMark, pairBracket) ){
			if( pairLayout.GetX2() >= GetTextArea().GetViewLeftCol() &&
				pairLayout.GetX2() <= GetTextArea().GetRightCol() &&
				pairLayout.GetY2() >= GetTextArea().GetViewTopLine() &&
				pairLayout.GetY2() <= GetTextArea().GetBottomLine() ){
				const CLayout* pairLineLayout = nullptr;
				CLogicInt pairLineLength;
				const wchar_t* pairLine = m_pcEditDoc->m_cLayoutMgr.GetLineStr(
					pairLayout.GetY2(), &pairLineLength, &pairLineLayout);
				if( pairLine && pairLineLayout ){
					const CLogicInt pairCharacterIndex = LineColumnToIndex(pairLineLayout, pairLayout.GetX2());
					if( pairCharacterIndex >= 0 && pairCharacterIndex < pairLineLength ){
						const CLayoutXInt pairCharacterWidth = m_pcEditDoc->m_cLayoutMgr.GetLayoutXOfChar(
							pairLine, pairLineLength, pairCharacterIndex);
						const int width = GetTextMetrics().GetCharPxWidth(pairCharacterWidth);
						const int height = GetTextMetrics().GetHankakuDy();
						if( width > 0 && height > 2 ){
							const int left = GetTextArea().GetDocumentLeftClientPointX() +
								GetTextMetrics().GetCharPxWidth(pairLayout.GetX2()) - 1;
							const int top = GetTextArea().GetAreaTop() +
								(Int)(pairLayout.GetY2() - GetTextArea().GetViewTopLine()) * height + 1;
							const RECT box{ left, top, left + width + 2, top + height - 2 };
							if( bDraw ){
								rainbowPairBoxFound = true;
								const bool boxChanged = !m_bRainbowBracketPairBoxDrawn ||
									m_rcRainbowBracketPairBox.left != box.left ||
									m_rcRainbowBracketPairBox.top != box.top ||
									m_rcRainbowBracketPairBox.right != box.right ||
									m_rcRainbowBracketPairBox.bottom != box.bottom;
								if( boxChanged ){
									if( m_bRainbowBracketPairBoxDrawn ) invalidateRainbowPairBox();
									m_rcRainbowBracketPairBox = box;
								}
				if( m_bBracketPairPaintInProgress ){
					RECT paintIntersection{};
					if( ::IntersectRect( &paintIntersection, &m_rcBracketPairPaintArea, &box ) ){
						m_bRainbowBracketPairBoxDrawn = drawRainbowPairBox( box );
					}else{
						const RECT dirtyRect = GetRainbowBracketPairDirtyRect( box,
							GetTextArea().GetAreaLeft(), GetTextArea().GetAreaRight() );
						::InvalidateRect( GetHwnd(), &dirtyRect, FALSE );
						m_bRainbowBracketPairBoxDrawn = false;
					}
				}else if( boxChanged || !m_bRainbowBracketPairBoxDrawn ){
									// Invalidate old and new regions outside WM_PAINT. The frame is
									// drawn only after the text repaint has erased stale pixels.
									const RECT dirtyRect = GetRainbowBracketPairDirtyRect( box,
										GetTextArea().GetAreaLeft(), GetTextArea().GetAreaRight() );
										::InvalidateRect( GetHwnd(), &dirtyRect, FALSE );
									m_bRainbowBracketPairBoxDrawn = false;
								}
							}
							}
						}
					}
				}
			const bool caretOpens = caretBracket == L'(' || caretBracket == L'[' || caretBracket == L'{';
			const bool pairOpens = pairBracket == L'(' || pairBracket == L'[' || pairBracket == L'{';
			if( caretOpens != pairOpens ){
				const CLayoutPoint& openLayout = caretOpens ? caretLayout : pairLayout;
				const CLayoutPoint& closeLayout = caretOpens ? pairLayout : caretLayout;
				if( openLayout.GetY2() < closeLayout.GetY2() ){
					const int rowHeight = GetTextMetrics().GetHankakuDy();
					const int viewTop = GetTextArea().GetViewTopLine();
					const int openY = GetTextArea().GetAreaTop() + (Int)(openLayout.GetY2() - viewTop) * rowHeight;
					const int closeY = GetTextArea().GetAreaTop() + (Int)(closeLayout.GetY2() - viewTop) * rowHeight;
					const int top = (std::max)(GetTextArea().GetAreaTop(), openY + rowHeight);
					const int bottom = (std::min)(GetTextArea().GetAreaBottom(), closeY);
					const int x = GetTextArea().GetDocumentLeftClientPointX() +
						GetTextMetrics().GetCharPxWidth(openLayout.GetX2()) + GetTextMetrics().GetHankakuDx() / 2;
					if( rainbowGuideEnabled && top < bottom ){
						const COLORREF guideColor = m_pTypeData->m_ColorInfoArr[
							COLORIDX_RAINBOW_BRACKET1 + caretMark.level % CBracketNestingState::COLOR_COUNT
						].m_sColorAttr.m_cTEXT;
						const int saved = ::SaveDC( gr );
						::IntersectClipRect( gr, GetTextArea().GetAreaLeft(), GetTextArea().GetAreaTop(),
							GetTextArea().GetAreaRight(), GetTextArea().GetAreaBottom() );
						HPEN pen = ::CreatePen( PS_DOT, 1, guideColor );
						HGDIOBJ oldPen = ::SelectObject( gr, pen );
						const int oldRop = ::SetROP2( gr, R2_NOTXORPEN );
						::MoveToEx( gr, x, top, nullptr );
						::LineTo( gr, x, bottom );
						::SetROP2( gr, oldRop );
						::SelectObject( gr, oldPen );
						::DeleteObject( pen );
						::RestoreDC( gr, saved );
					}
				}
			}
		}
	}
	// SearchBracket is the editor's canonical pair resolver. Use its stored
	// counterpart as a fallback if the rainbow layout cache has not attached
	// pair metadata to one of the two bracket marks yet.
	if( rainbowEnabled && bDraw && !rainbowPairBoxFound &&
		!m_ptBracketPairPos_PHY.HasNegative() &&
		!m_pcEditDoc->m_cLayoutMgr.IsDisplayHiddenLine(m_ptBracketPairPos_PHY.y) ){
		CLayoutPoint pairLayout;
		m_pcEditDoc->m_cLayoutMgr.LogicToLayout(m_ptBracketPairPos_PHY, &pairLayout, CLayoutInt(0), false);
		if( pairLayout.GetX2() >= GetTextArea().GetViewLeftCol() &&
			pairLayout.GetX2() <= GetTextArea().GetRightCol() &&
			pairLayout.GetY2() >= GetTextArea().GetViewTopLine() &&
			pairLayout.GetY2() <= GetTextArea().GetBottomLine() ){
			const CLayout* pairLineLayout = nullptr;
			CLogicInt pairLineLength;
			const wchar_t* pairLine = m_pcEditDoc->m_cLayoutMgr.GetLineStr(
				pairLayout.GetY2(), &pairLineLength, &pairLineLayout);
			if( pairLine && pairLineLayout ){
				const CLogicInt pairCharacterIndex = LineColumnToIndex(pairLineLayout, pairLayout.GetX2());
				if( pairCharacterIndex >= 0 && pairCharacterIndex < pairLineLength ){
					const CLayoutXInt pairCharacterWidth = m_pcEditDoc->m_cLayoutMgr.GetLayoutXOfChar(
						pairLine, pairLineLength, pairCharacterIndex);
					const int width = GetTextMetrics().GetCharPxWidth(pairCharacterWidth);
					const int height = GetTextMetrics().GetHankakuDy();
					if( width > 0 && height > 2 ){
						const int left = GetTextArea().GetDocumentLeftClientPointX() +
							GetTextMetrics().GetCharPxWidth(pairLayout.GetX2()) - 1;
						const int top = GetTextArea().GetAreaTop() +
							(Int)(pairLayout.GetY2() - GetTextArea().GetViewTopLine()) * height + 1;
						const RECT box{ left, top, left + width + 2, top + height - 2 };
						rainbowPairBoxFound = true;
						const bool boxChanged = !m_bRainbowBracketPairBoxDrawn ||
							m_rcRainbowBracketPairBox.left != box.left ||
							m_rcRainbowBracketPairBox.top != box.top ||
							m_rcRainbowBracketPairBox.right != box.right ||
							m_rcRainbowBracketPairBox.bottom != box.bottom;
						if( boxChanged ){
							if( m_bRainbowBracketPairBoxDrawn ) invalidateRainbowPairBox();
							m_rcRainbowBracketPairBox = box;
						}
						if( m_bBracketPairPaintInProgress ){
							RECT paintIntersection{};
							if( ::IntersectRect( &paintIntersection, &m_rcBracketPairPaintArea, &box ) ){
								m_bRainbowBracketPairBoxDrawn = drawRainbowPairBox( box );
							}else{
								const RECT dirtyRect = GetRainbowBracketPairDirtyRect( box,
									GetTextArea().GetAreaLeft(), GetTextArea().GetAreaRight() );
								::InvalidateRect( GetHwnd(), &dirtyRect, FALSE );
								m_bRainbowBracketPairBoxDrawn = false;
							}
						}else if( boxChanged || !m_bRainbowBracketPairBoxDrawn ){
							const RECT dirtyRect = GetRainbowBracketPairDirtyRect( box,
								GetTextArea().GetAreaLeft(), GetTextArea().GetAreaRight() );
							::InvalidateRect( GetHwnd(), &dirtyRect, FALSE );
							m_bRainbowBracketPairBoxDrawn = false;
						}
					}
			}
		}
	}
	}
	if( bDraw && !rainbowPairBoxFound ) invalidateRainbowPairBox();
	if( bCaretChange ){
		GetCaret().ShowCaret_( GetHwnd() );	// キャレットが一瞬消えるのを防止
	}

	::ReleaseDC( GetHwnd(), gr );
}

//======================================================================
//!対括弧の対応表
//2007.10.16 kobake
struct KAKKO_T{
	const wchar_t *sStr;
	const wchar_t *eStr;
};
static const KAKKO_T g_aKakkos[] = {
	//半角
	{ L"(", L")", },
	{ L"[", L"]", },
	{ L"{", L"}", },
	{ L"<", L">", },
	{ L"｢", L"｣", },
	//全角
	{ L"【", L"】", },
	{ L"『", L"』", },
	{ L"「", L"」", },
	{ L"＜", L"＞", },
	{ L"≪", L"≫", },
	{ L"《", L"》", },
	{ L"（", L"）", },
	{ L"〈", L"〉", },
	{ L"｛", L"｝", },
	{ L"〔", L"〕", },
	{ L"［", L"］", },
	{ L"“", L"”", },
	{ L"〝", L"〟", },
	//終端
	{ nullptr, nullptr, },
};

//	Jun. 16, 2000 genta
/*!
	@brief 対括弧の検索

	カーソル位置の括弧に対応する括弧を探す。カーソル位置が括弧でない場合は
	カーソルの後ろの文字が括弧かどうかを調べる。

	カーソルの前後いずれもが括弧でない場合は何もしない。

	括弧が半角か全角か、及び始まりか終わりかによってこれに続く4つの関数に
	制御を移す。

	@param ptLayout [in] 検索開始点の物理座標
	@param pptLayoutNew [out] 移動先のレイアウト座標
	@param mode [in,out] bit0(in)  : 表示領域外を調べるか？ 0:調べない  1:調べる
						 bit1(in)  : 前方文字を調べるか？   0:調べない  1:調べる (このbitを参照)
						 bit2(out) : 見つかった位置         0:後ろ      1:前     (このbitを更新)

	@retval true 成功
	@retval false 失敗

	@author genta
	@date Jun. 16, 2000 genta
	@date Feb. 03, 2001 MIK 全角括弧に対応
	@date Sep. 18, 2002 ai modeの追加
*/
bool CEditView::SearchBracket(
	const CLayoutPoint&	ptLayout,
	CLayoutPoint*		pptLayoutNew,
	int*				mode
)
{
	CLogicInt len;	//	行の長さ

	CLogicPoint ptPos;

	m_pcEditDoc->m_cLayoutMgr.LayoutToLogic( ptLayout, &ptPos );
	const wchar_t *cline = CDocLine::GetDocLineStrWithEOL_Safe(m_pcEditDoc->m_cDocLineMgr.GetLine(ptPos.GetY2()), &len);

	//	Jun. 19, 2000 genta
	if( cline == nullptr )	//	最後の行に本文がない場合
		return false;

	// 括弧処理 2007.10.16 kobake
	{
		const KAKKO_T* p;
		for( p = g_aKakkos; p->sStr != nullptr;  p++ )
		{
			if( *(p->sStr) == cline[ptPos.x] )
			{
				return SearchBracketForward( ptPos, pptLayoutNew, p->sStr, p->eStr, mode );
			}
			else if( *(p->eStr) == cline[ptPos.x] )
			{
				return SearchBracketBackward( ptPos, pptLayoutNew, p->sStr, p->eStr, mode );
			}
		}
	}

	// 02/09/18 ai Start
	if( 0 == ( *mode & 2 ) ){
		/* カーソルの前方を調べない場合 */
		return false;
	}
	*mode |= 4;
	// 02/09/18 ai End

	//	括弧が見つからなかったら，カーソルの直前の文字を調べる

	if( ptPos.x <= 0 ){
		return false;	//	前の文字はない
	}

	const wchar_t *bPos = CNativeW::GetCharPrev( cline, ptPos.x, cline + ptPos.x );
	auto nCharSize = int(cline + ptPos.x - bPos);
	// 括弧処理 2007.10.16 kobake
	if(nCharSize==1){
		const KAKKO_T* p;
		ptPos.x = bPos - cline;
		for( p = g_aKakkos; p->sStr != nullptr; p++ )
		{
			if( *(p->sStr) == cline[ptPos.x] )
			{
				return SearchBracketForward( ptPos, pptLayoutNew, p->sStr, p->eStr, mode );
			}
			else if( *(p->eStr) == cline[ptPos.x] )
			{
				return SearchBracketBackward( ptPos, pptLayoutNew, p->sStr, p->eStr, mode );
			}
		}
	}
	return false;
}

/*!
	@brief 半角対括弧の検索:順方向

	@author genta

	@param ptLayout [in] 検索開始点の物理座標
	@param pptLayoutNew [out] 移動先のレイアウト座標
	@param upChar [in] 括弧の始まりの文字
	@param dnChar [in] 括弧を閉じる文字列
	@param mode   [in] bit0(in)  : 表示領域外を調べるか？ 0:調べない  1:調べる (このbitを参照)
					 bit1(in)  : 前方文字を調べるか？   0:調べない  1:調べる
					 bit2(out) : 見つかった位置         0:後ろ      1:前

	@retval true 成功
	@retval false 失敗
*/
// 03/01/08 ai
bool CEditView::SearchBracketForward(
	CLogicPoint		ptPos,
	CLayoutPoint*	pptLayoutNew,
	const wchar_t*	upChar,
	const wchar_t*	dnChar,
	int*			mode
)
{
	const CDocLine* ci;

	int			len;
	const wchar_t* cPos;
	const wchar_t* nPos;
	const wchar_t* cline;
	const wchar_t* lineend;
	int			level = 0;

	CLayoutPoint ptColLine;

	CLayoutInt	nSearchNum;	// 02/09/19 ai

	//	初期位置の設定
	m_pcEditDoc->m_cLayoutMgr.LogicToLayout( ptPos, &ptColLine );	// 02/09/19 ai
	nSearchNum = ( GetTextArea().GetBottomLine() ) - ptColLine.y;					// 02/09/19 ai
	ci = m_pcEditDoc->m_cDocLineMgr.GetLine( ptPos.GetY2() );
	cline = ci->GetDocLineStrWithEOL( &len );
	lineend = cline + len;
	cPos = cline + ptPos.x;

	do {
		while( cPos < lineend ){
			nPos = CNativeW::GetCharNext( cline, len, cPos );
			if( nPos - cPos > 1 ){
				//	skip
				cPos = nPos;
				continue;
			}
			// 03/01/08 ai Start
			if( *upChar == *cPos ){
				++level;
			}
			else if( *dnChar == *cPos ){
				--level;
			}// 03/01/08 ai End

			if( level == 0 ){	//	見つかった！
				if (m_pcEditDoc->m_cLayoutMgr.IsDisplayHiddenLine(ptPos.y)) return false;
				ptPos.x = cPos - cline;
				m_pcEditDoc->m_cLayoutMgr.LogicToLayout( ptPos, pptLayoutNew, CLayoutInt(0), false );
				return true;
				//	Happy Ending
			}
			cPos = nPos;	//	次の文字へ
		}

		// 02/09/19 ai Start
		nSearchNum--;
		if( ( 0 > nSearchNum ) && ( 0 == (*mode & 1 ) ) )
		{	// 表示領域外を調べないモードで表示領域の終端の場合
			//SendStatusMessage( "対括弧の検索を中断しました" );
			break;
		}
		// 02/09/19 ai End

		//	次の行へ
		ptPos.y++;
		ci = ci->GetNextLine();	//	次のアイテム
		if( ci == nullptr )
			break;	//	終わりに達した

		cline = ci->GetDocLineStrWithEOL( &len );
		cPos = cline;
		lineend = cline + len;
	}while( cline != nullptr );

	return false;
}

/*!
	@brief 半角対括弧の検索:逆方向

	@author genta

	@param ptLayout [in] 検索開始点の物理座標
	@param pptLayoutNew [out] 移動先のレイアウト座標
	@param upChar [in] 括弧の始まりの文字
	@param dnChar [in] 括弧を閉じる文字列
	@param mode [in] bit0(in)  : 表示領域外を調べるか？ 0:調べない  1:調べる (このbitを参照)
					 bit1(in)  : 前方文字を調べるか？   0:調べない  1:調べる
					 bit2(out) : 見つかった位置         0:後ろ      1:前

	@retval true 成功
	@retval false 失敗
*/
bool CEditView::SearchBracketBackward(
	CLogicPoint		ptPos,
	CLayoutPoint*	pptLayoutNew,
	const wchar_t*	dnChar,
	const wchar_t*	upChar,
	int*			mode
)
{
	const CDocLine* ci;

	int			len;
	const wchar_t* cPos;
	const wchar_t* pPos;
	const wchar_t* cline;
	int			level = 1;
	
	CLayoutPoint ptColLine;

	CLayoutInt		nSearchNum;	// 02/09/19 ai

	//	初期位置の設定
	m_pcEditDoc->m_cLayoutMgr.LogicToLayout( ptPos, &ptColLine );	// 02/09/19 ai
	nSearchNum = ptColLine.y - GetTextArea().GetViewTopLine();										// 02/09/19 ai
	ci = m_pcEditDoc->m_cDocLineMgr.GetLine( ptPos.GetY2() );
	cline = ci->GetDocLineStrWithEOL( &len );
	cPos = cline + ptPos.x;

	do {
		while( cPos > cline ){
			pPos = CNativeW::GetCharPrev( cline, len, cPos );
			if( cPos - pPos > 1 ){
				//	skip
				cPos = pPos;
				continue;
			}
			// 03/01/08 ai Start
			if( *upChar == *pPos ){
				++level;
			}
			else if( *dnChar == *pPos ){
				--level;
			}// 03/01/08 ai End

			if( level == 0 ){	//	見つかった！
				if (m_pcEditDoc->m_cLayoutMgr.IsDisplayHiddenLine(ptPos.y)) return false;
				ptPos.x = pPos - cline;
				m_pcEditDoc->m_cLayoutMgr.LogicToLayout( ptPos, pptLayoutNew, CLayoutInt(0), false );
				return true;
				//	Happy Ending
			}
			cPos = pPos;	//	次の文字へ
		}

		// 02/09/19 ai Start
		nSearchNum--;
		if( ( 0 > nSearchNum ) && ( 0 == (*mode & 1 ) ) )
		{	// 表示領域外を調べないモードで表示領域の先頭の場合
			//SendStatusMessage( "対括弧の検索を中断しました" );
			break;
		}
		// 02/09/19 ai End

		//	次の行へ
		ptPos.y--;
		ci = ci->GetPrevLine();	//	次のアイテム
		if( ci == nullptr )
			break;	//	終わりに達した

		cline = ci->GetDocLineStrWithEOL( &len );
		cPos = cline + len;
	}while( cline != nullptr );

	return false;
}

//@@@ 2003.01.09 Start by ai:
/*!
	@brief 括弧判定

	@author ai

	@param pLine [in] 
	@param x
	@param size

	@retval true 括弧
	@retval false 非括弧
*/
bool CEditView::IsBracket( const wchar_t *pLine, CLogicInt x, CLogicInt size )
{
	// 括弧処理 2007.10.16 kobake
	if( size == 1 ){
		const KAKKO_T *p;
		for( p = g_aKakkos; p->sStr != nullptr; p++ )
		{
			if( *(p->sStr) == pLine[x] )
			{
				return true;
			}
			else if( *(p->eStr) == pLine[x] )
			{
				return true;
			}
		}
	}

	return false;
}
//@@@ 2003.01.09 End
