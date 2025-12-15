// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaNetworkClient.h"
#include "UbaTraceReader.h"
#include "UbaVisualizer.h"

namespace uba
{
	////////////////////////////////////////////////////////////////////////////////////////////////////

	class VisualizerWin : public Visualizer
	{
	public:
		VisualizerWin(VisualizerConfig& config, Logger& logger);
		~VisualizerWin();

		bool ShowUsingListener(const wchar_t* channelName);
		bool ShowUsingNamedTrace(const wchar_t* namedTrace);
		bool ShowUsingSocket(NetworkBackend& backend, const wchar_t* host, u16 port = DefaultPort);
		bool ShowUsingFile(const wchar_t* fileName, u32 replay);

		bool HasWindow();
		HWND GetHwnd();
		void Lock(bool lock);

	private:
		bool StartHwndThread();
		void PaintClient(const Function<void(HDC hdc, HDC memDC)>& paintFunc);
		virtual void PaintEmptyScreen(PaintContext& context) override;
		virtual void FinishIncompatible() override;

		void CopyTextToClipboard(const TString& str);
		void UnselectAndRedraw();
		virtual bool UpdateSelection() override;
		virtual void UpdateScrollbars(bool redraw) override;
		void InitBrushes();
		void ThreadLoop();
		void Pause(bool pause);
		void StartDragToScroll(const POINT& anchor);
		void StopDragToScroll();
		void SaveSettings();
		void DirtyBitmaps(bool full);

		void UpdateDefaultFont();
		void UpdateProcessFont();
		void ChangeFontSize(int offset);
		virtual void Redraw(bool now) override;
		virtual void StopUpdate() override;
		void UpdateTheme();

		u64 m_lastPaintTimeMs;

		Atomic<bool> m_looping = false;
		HWND m_hwnd = 0;
		HWND m_parentHwnd = 0;

		int m_contentWidthWhenThumbTrack = 0;

		bool m_isInPaint = false;

		bool m_showPopup = false;
		bool m_locked = false;
		bool m_handlingTimer = false;

		HBITMAP m_cachedBitmap = 0;
		SIZE m_cachedBitmapSize = { INT_MIN, INT_MIN };

		POINT m_mouseAnchor = {};
		float m_scrollAtAnchorX = 0;
		float m_scrollAtAnchorY = 0;
		int m_dragToScrollCounter = 0;

		bool m_horizontalScrollBarEnabled = true;
		bool m_verticalScrollBarEnabled = true;

		Thread m_thread;

		void PostNewTrace(u32 replay, bool paused);
		virtual void PostNewTitle(const StringView& title);
		void PostQuit();
		LRESULT WinProc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
		static LRESULT CALLBACK StaticWinProc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);

		struct PaintContextWin;
		friend class VisualizerBackendGDI;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////
}
