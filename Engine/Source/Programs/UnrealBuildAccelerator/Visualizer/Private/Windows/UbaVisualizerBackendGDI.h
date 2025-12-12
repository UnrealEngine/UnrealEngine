// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaVisualizerBackend.h"

namespace uba
{
	class VisualizerWin;

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class VisualizerBackendGDI : public VisualizerBackend
	{
	public:
		static constexpr int BitmapCacheHeight = 1024*1024;

		struct PaintContextGDI : public PaintContext
		{
			virtual RECT GetClientRect() override { return clientRect; }
			virtual void SetBkMode(int mode) override { ::SetBkMode(hdc, mode); }
			virtual void SetTextColor(COLORREF color) override { ::SetTextColor(hdc, color); }
			virtual COLORREF GetTextColor() override { return ::GetTextColor(hdc); }
			virtual void SetPen(HPEN pen) override { ::SelectObject(hdc, pen); }
			virtual u32 SetTextAlign(u32 align) override { return ::SetTextAlign(hdc, align); }
			virtual void Text(int x, int y, const RECT* clipRect, StringView str) override { ::ExtTextOutW(hdc, x, y, clipRect ? ETO_CLIPPED : 0, clipRect, str.data, str.count, NULL); }

			virtual void SetFont(const Font& font, bool underlined) override
			{
				if (underlined)
				{
					if (font.handleUnderlined == activeFont.handleUnderlined)
						return;
					::SelectObject(hdc, font.handleUnderlined);
				}
				else
				{
					if (font.handle == activeFont.handle)
						return;
					::SelectObject(hdc, font.handle);
				}
				activeFont = font;
			}

			virtual Font& GetFont() override
			{
				return activeFont;
			}

			virtual void SetBrush(HBRUSH b) override
			{
				if (lastSelectedBrush != b)
				{
					SelectObject(hdc, b);
					lastSelectedBrush = b;
				}
			}

			virtual void FillRect(const RECT& r, HBRUSH b) override
			{
				SetBrush(b);
				PatBlt(hdc, r.left, r.top, r.right - r.left, r.bottom - r.top, PATCOPY);
			}

			virtual void Rectangle(int left, int top, int right, int bottom) override
			{
				SetBrush((HBRUSH)GetStockObject(NULL_BRUSH));
				::Rectangle(hdc, left, top, right, bottom);
			}

			virtual void Line(int fromX, int fromY, int toX, int toY) override
			{
				::MoveToEx(hdc, fromX, fromY, NULL);
				::LineTo(hdc, toX, toY);
			}

			virtual void Polyline(const Vector<POINT>& polyLine) override
			{
				::Polyline(hdc, polyLine.data(), int(polyLine.size()));
			}

			virtual void PolyPolyline(const POINT* points, const u32* lines, u32 lineCount) override
			{
				::PolyPolyline(hdc, points, (const DWORD*)lines, int(lineCount));
			}

			virtual void DrawCenteredText(const StringBuffer<>* rows, u32 rowCount, HBRUSH backgroundBrush) override
			{
				for (u32 i=0; i!=rowCount; ++i)
				{ 
					SIZE textSize = GetTextSize(rows[i]);

					RECT rect = { 0, 0, 0, 0 };
					int top = (clientRect.bottom - textSize.cy)/2 + i*20;
					rect.left = (clientRect.right - textSize.cx)/2;
					rect.right = (clientRect.right + textSize.cx)/2;
					rect.bottom = top + textSize.cy;
					rect.top = top;

					if (backgroundBrush)
					{
						RECT r = rect;
						InflateRect(&r, 4, 2);
						FillRect(r, backgroundBrush);
					}
					Text(rect.left, rect.top, nullptr, rows[i]);
				}
			}

			virtual SIZE GetTextSize(StringView str) override
			{
				SIZE s;
				return GetTextExtentPoint32W(hdc, str.data, str.count, &s) ? s : SIZE();
			}

			virtual void DrawCached(TraceView::BitmapCache& process, RECT rect, int offsetY, int textHeight, Font& processFont, RECT clippingRect, const Function<void(PaintContext& textCacheContext)>& func) override
			{
				if (!process.bitmap || process.bitmapDirty)
				{
					if (!process.bitmap)
					{
						if (owner.m_lastBitmapOffset == BitmapCacheHeight)
						{
							if (owner.m_lastBitmap)
								owner.m_textBitmaps.push_back(owner.m_lastBitmap);

							owner.m_lastBitmapOffset = 0;
							owner.m_lastBitmap = CreateCompatibleBitmap(hdc, 256, BitmapCacheHeight);
						}
						process.bitmap = owner.m_lastBitmap;
						process.bitmapOffset = owner.m_lastBitmapOffset;
						owner.m_lastBitmapOffset += processFont.height;
					}
					if (lastSelectedBitmap != process.bitmap)
					{
						SelectObject(textDC, process.bitmap);
						lastSelectedBitmap = process.bitmap;
					}

					PaintContextGDI textCacheContext{owner, NULL, textDC, clientRect };
					func(textCacheContext);
				}

				if (lastSelectedBitmap != process.bitmap)
				{
					SelectObject(textDC, process.bitmap);
					lastSelectedBitmap = process.bitmap;
				}

				int processWidth = rect.right - rect.left;
				int width = Min(processWidth, 256);
				int bitmapOffsetY = process.bitmapOffset;
				int bltOffsetY = offsetY;
				if (bltOffsetY < 0)
				{
					bitmapOffsetY -= bltOffsetY;
					bltOffsetY = 0;
				}
				int height = Min(textHeight, processFont.height);
				if (bltOffsetY + height > textHeight)
					height = textHeight - bltOffsetY;

				int left = rect.left;
				if (left <= -256 || height <= 0)
					return;

				int bitmapOffsetX = rect.left - left;

				if (left < clippingRect.left)
				{
					int diff = clippingRect.left - left;
					rect.left = clippingRect.left;
					width -= diff;
					bitmapOffsetX += diff;
				}
				BitBlt(hdc, rect.left, rect.top + bltOffsetY, width, height, textDC, bitmapOffsetX, bitmapOffsetY, SRCCOPY);
			}

			virtual POINT GetCursorClientPos() override
			{
				POINT p;
				GetCursorPos(&p);
				ScreenToClient(hwnd, &p);
				return p;
			}

			PaintContextGDI(VisualizerBackendGDI& o, HWND hw, HDC dc, const RECT& cr, HDC tdc = 0) : owner(o), hwnd(hw), hdc(dc), clientRect(cr), textDC(tdc) {}


			VisualizerBackendGDI& owner;
			HWND hwnd;
			HDC hdc;
			const RECT& clientRect;

			Font activeFont;

			HDC textDC = NULL;
			HBRUSH lastSelectedBrush = 0;
			HBITMAP lastSelectedBitmap = 0;
		};

		virtual void ResetCaches() override
		{
			for (HBITMAP bm : m_textBitmaps)
				DeleteObject(bm);
			m_textBitmaps.clear();
			DeleteObject(m_lastBitmap);
			m_lastBitmap = 0;
			m_lastBitmapOffset = BitmapCacheHeight;
		}

		virtual HBRUSH CreateSolidBrush(COLORREF color) override
		{
			return ::CreateSolidBrush(color);
		}

		HBITMAP m_lastBitmap = 0;
		int m_lastBitmapOffset = BitmapCacheHeight;
		Vector<HBITMAP> m_textBitmaps;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
