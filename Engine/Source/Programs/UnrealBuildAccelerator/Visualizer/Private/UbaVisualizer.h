// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaTraceReader.h"
#include "UbaVisualizerConfig.h"

namespace uba
{
	////////////////////////////////////////////////////////////////////////////////////////////////////

	#if !PLATFORM_WINDOWS
	struct POINT { int x; int y; };
	struct SIZE { int cx; int cy; };
	struct RECT { int left; int top; int right; int bottom; };
	using COLORREF = u32;
	using HFONT = void*;
	using HPEN = void*;
	using HBRUSH = void*;
	#define TRANSPARENT  1
	#define OPAQUE       2
	#define TA_LEFT      0
	#define TA_RIGHT     2
	#define TA_CENTER    6
	#define ETO_CLIPPED  0x0004
	#define RGB(r,g,b)          ((COLORREF)(((u8)(r)|((u16)((u8)(g))<<8))|(((u32)(u8)(b))<<16)))
	#endif

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class Visualizer
	{
	public:
		Visualizer(VisualizerConfig& config, Logger& logger);

	protected:
		u64 GetPlayTime();
		int GetTimelineHeight();
		int GetTimelineTop(const RECT& clientRect);
		StringBuffer<128> GetWorldTime(u64 time);
		StringBuffer<128> GetWorldTime(float seconds);
		bool ActiveProcessesShouldFillHeight();

		struct Font
		{
			HFONT handle = 0;
			HFONT handleUnderlined = 0;
			int height = 0;
			int offset = 0;
		};

		struct PaintContext
		{
			virtual RECT GetClientRect() = 0;
			virtual void SetBkMode(int mode) = 0;
			virtual void SetTextColor(COLORREF color) = 0;
			virtual COLORREF GetTextColor() = 0;
			virtual void SetPen(HPEN pen) = 0;
			virtual void SetFont(HFONT font) = 0;
			virtual u32 SetTextAlign(u32 align) = 0;
			virtual void ExtTextOutW(int x, int y, u32 options, const RECT* lprect, StringView str) = 0;
			virtual void SetActiveFont(const Font& font) = 0;
			virtual Font& GetActiveFont() = 0;
			virtual void SetBrush(HBRUSH b) = 0;
			virtual void FillRect(const RECT& r, HBRUSH b) = 0;
			virtual void Rectangle(int left, int top, int right, int bottom) = 0;
			virtual void Line(int fromX, int fromY, int toX, int toY) = 0;
			virtual void Polyline(const Vector<POINT>& polyLine) = 0;
			virtual void PolyPolyline(const POINT* points, const u32* lines, u32 lineCount) = 0;
			virtual void DrawCenteredText(const StringBuffer<>* rows, u32 rowCount, bool drawBackground) = 0;
			virtual SIZE GetTextSize(StringView str) = 0;
			virtual void DrawCached(TraceView::BitmapCache& process, RECT rect, int offsetY, int textHeight, RECT clippingRect, const Function<void(PaintContext& textCacheContext)>& func) = 0;

			virtual POINT GetCursorClientPos() = 0;
		};

		struct HitTestResult;

		void HitTest(HitTestResult& outResult, PaintContext& context, const POINT& pos);
		void PaintAll(PaintContext& context, const RECT& clientRect);
		void PaintProcessRect(PaintContext& context, TraceView::Process& process, RECT rect, const RECT& progressRect, bool selected, bool writingBitmap);
		void PaintActiveProcesses(PaintContext& context, int& posY, const RECT& clientRect, const Function<void(TraceView::ProcessLocation&, u32, bool)>& drawProcess);
		void PaintTimeline(PaintContext& context, const RECT& clientRect);
		using DrawTextFunc = Function<void(const StringBufferBase& text, RECT& rect, u32* outWidth)>;
		void PaintDetailedStats(PaintContext& context, int& posY, const RECT& progressRect, TraceView::Session& session, bool isRemote, u64 playTime, const DrawTextFunc& drawTextFunc);
		void PrintCacheWriteStats(Logger& logger, u32 processId);

		virtual void PaintEmptyScreen(PaintContext& context);
		virtual void FinishIncompatible();
		virtual HBRUSH CreateSolidBrush(COLORREF color);

		void UpdateFont(Font& font, int height, bool createUnderline);

		enum VisualizerFlag
		{
			#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) VisualizerFlag_##name,
			UBA_VISUALIZER_FLAGS1
			#undef UBA_VISUALIZER_FLAG
			VisualizerFlag_Count
		};


		struct Stats
		{
			u64 recvBytesPerSecond = 0;
			u64 sendBytesPerSecond = 0;
			u64 ping = 0;
			u64 memAvail = 0;
			u64 memTotal = 0;
			u64 recvBytes = 0;
			u64 sendBytes = 0;
			u64 procActive = 0;
			u16 connectionCount = 0;
			float cpuLoad = 0;
			struct Drive
			{
				u8 busyPercent;
				u64 readPerSecond = 0;
				u64 writePerSecond = 0;
			};
			Map<char, Drive> drives;
		};

		struct HitTestResult
		{
			u32 section = ~0u;
			TraceView::ProcessLocation processLocation;
			bool processSelected = false;
			u32 sessionSelectedIndex = ~0u;
			bool statsSelected = false;
			Stats stats;
			u32 buttonSelected = ~0u;
			float timelineSelected = 0;
			u32 fetchedFilesSelected = ~0u;
			bool workSelected = false;
			u32 workTrack = ~0u;
			u32 workIndex = ~0u;
			bool activeProcessGraphSelected = false;
			u16 activeProcessCount = 0u;
			TString hyperLink;
		};

		struct ProcessBrushes
		{
			HBRUSH inProgress = 0;
			HBRUSH inProgressRace = 0;
			HBRUSH success = 0;
			HBRUSH error = 0;
			HBRUSH returned = 0;
			HBRUSH recv = 0;
			HBRUSH send = 0;
			HBRUSH cacheFetchTest = 0;
			HBRUSH cacheFetchDownload = 0;
			HBRUSH warning = 0;
		};

		Logger& m_logger;
		VisualizerConfig m_config;
		TraceReader m_trace;
		TraceView m_traceView;

		ProcessBrushes m_processBrushes[2]; // Non-selected and selected

		static constexpr int GraphHeight = 30;

		COLORREF m_textColor = {};
		COLORREF m_textWarningColor = {};
		COLORREF m_textErrorColor = {};
		COLORREF m_sendColor = {};
		COLORREF m_recvColor = {};
		COLORREF m_cpuColor = {};
		COLORREF m_memColor = {};
		COLORREF m_driveColor = {};
		COLORREF m_activeProcColor = {};
		HBRUSH m_backgroundBrush = 0;
		HBRUSH m_tooltipBackgroundBrush = 0;
		HPEN m_textPen = 0;
		HPEN m_separatorPen = 0;
		HPEN m_sendPen = 0;
		HPEN m_recvPen = 0;
		HPEN m_cpuPen = 0;
		HPEN m_memPen = 0;
		HPEN m_drivePen = 0;
		HPEN m_activeProcPen = 0;
		HPEN m_processUpdatePen = 0;
		HPEN m_checkboxPen = 0;
		int m_sessionStepY = 0;

		int m_processFontOffsetY = 0;

		Font m_defaultFont;
		Font m_processFont;
		Font m_timelineFont;
		Font m_popupFont;

		Font m_activeProcessFont[32];
		u32 m_activeProcessCountHistory[5];
		u32 m_activeProcessCountHistoryIterator = 0;

		bool m_paused = false;
		u32 m_replay = 0;
		u64 m_startTime = 0;
		u64 m_pauseTime = 0;
		u64 m_pauseStart = 0;

		bool m_mouseOverWindow = false;

		int m_progressRectLeft = 30;
		int m_contentWidth = 0;
		int m_contentHeight = 0;

		float m_scrollPosX = 0;
		float m_scrollPosY = 0;
		float m_zoomValue = 0.5f;
		float m_horizontalScaleValue = 0.5f;

		u32 m_activeSection = ~0u;
		TraceView::ProcessLocation m_processSelectedLocation;
		bool m_processSelected = false;
		u32 m_sessionSelectedIndex = ~0u;
		bool m_statsSelected = false;
		bool m_activeProcessGraphSelected = false;
		u64 m_activeProcessCount = 0u;
		Stats m_stats;
		u32 m_buttonSelected = ~0u;
		float m_timelineSelected = 0;
		u32 m_fetchedFilesSelected = ~0u;
		TString m_hyperLinkSelected;

		TString m_filterString;

		UnorderedMap<Color, HBRUSH> m_coloredBrushes;

		bool m_workSelected = false;
		u32 m_workTrack = ~0u;
		u32 m_workIndex = ~0u;

		struct DrawTextLogger;
	};

	////////////////////////////////////////////////////////////////////////////////////////////////////
}