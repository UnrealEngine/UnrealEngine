// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaNetworkClient.h"
#include "UbaTraceReader.h"
#include "UbaVisualizer.h"

namespace uba
{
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
		bool Unselect();
		void Reset();
		void PaintClient(const Function<void(HDC hdc, HDC memDC, RECT& clientRect)>& paintFunc);
		virtual void PaintEmptyScreen(PaintContext& context) override;
		virtual void FinishIncompatible() override;
		virtual HBRUSH CreateSolidBrush(COLORREF color) override;

		void WriteProcessStats(Logger& out, const TraceView::Process& process);
		void WriteWorkStats(Logger& out, const TraceView::WorkRecord& record);
		void CopyTextToClipboard(const TString& str);
		void UnselectAndRedraw();
		bool UpdateAutoscroll();
		bool UpdateSelection();
		void UpdateScrollbars(bool redraw);
		StringBufferBase& GetTitlePrefix(StringBufferBase& out);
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
		void Redraw(bool now);
		void UpdateTheme();

		StringBuffer<256> m_namedTrace;
		StringBuffer<256> m_fileName;

		u64 m_lastPaintTimeMs;

		Atomic<bool> m_looping = false;
		HWND m_hwnd = 0;
		HWND m_parentHwnd = 0;

		NetworkClient* m_client = nullptr;
		Event m_clientDisconnect;

		StringBuffer<256>m_listenChannel;
		StringBuffer<256> m_newTraceName;
		Event m_listenTimeout;

		int m_contentWidthWhenThumbTrack = 0;

		bool m_autoScroll = true;

		bool m_isInPaint = false;

		static constexpr int BitmapCacheHeight = 1024*1024;
		HBITMAP m_lastBitmap = 0;
		int m_lastBitmapOffset = BitmapCacheHeight;

		bool m_usingNamed = false;
		bool m_showPopup = false;
		bool m_locked = false;
		bool m_handlingTimer = false;

		HBITMAP m_cachedBitmap = 0;
		RECT m_cachedBitmapRect = { INT_MIN, INT_MIN, INT_MIN, INT_MIN };

		Vector<HBITMAP> m_textBitmaps;

		POINT m_mouseAnchor = {};
		float m_scrollAtAnchorX = 0;
		float m_scrollAtAnchorY = 0;
		int m_dragToScrollCounter = 0;

		bool m_horizontalScrollBarEnabled = true;
		bool m_verticalScrollBarEnabled = true;

		Thread m_thread;

		void PostNewTrace(u32 replay, bool paused);
		void PostNewTitle(const StringView& title);
		void PostQuit();
		LRESULT WinProc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
		static LRESULT CALLBACK StaticWinProc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);

		struct PaintContextWin;
	};
}
