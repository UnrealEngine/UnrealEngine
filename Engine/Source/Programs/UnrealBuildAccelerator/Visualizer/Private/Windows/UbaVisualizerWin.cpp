// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaVisualizerWin.h"
#include "UbaConfig.h"
#include <algorithm>

#include <uxtheme.h>
#include <dwmapi.h>
#include <shellscalingapi.h>

#pragma comment (lib, "Shcore.lib")
#pragma comment (lib, "UxTheme.lib")
#pragma comment (lib, "Dwmapi.lib")
#define WM_NEWTRACE WM_USER+1
#define WM_SETTITLE WM_USER+2

namespace uba
{
#if PLATFORM_WINDOWS
	extern bool g_isInAssertMessageBox;
#endif

	enum
	{
		Popup_CopySessionInfo = 3,
		Popup_CopyProcessInfo,
		Popup_CopyProcessLog,
		Popup_CopyProcessBreadcrumbs,
		Popup_CopyWorkInfo,
		Popup_Replay,
		Popup_Pause,
		Popup_Play,
		Popup_JumpToEnd,

#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) Popup_##name,
		UBA_VISUALIZER_FLAGS2
#undef UBA_VISUALIZER_FLAG

		Popup_IncreaseFontSize,
		Popup_DecreaseFontSize,

		Popup_SaveAs,
		Popup_SaveSettings,
		Popup_OpenSettings,
		Popup_Quit,
	};

	struct VisualizerWin::PaintContextWin : public Visualizer::PaintContext 
	{
		virtual RECT GetClientRect() override { return clientRect; }
		virtual void SetBkMode(int mode) override { ::SetBkMode(hdc, mode); }
		virtual void SetTextColor(COLORREF color) override { ::SetTextColor(hdc, color); }
		virtual COLORREF GetTextColor() override { return ::GetTextColor(hdc); }
		virtual void SetPen(HPEN pen) override { ::SelectObject(hdc, pen); }
		virtual void SetFont(HFONT font) override { ::SelectObject(hdc, font); }
		virtual u32 SetTextAlign(u32 align) override { return ::SetTextAlign(hdc, align); }
		virtual void ExtTextOutW(int x, int y, UINT options, CONST RECT * lprect, StringView str) override { ::ExtTextOutW(hdc, x, y, options, lprect, str.data, str.count, NULL); }
		
		virtual void SetActiveFont(const Font& font) override
		{
			activeFont = font;
			::SelectObject(hdc, font.handle);
		}

		virtual Font& GetActiveFont() override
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

		virtual void PolyPolyline(const POINT* points, const DWORD* lines, u32 lineCount) override
		{
			::PolyPolyline(hdc, points, lines, int(lineCount));
		}

		virtual void DrawCenteredText(const StringBuffer<>* rows, u32 rowCount, bool drawBackground) override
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

				if (drawBackground)
				{
					RECT r = rect;
					InflateRect(&r, 4, 2);
					FillRect(r, owner.m_tooltipBackgroundBrush);
				}
				ExtTextOutW(rect.left, rect.top, 0, NULL, rows[i]);
			}
		}

		virtual SIZE GetTextSize(StringView str) override
		{
			SIZE s;
			return GetTextExtentPoint32W(hdc, str.data, str.count, &s) ? s : SIZE();
		}

		virtual void DrawCached(TraceView::BitmapCache& process, RECT rect, int offsetY, int textHeight, RECT clippingRect, const Function<void(PaintContext& textCacheContext)>& func) override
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
					owner.m_lastBitmapOffset += owner.m_processFont.height;
				}
				if (lastSelectedBitmap != process.bitmap)
				{
					SelectObject(textDC, process.bitmap);
					lastSelectedBitmap = process.bitmap;
				}

				PaintContextWin textCacheContext{owner, NULL, textDC, clientRect };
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
			int height = Min(textHeight, owner.m_processFont.height);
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

		PaintContextWin(VisualizerWin& o, HWND hw, HDC dc, const RECT& cr, HDC tdc = 0) : owner(o), hwnd(hw), hdc(dc), clientRect(cr), textDC(tdc) {}


		VisualizerWin& owner;
		HWND hwnd;
		HDC hdc;
		const RECT& clientRect;

		Font activeFont;

		HDC textDC = NULL;
		HBRUSH lastSelectedBrush = 0;
		HBITMAP lastSelectedBitmap = 0;
	};

	class WriteTextLogger : public Logger
	{
	public:
		WriteTextLogger(TString& out) : m_out(out) {}
		virtual void BeginScope() override {}
		virtual void EndScope() override {}
		virtual void Log(LogEntryType type, const wchar_t* str, u32 strLen) override { m_out.append(str, strLen).append(TC("\n")); }
		TString& m_out;
	};

	VisualizerWin::VisualizerWin(VisualizerConfig& config, Logger& logger)
		:	Visualizer(config, logger)
	{
		memset(m_activeProcessFont, 0, sizeof(m_activeProcessFont));
		memset(m_activeProcessCountHistory, 0, sizeof(m_activeProcessCountHistory));
	}

	VisualizerWin::~VisualizerWin()
	{
		m_looping = false;

		// Make sure GetMessage is triggered out of its slumber
		PostMessage(m_hwnd, WM_QUIT, 0, 0);

		m_thread.Wait();
		delete m_client;
	}

	bool VisualizerWin::ShowUsingListener(const wchar_t* channelName)
	{
		TraceChannel channel(m_logger);
		if (!channel.Init(channelName))
		{
			m_logger.Error(L"TODO");
			return false;
		}

		m_listenTimeout.Create(EventResetType_Auto);

		m_listenChannel.Append(channelName);
		m_looping = true;
		m_autoScroll = false;
		if (!StartHwndThread())
			return true;

		{
			StringBuffer<> title;
			PostNewTitle(GetTitlePrefix(title).Appendf(L"Listening for new sessions on channel '%s'", m_listenChannel.data));
		}

		StringBuffer<256> traceName;
		while (m_hwnd)
		{
			if (m_locked)
			{
				m_listenTimeout.IsSet(1000);
				continue;
			}

			if (m_parentHwnd && !IsWindow(m_parentHwnd))
				PostQuit();

			traceName.Clear();
			if (!channel.Read(traceName))
			{
				m_logger.Error(L"TODO2");
				return false;
			}

			if (traceName.count)
			{
				StringBuffer<128> filter;
				if (!m_config.ShowAllTraces)
				{
					OwnerInfo ownerInfo = GetOwnerInfo();
					if (ownerInfo.pid)
						filter.Appendf(L"_%s%u", ownerInfo.id, ownerInfo.pid);
				}

				if (!traceName.Equals(m_newTraceName.data) && traceName.EndsWith(filter))
				{
					m_newTraceName.Clear().Append(traceName);
					m_usingNamed = true;
					PostNewTrace(0, false);
				}
			}
			else
				m_newTraceName.Clear();

			m_listenTimeout.IsSet(1000);
		}

		return true;
	}

	bool VisualizerWin::ShowUsingNamedTrace(const wchar_t* namedTrace)
	{
		m_looping = true;
		if (!StartHwndThread())
			return true;
		m_newTraceName.Append(namedTrace);
		m_usingNamed = true;
		PostNewTrace(0, false);
		return true;
	}

	bool VisualizerWin::ShowUsingSocket(NetworkBackend& backend, const wchar_t* host, u16 port)
	{
		NetworkClient* activeClient = nullptr;
		NetworkClient* oldClient = nullptr;

		auto destroyClient = MakeGuard([&]() { m_client = nullptr; delete activeClient; });
		m_looping = true;
		m_autoScroll = false;
		if (!StartHwndThread())
			return true;

		m_clientDisconnect.Create(EventResetType_Manual);

		wchar_t dots[] = TC("....");
		u32 dotsCounter = 0;

		StringBuffer<256> traceName;
		while (m_hwnd)
		{
			if (!activeClient)
			{
				bool ctorSuccess = true;
				NetworkClientCreateInfo ncci;
				ncci.workerCount = 0;
				activeClient = new NetworkClient(ctorSuccess, ncci);
				if (!ctorSuccess)
					return false;
			}

			StringBuffer<> title;
			PostNewTitle(GetTitlePrefix(title).Appendf(L"Trying to connect to %s:%u%s", host, port, dots + ((dotsCounter--) % 4)));

			bool timedOut;
			if (!activeClient->Connect(backend, host, port, &timedOut))
				continue;
			m_client = activeClient;

			PostNewTitle(GetTitlePrefix(title).Appendf(L"Connected to %s:%u", host, port));
			PostNewTrace(0, false);

			if (oldClient)
			{
				delete oldClient;
				oldClient = nullptr;
			}

			while (m_hwnd && !m_clientDisconnect.IsSet(100) && activeClient->IsConnected())
			{
				m_trace.UpdateReceiveClient(*activeClient);
			}

			while (activeClient->IsConnected())
			{
				Sleep(500);
				activeClient->SendKeepAlive();
			}
			PostNewTitle(GetTitlePrefix(title).Appendf(L"Disconnected..."));

			oldClient = activeClient;
			activeClient = nullptr;

			m_clientDisconnect.Reset();
		}
		return true;
	}

	bool VisualizerWin::ShowUsingFile(const wchar_t* fileName, u32 replay)
	{
		m_looping = true;
		m_autoScroll = false;
		m_fileName.Append(fileName);
		if (!StartHwndThread())
			return true;
		PostNewTrace(replay, 0);
		return true;
	}

	bool VisualizerWin::StartHwndThread()
	{
		m_thread.Start([this]() { ThreadLoop(); return 0;}, TC("UbaHwnd"));
		while (!m_hwnd)
			if (m_thread.Wait(10))
				return false;
		return true;
	}

	bool VisualizerWin::HasWindow()
	{
		return m_looping == true;
	}

	HWND VisualizerWin::GetHwnd()
	{
		return m_hwnd;
	}

	void VisualizerWin::Lock(bool lock)
	{
		m_locked = lock;
	}

	StringBufferBase& VisualizerWin::GetTitlePrefix(StringBufferBase& out)
	{
		out.Clear();
		out.Append(L"UbaVisualizer");
#if UBA_DEBUG
		out.Append(L" (DEBUG)");
#endif
		out.Append(L" - ");
		return out;
	}

	bool VisualizerWin::Unselect()
	{
		if (m_processSelected || m_sessionSelectedIndex != ~0u || m_statsSelected || m_timelineSelected != 0 || m_fetchedFilesSelected != ~0u || m_workSelected || !m_hyperLinkSelected.empty())
		{
			m_processSelected = false;
			m_sessionSelectedIndex = ~0u;
			m_statsSelected = false;
			m_activeProcessGraphSelected = false;
			m_buttonSelected = ~0u;
			m_timelineSelected = 0;
			m_fetchedFilesSelected = ~0u;
			m_workSelected = false;
			m_hyperLinkSelected.clear();
			return true;
		}
		return false;
	}

	void VisualizerWin::Reset()
	{
		for (HBITMAP bm : m_textBitmaps)
			DeleteObject(bm);
		DeleteObject(m_lastBitmap);
		m_contentWidth = 0;
		m_contentHeight = 0;
		m_textBitmaps.clear();
		m_lastBitmap = 0;
		m_lastBitmapOffset = BitmapCacheHeight;
		//m_autoScroll = true;
		//m_scrollPosX = 0;
		//m_scrollPosY = 0;
		//m_zoomValue = 0.75f;
		//m_horizontalScaleValue = 1.0f;

		m_startTime = GetTime();
		m_pauseTime = 0;

		Unselect();
	}

	void VisualizerWin::InitBrushes()
	{
		if (m_config.DarkMode)
		{
			m_textColor = RGB(190, 190, 190);
			m_textWarningColor = RGB(190, 190, 0);
			m_textErrorColor = RGB(190, 0, 0);

			m_processBrushes[0].inProgress = CreateSolidBrush(RGB(70, 70, 70));
			m_processBrushes[1].inProgress = CreateSolidBrush(RGB(130, 130, 130));
			m_processBrushes[0].inProgressRace = CreateSolidBrush(RGB(50, 50, 50));
			m_processBrushes[1].inProgressRace = CreateSolidBrush(RGB(120, 120, 120));

			m_processBrushes[0].error = CreateSolidBrush(RGB(140, 0, 0));
			m_processBrushes[1].error = CreateSolidBrush(RGB(190, 0, 0));

			m_processBrushes[0].returned = CreateSolidBrush(RGB(50, 50, 120));
			m_processBrushes[1].returned = CreateSolidBrush(RGB(70, 70, 160));

			m_processBrushes[0].recv = CreateSolidBrush(RGB(10, 92, 10));
			m_processBrushes[1].recv = CreateSolidBrush(RGB(10, 130, 10));
			m_processBrushes[0].success = CreateSolidBrush(RGB(10, 100, 10));
			m_processBrushes[1].success = CreateSolidBrush(RGB(10, 140, 10));
			m_processBrushes[0].send = CreateSolidBrush(RGB(10, 115, 10));
			m_processBrushes[1].send = CreateSolidBrush(RGB(10, 145, 10));
			m_processBrushes[0].cacheFetchTest = CreateSolidBrush(RGB(24, 120, 110));
			m_processBrushes[1].cacheFetchTest = CreateSolidBrush(RGB(31, 150, 138));
			m_processBrushes[0].cacheFetchDownload = CreateSolidBrush(RGB(24, 112, 110));
			m_processBrushes[1].cacheFetchDownload = CreateSolidBrush(RGB(31, 143, 138));
			m_processBrushes[0].warning = CreateSolidBrush(RGB(100, 100, 0));
			m_processBrushes[1].warning = CreateSolidBrush(RGB(100, 100, 0));

			m_backgroundBrush = CreateSolidBrush(0x00252526);
			m_separatorPen = CreatePen(PS_SOLID, 1, RGB(50, 50, 50));
			m_tooltipBackgroundBrush = CreateSolidBrush(0x00404040);
			m_checkboxPen = CreatePen(PS_SOLID, 1, RGB(130, 130, 130));

			m_sendColor = RGB(0, 170, 0);
			m_recvColor = RGB(0, 170, 255);
			m_cpuColor = RGB(170, 170, 0);
			m_memColor = RGB(170, 0, 255);
			m_driveColor = RGB(170, 65, 55);
			m_activeProcColor = RGB(0, 170, 170);
		}
		else
		{
			m_textColor = GetSysColor(COLOR_INFOTEXT);
			m_textWarningColor = RGB(170, 130, 0);
			m_textErrorColor = RGB(190, 0, 0);

			m_processBrushes[0].inProgress = CreateSolidBrush(RGB(150, 150, 150));
			m_processBrushes[1].inProgress = CreateSolidBrush(RGB(180, 180, 180));
			m_processBrushes[0].inProgressRace = CreateSolidBrush(RGB(130, 130, 130));
			m_processBrushes[1].inProgressRace = CreateSolidBrush(RGB(170, 170, 170));

			m_processBrushes[0].error = CreateSolidBrush(RGB(255, 70, 70));
			m_processBrushes[1].error = CreateSolidBrush(RGB(255, 100, 70));

			m_processBrushes[0].returned = CreateSolidBrush(RGB(150, 150, 200));
			m_processBrushes[1].returned = CreateSolidBrush(RGB(170, 170, 200));

			m_processBrushes[0].recv = CreateSolidBrush(RGB(10, 190, 10));
			m_processBrushes[1].recv = CreateSolidBrush(RGB(20, 210, 20));
			m_processBrushes[0].success = CreateSolidBrush(RGB(10, 200, 10));
			m_processBrushes[1].success = CreateSolidBrush(RGB(20, 220, 20));
			m_processBrushes[0].send = CreateSolidBrush(RGB(80, 210, 80));
			m_processBrushes[1].send = CreateSolidBrush(RGB(90, 250, 90));
			m_processBrushes[0].cacheFetchTest = CreateSolidBrush(RGB(150, 150, 200));
			m_processBrushes[1].cacheFetchTest = CreateSolidBrush(RGB(170, 170, 200));
			m_processBrushes[0].cacheFetchDownload = CreateSolidBrush(RGB(150, 150, 200));
			m_processBrushes[1].cacheFetchDownload = CreateSolidBrush(RGB(170, 170, 200));
			m_processBrushes[0].warning = CreateSolidBrush(RGB(170, 170, 0));
			m_processBrushes[1].warning = CreateSolidBrush(RGB(170, 170, 0));

			m_backgroundBrush = GetSysColorBrush(0);
			m_separatorPen = CreatePen(PS_SOLID, 1, RGB(180, 180, 180));
			m_tooltipBackgroundBrush = GetSysColorBrush(COLOR_INFOBK);
			m_checkboxPen = CreatePen(PS_SOLID, 1, RGB(130, 130, 130));

			m_sendColor = RGB(0, 170, 0); // Green
			m_recvColor = RGB(63, 72, 204); // Blue
			m_cpuColor = RGB(200, 130, 0); // Orange
			m_memColor = RGB(170, 0, 255); // Purple
			m_driveColor = RGB(255, 115, 96);
			m_activeProcColor = RGB(0, 170, 170);
		}

		m_textPen = CreatePen(PS_SOLID, 1, m_textColor);
		m_sendPen = CreatePen(PS_SOLID, 1, m_sendColor);
		m_recvPen = CreatePen(PS_SOLID, 1, m_recvColor);
		m_cpuPen = CreatePen(PS_SOLID, 1, m_cpuColor);
		m_memPen = CreatePen(PS_SOLID, 1, m_memColor);
		m_drivePen = CreatePen(PS_SOLID, 1, m_driveColor);
		m_activeProcPen = CreatePen(PS_SOLID, 1, m_activeProcColor);
	}

	void VisualizerWin::ThreadLoop()
	{
		if (m_config.parent)
		{
			SetProcessDpiAwareness(PROCESS_SYSTEM_DPI_AWARE);
		}

		InitBrushes();

		LOGBRUSH br = { 0 };
		GetObject(m_backgroundBrush, sizeof(br), &br);
		m_processUpdatePen = CreatePen(PS_SOLID, 2, RGB(GetRValue(br.lbColor), GetGValue(br.lbColor), GetBValue(br.lbColor)));

		HINSTANCE hInstance = GetModuleHandle(NULL);
		int winPosX = m_config.x;
		int winPosY = m_config.y;
		int winWidth = m_config.width;
		int winHeight = m_config.height;

		RECT rectCombined;
		SetRectEmpty(&rectCombined);
		EnumDisplayMonitors(0, 0, [](HMONITOR hMon,HDC hdc,LPRECT lprcMonitor,LPARAM pData)
			{
				RECT* rectCombined = reinterpret_cast<RECT*>(pData);
				UnionRect(rectCombined, rectCombined, lprcMonitor);
				return TRUE;
			}, (LPARAM)&rectCombined);

		winPosX = Max(int(rectCombined.left), winPosX);
		winPosY = Max(int(rectCombined.top), winPosY);
		winPosX = Min(int(rectCombined.right) - winWidth, winPosX);
		winPosY = Min(int(rectCombined.bottom) - winHeight, winPosY);

		WNDCLASSEX wndClassEx;
		ZeroMemory(&wndClassEx, sizeof(wndClassEx));
		wndClassEx.cbSize = sizeof(wndClassEx);
		wndClassEx.style = CS_HREDRAW | CS_VREDRAW;
		wndClassEx.lpfnWndProc = &StaticWinProc;
		wndClassEx.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(123));
		wndClassEx.hCursor = 0;
		wndClassEx.hInstance = hInstance;
		wndClassEx.hbrBackground = NULL;
		wndClassEx.lpszClassName = TEXT("UbaVisualizer");
		ATOM wndClassAtom = RegisterClassEx(&wndClassEx);
		const TCHAR* windowClassName = MAKEINTATOM(wndClassAtom);

		auto unreg = MakeGuard([&]() { UnregisterClass(windowClassName, hInstance); });

		UpdateDefaultFont();

		UpdateProcessFont();

		const TCHAR* fontName = TEXT("Consolas");
		m_popupFont.handle = CreateFontW(-12, 0, 0, 0, FW_NORMAL, false, false, false, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, fontName);
		m_popupFont.height = 14;
		//m_popupFont = (HFONT)GetStockObject(SYSTEM_FIXED_FONT);

		DWORD scrollbarFlags = 0;
		m_verticalScrollBarEnabled = !ActiveProcessesShouldFillHeight();
		if (m_verticalScrollBarEnabled)
			scrollbarFlags |= WS_VSCROLL;
		m_horizontalScrollBarEnabled = !m_config.AutoScaleHorizontal;
		if (m_horizontalScrollBarEnabled)
			scrollbarFlags |= WS_HSCROLL;

		DWORD windowStyle = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_CLIPCHILDREN | scrollbarFlags;

		DWORD exStyle = 0;
		if (m_config.parent)
			windowStyle = WS_POPUP | scrollbarFlags;

		StringBuffer<> title;
		GetTitlePrefix(title).Append(L"Initializing...");

		HWND hwnd = CreateWindowEx(exStyle, windowClassName, title.data, windowStyle, winPosX, winPosY, winWidth, winHeight, NULL, NULL, hInstance, this);
		SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)this);
		m_hwnd = hwnd;

		auto destroyWin = [&]()
			{
				if (m_hwnd)
				{
					if (m_config.AutoSaveSettings)
						SaveSettings();
					DestroyWindow(m_hwnd);
					m_hwnd = 0;
				}
			};

		BOOL cloak = TRUE;
		DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak));
		auto exitCloak = MakeGuard([&]() { cloak = FALSE; DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &cloak, sizeof(cloak)); });

		if (m_config.DarkMode)
			UpdateTheme();

		{
			RECT clientRect;
			GetClientRect(m_hwnd, &clientRect);
			PaintContextWin context(*this, NULL, NULL, clientRect);
			HitTestResult res;
			HitTest(res, context, { -1, -1 });
		}

		if (m_config.parent)
		{
			exitCloak.Execute();

			// If not child it will not propagate keyboard presses etc to parent
			SetWindowLong(hwnd, GWL_STYLE, WS_CHILD | scrollbarFlags);

			m_parentHwnd = (HWND)(uintptr_t)m_config.parent;
			if (!SetParent(hwnd, m_parentHwnd))
				m_logger.Error(L"SetParent failed using parentHwnd 0x%llx", m_parentHwnd);

			UpdateWindow(m_hwnd);
			UpdateScrollbars(true);
			PostMessage(m_parentHwnd, 0x0444, 0, (LPARAM)hwnd);
		}
		else
		{
			ShowWindow(hwnd, SW_SHOW);
			UpdateWindow(m_hwnd);
			UpdateScrollbars(true);
			exitCloak.Execute();
		}

		m_startTime = GetTime();

		while (m_looping)
		{
			DWORD timeoutMs = 2000;
			DWORD result = MsgWaitForMultipleObjects(0, NULL, FALSE, timeoutMs, QS_ALLINPUT);
			if (result == WAIT_TIMEOUT)
				continue;
			if (result != WAIT_OBJECT_0)
				break;
			MSG msg;
			while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
			{
				TranslateMessage(&msg);
				DispatchMessage(&msg);

				// It may happen that we receive the WM_DESTOY message from within the DistpachMessage above and handle it directly in WndProc.
				// So before trying to call GetMessage again, we just need to validate that m_looping is still true otherwise we could end
				// up waiting forever for this thread to exit.
				if (!m_looping || msg.message == WM_QUIT || msg.message == WM_DESTROY || msg.message == WM_CLOSE)
				{
					destroyWin();
					m_looping = false;
					if (m_listenTimeout.IsCreated())
						m_listenTimeout.Set();
					break;
				}
			}
		}

		destroyWin();
	}

	void VisualizerWin::Pause(bool pause)
	{
		if (m_paused == pause)
			return;

		m_paused = pause;
		if (pause)
		{
			m_pauseStart = GetTime();
		}
		else
		{
			m_replay = 1;
			m_pauseTime += GetTime() - m_pauseStart;
			m_traceView.finished = false;
			SetTimer(m_hwnd, 0, 200, NULL);
		}
	}

	void VisualizerWin::StartDragToScroll(const POINT& anchor)
	{
		// Uses reference-counter method since multiple input events (left and middle mouse button) can trigger the drag-to-scroll mechansim
		if (m_dragToScrollCounter == 0)
		{
			m_processSelected = false;
			m_sessionSelectedIndex = ~0u;
			m_statsSelected = false;
			m_activeProcessGraphSelected = false;
			m_buttonSelected = ~0u;
			m_timelineSelected = 0;
			m_fetchedFilesSelected = ~0u;
			m_workSelected = false;
			m_hyperLinkSelected.clear();
			m_autoScroll = false;
			m_mouseAnchor = { anchor.x, anchor.y };
			m_scrollAtAnchorX = m_scrollPosX;
			m_scrollAtAnchorY = m_scrollPosY;
			SetCapture(m_hwnd);
			Redraw(false);
		}
		++m_dragToScrollCounter;
	}

	void VisualizerWin::StopDragToScroll()
	{
		if (m_dragToScrollCounter > 0)
			--m_dragToScrollCounter;
		if (m_dragToScrollCounter != 0)
			return;

		ReleaseCapture();
		if (UpdateSelection())
			Redraw(false);
	}

	void VisualizerWin::SaveSettings()
	{
		RECT rect;
		GetWindowRect(m_hwnd, &rect);

		m_config.x = rect.left;
		m_config.y = rect.top;
		m_config.width = rect.right - rect.left;
		m_config.height = rect.bottom - rect.top;
		m_config.Save(m_logger);
	}

	void VisualizerWin::DirtyBitmaps(bool full)
	{
		for (auto& session : m_traceView.sessions)
			for (auto& processor : session.processors)
				for (auto& process : processor.processes)
				{
					process.bitmapDirty = true;
					if (full)
						process.bitmap = 0;
				}

		for (auto& workTrack : m_traceView.workTracks)
			for (auto& work : workTrack.records)
			{
				work.bitmapDirty = true;
				if (full)
					work.bitmap = 0;
			}

		if (!full)
			return;

		for (HBITMAP bm : m_textBitmaps)
			DeleteObject(bm);
		DeleteObject(m_lastBitmap);
		m_textBitmaps.clear();
		m_lastBitmapOffset = BitmapCacheHeight;
		m_lastBitmap = 0;
	}

	void Visualizer::UpdateFont(Font& font, int height, bool createUnderline)
	{
		font.height = height;

		int fh = height;
		font.offset = 0;
		if (height <= 13)
		{
			++fh;
			--font.offset;
		}
		if (height <= 11)
			++fh;
		if (height <= 9)
			++fh;
		if (height <= 8)
			++fh;
		if (height <= 6)
			++fh;
		if (height <= 4)
			--font.offset;

		if (font.handle)
			DeleteObject(font.handle);
		if (font.handleUnderlined)
			DeleteObject(font.handleUnderlined);

		//NONCLIENTMETRICS nonClientMetrics;
		//nonClientMetrics.cbSize = sizeof(nonClientMetrics);
		//SystemParametersInfo(SPI_GETNONCLIENTMETRICS, sizeof(nonClientMetrics), &nonClientMetrics, 0);
		//m_font = (HFONT)CreateFontIndirect(&nonClientMetrics.lfMessageFont);

		font.handle = CreateFontW(4 - fh, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, m_config.fontName.c_str());
		if (createUnderline)
			font.handleUnderlined = CreateFontW(4 - fh, 0, 0, 0, FW_NORMAL, 0, 1, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, m_config.fontName.c_str());
	}

	void VisualizerWin::UpdateDefaultFont()
	{
		UpdateFont(m_defaultFont, m_config.fontSize, true);
		m_sessionStepY = m_defaultFont.height + 4;

		m_timelineFont = m_defaultFont;
	}

	void VisualizerWin::UpdateProcessFont()
	{
		m_zoomValue = 1.0f + float(m_config.boxHeight) / 30.0f;
		int fontHeight = Max(int(m_config.boxHeight) - 2, 1);
		UpdateFont(m_processFont, fontHeight, false);
		m_progressRectLeft = int(13 + float(m_processFont.height) * 1.5f);
		DirtyBitmaps(true);
	}

	void VisualizerWin::ChangeFontSize(int offset)
	{
		m_config.fontSize += offset;
		m_config.fontSize = Max(m_config.fontSize, 10u);
		UpdateDefaultFont();
		Redraw(true);
	}

	void VisualizerWin::Redraw(bool now)
	{
		u32 flags = RDW_INVALIDATE;
		if (now)
			flags |= RDW_UPDATENOW;
		RedrawWindow(m_hwnd, NULL, NULL, flags);

		u32 activeProcessCount = u32(m_trace.m_activeProcesses.size());
		for (u32 i=0; i!=sizeof_array(m_activeProcessCountHistory); ++i)
			m_activeProcessCountHistory[i] = activeProcessCount;
	}

	void VisualizerWin::PaintClient(const Function<void(HDC hdc, HDC memDC, RECT& clientRect)>& paintFunc)
	{
		HDC hdc = GetDC(m_hwnd);

		RECT rect;
		GetClientRect(m_hwnd, &rect);

		HDC memDC = CreateCompatibleDC(hdc);

		if (!EqualRect(&m_cachedBitmapRect, &rect))
		{
			if (m_cachedBitmap)
				DeleteObject(m_cachedBitmap);
			m_cachedBitmap = CreateCompatibleBitmap(hdc, rect.right - rect.left, rect.bottom - rect.top);
			m_cachedBitmapRect = rect;
		}
		HGDIOBJ oldBmp = SelectObject(memDC, m_cachedBitmap);

		if (!m_isInPaint)
		{
			m_isInPaint = true;
			paintFunc(hdc, memDC, rect);
			m_isInPaint = false;
		}

		SelectObject(memDC, oldBmp);
		DeleteDC(memDC);

		ReleaseDC(m_hwnd, hdc);
	}

	void VisualizerWin::PaintEmptyScreen(PaintContext& context)
	{
		if (m_parentHwnd)
			return;

		StringBuffer<> str[2];
		if (!m_fileName.IsEmpty())
		{
			str[0].Append(TCV("Loading trace file"));
		}
		else
		{
			str[1].Append(TCV("Click here to open trace file"));
			if (m_listenChannel.count)
			{
				str[0].Appendf(TC("Listening for new sessions on channel '%s'"), m_listenChannel.data);
				str[1].Append(TCV(" instead"));
			}
			else
				str[0].Append(TCV("No trace active"));
		}
		context.SetActiveFont(m_popupFont);
		context.DrawCenteredText(str, 2, false);
	}

	void VisualizerWin::FinishIncompatible()
	{
		StringBuffer<> title;
		SetWindowTextW(m_hwnd, GetTitlePrefix(title).Appendf(L" (Listening for new sessions on channel '%s')", m_listenChannel.data).data);
	}

	void VisualizerWin::WriteProcessStats(Logger& out, const TraceView::Process& process)
	{
		bool hasExited = process.stop != ~u64(0);
		out.Info(L"  %ls", process.description.c_str());
		out.Info(L"  ProcessId: %u", process.id);
		out.Info(L"  Start:     %ls", TimeToText(process.start, true).str);
		if (hasExited)
			out.Info(L"  Duration:  %ls", TimeToText(process.stop - process.start, true).str);
		if (hasExited && process.exitCode != 0)
			out.Info(L"  ExitCode:  %u", process.exitCode);

		if (process.stop != ~u64(0))
		{
			out.Info(L"");

			BinaryReader reader(process.stats.data(), 0, process.stats.size());
			ProcessStats processStats;
			SessionStats sessionStats;
			StorageStats storageStats;
			KernelStats kernelStats;

			processStats.Read(reader, m_traceView.version);
			if (reader.GetLeft())
			{
				if (process.isRemote || (m_traceView.version >= 36 && !process.isReuse))
					sessionStats.Read(reader, m_traceView.version);
				storageStats.Read(reader, m_traceView.version);
				kernelStats.Read(reader, m_traceView.version);
			}

			out.Info(L"  ----------- Detours stats -----------");
			processStats.Print(out, m_traceView.frequency);

			if (!sessionStats.IsEmpty())
			{
				out.Info(L"");
				out.Info(L"  ----------- Session stats -----------");
				sessionStats.Print(out, m_traceView.frequency);
			}

			if (!storageStats.IsEmpty())
			{
				out.Info(L"");
				out.Info(L"  ----------- Storage stats -----------");
				storageStats.Print(out, m_traceView.frequency);
			}

			if (!kernelStats.IsEmpty())
			{
				out.Info(L"");
				out.Info(L"  ----------- Kernel stats ------------");
				kernelStats.Print(out, false, m_traceView.frequency);
			}

			PrintCacheWriteStats(out, process.id);
		}
	}

	void VisualizerWin::WriteWorkStats(Logger& out, const TraceView::WorkRecord& record)
	{
		out.Info(L"  %ls", record.description);
		out.Info(L"  Start:     %ls", TimeToText(record.start, true).str);
		if (record.stop != ~u64(0))
			out.Info(L"  Duration:  %ls", TimeToText(record.stop - record.start, true).str);
		for (auto& e : record.entries)
			out.Info(L"   %ls (%ls)", e.text, TimeToText(e.time - record.start).str);
	}

	void VisualizerWin::CopyTextToClipboard(const TString& str)
	{
		if (!OpenClipboard(m_hwnd))
			return;
		if (auto hglbCopy = GlobalAlloc(GMEM_MOVEABLE, (str.size() + 1) * sizeof(TCHAR)))
		{
			if (auto lptstrCopy = GlobalLock(hglbCopy))
			{
				memcpy(lptstrCopy, str.data(), (str.size() + 1) * sizeof(TCHAR));
				GlobalUnlock(hglbCopy);
				EmptyClipboard();
				SetClipboardData(CF_UNICODETEXT, hglbCopy);
			}
		}
		CloseClipboard();
	}

	void VisualizerWin::UnselectAndRedraw()
	{
		if (Unselect() || m_config.showCursorLine)
			Redraw(false);
	}

	bool VisualizerWin::UpdateAutoscroll()
	{
		if (!m_autoScroll)
			return false;

		u64 playTime = GetPlayTime();


		RECT rect;
		GetClientRect(m_hwnd, &rect);
		if (rect.right == 0)
			return false;

		float timeS = TimeToS(playTime);

		if (m_config.AutoScaleHorizontal)
		{
			m_scrollPosX = 0;
			timeS = Max(timeS, 20.0f/m_zoomValue);
			m_config.horizontalScaleValue = Max(float(rect.right - m_progressRectLeft - 2)/(m_zoomValue*timeS*50.0f), 0.001f);
			return true;
		}
		else
		{
			float oldScrollPosX = m_scrollPosX;
			m_scrollPosX = Min(0.0f, (float)rect.right - timeS*50.0f*m_config.horizontalScaleValue*m_zoomValue - float(m_progressRectLeft));
			return oldScrollPosX != m_scrollPosX;
		}
	}

	bool VisualizerWin::UpdateSelection()
	{
		if (!m_mouseOverWindow || m_dragToScrollCounter > 0)
			return false;
		POINT pos;
		GetCursorPos(&pos);
		ScreenToClient(m_hwnd, &pos);

		HitTestResult res;
		{
			RECT clientRect;
			GetClientRect(m_hwnd, &clientRect);
			PaintContextWin context(*this, NULL, NULL, clientRect);
			HitTest(res, context, pos);
		}
		m_activeSection = res.section;

		if (res.processSelected == m_processSelected && res.processLocation == m_processSelectedLocation &&
			res.sessionSelectedIndex == m_sessionSelectedIndex &&
			res.statsSelected == m_statsSelected && memcmp(&res.stats, &m_stats, sizeof(Stats)) == 0 &&
			res.buttonSelected == m_buttonSelected && res.timelineSelected == m_timelineSelected &&
			res.activeProcessGraphSelected == m_activeProcessGraphSelected && 
			res.activeProcessCount == m_activeProcessCount && 
			res.fetchedFilesSelected == m_fetchedFilesSelected &&
			res.workSelected == m_workSelected && res.workTrack == m_workTrack && res.workIndex == m_workIndex &&
			res.hyperLink == m_hyperLinkSelected)
			return false;
		m_processSelected = res.processSelected;
		m_processSelectedLocation = res.processLocation;
		m_sessionSelectedIndex = res.sessionSelectedIndex;
		m_statsSelected = res.statsSelected;
		m_stats = res.stats;
		m_activeProcessGraphSelected = res.activeProcessGraphSelected;
		m_activeProcessCount = res.activeProcessCount;
		m_buttonSelected = res.buttonSelected;
		m_timelineSelected = res.timelineSelected;
		m_fetchedFilesSelected = res.fetchedFilesSelected;
		m_workSelected = res.workSelected;
		m_workTrack = res.workTrack;
		m_workIndex = res.workIndex;
		m_hyperLinkSelected = res.hyperLink;
		return true;
	}

	void VisualizerWin::UpdateScrollbars(bool redraw)
	{
		RECT rect;
		GetClientRect(m_hwnd, &rect);

		SCROLLINFO si;
		si.cbSize = sizeof(SCROLLINFO);
		si.fMask = SIF_ALL | SIF_DISABLENOSCROLL;
		si.nMin = 0;
		si.nMax = m_contentHeight;
		si.nPage = int(rect.bottom);
		si.nPos = -int(m_scrollPosY);
		si.nTrackPos = 0;

		bool updateFrame = false;
		if (ActiveProcessesShouldFillHeight())
		{
			if (m_verticalScrollBarEnabled)
			{
				SetWindowLong(m_hwnd, GWL_STYLE, GetWindowLong(m_hwnd, GWL_STYLE) & ~WS_VSCROLL);
				m_verticalScrollBarEnabled = false;
				updateFrame = true;
			}
		}
		else
		{
			if (!m_verticalScrollBarEnabled)
			{
				SetWindowLong(m_hwnd, GWL_STYLE, GetWindowLong(m_hwnd, GWL_STYLE) | WS_VSCROLL);
				m_verticalScrollBarEnabled = true;
				updateFrame = true;
			}
			SetScrollInfo(m_hwnd, SB_VERT, &si, redraw);
		}

		if (m_config.AutoScaleHorizontal)
		{
			if (m_horizontalScrollBarEnabled)
			{
				SetWindowLong(m_hwnd, GWL_STYLE, GetWindowLong(m_hwnd, GWL_STYLE) & ~WS_HSCROLL);
				m_horizontalScrollBarEnabled = false;
				updateFrame = true;
			}
		}
		else
		{
			if (!m_horizontalScrollBarEnabled)
			{
				SetWindowLong(m_hwnd, GWL_STYLE, GetWindowLong(m_hwnd, GWL_STYLE) | WS_HSCROLL);
				m_horizontalScrollBarEnabled = true;
				updateFrame = true;
			}

			si.nMax = m_contentWidth;
			si.nPage = rect.right;
			si.nPos = -int(m_scrollPosX);
			SetScrollInfo(m_hwnd, SB_HORZ, &si, redraw);
		}

		if (updateFrame)
			SetWindowPos(m_hwnd, NULL, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
	}

	void VisualizerWin::UpdateTheme()
	{
		SetWindowTheme(m_hwnd, m_config.DarkMode ? L"DarkMode_Explorer" : L"Explorer", NULL);
		SendMessageW(m_hwnd, WM_THEMECHANGED, 0, 0);
		BOOL useDarkMode = m_config.DarkMode;
		u32 attribute = 20; // DWMWA_USE_IMMERSIVE_DARK_MODE
		DwmSetWindowAttribute(m_hwnd, attribute, &useDarkMode, sizeof(useDarkMode));
	}

	bool Visualizer::ActiveProcessesShouldFillHeight()
	{
		return !m_config.showDetailedData && !m_config.showTitleBars && !m_config.showCpuMemStats && !m_config.showNetworkStats && !m_config.showDriveStats && !m_config.showProcessBars;
	}

	StringBuffer<128> Visualizer::GetWorldTime(u64 time)
	{
		return GetWorldTime(TimeToS(time));
	}

	StringBuffer<128> Visualizer::GetWorldTime(float seconds)
	{
		return StringBuffer<128>(DateToText(float(m_traceView.traceSystemStartTimeUs / 1'000'000) + seconds).str);
	}

	void VisualizerWin::PostNewTrace(u32 replay, bool paused)
	{
		KillTimer(m_hwnd, 0);
		PostMessage(m_hwnd, WM_NEWTRACE, replay, paused);
	}

	void VisualizerWin::PostNewTitle(const StringView& title)
	{
#if !defined( __clang_analyzer__ )
		PostMessage(m_hwnd, WM_SETTITLE, 0, (LPARAM)_wcsdup(title.data));
#endif
	}

	void VisualizerWin::PostQuit()
	{
		m_looping = false;
		PostMessage(m_hwnd, WM_USER+666, 0, 0);
	}

	LRESULT VisualizerWin::WinProc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam)
	{
		switch (Msg)
		{
		case WM_SETTITLE:
		{
			auto title = (wchar_t*)lParam;
			SetWindowTextW(hWnd, title);
			free(title);
			break;
		}
		case WM_NEWTRACE:
		{
			m_replay = u32(wParam);
			m_paused = lParam;
			m_autoScroll = true;
			m_scrollPosX = 0;
			m_scrollPosY = 0;
			Reset();
			StringBuffer<> title;
			GetTitlePrefix(title);

			auto g = MakeGuard([&]()
				{
					Redraw(true);
					UpdateScrollbars(true);
				});

			if (m_client)
			{
				if (!m_trace.StartReadClient(m_traceView, *m_client))
				{
					m_clientDisconnect.Set();
					return false;
				}
				m_namedTrace.Clear().Append(m_newTraceName);
				m_traceView.finished = false;
			}
			else if (!m_fileName.IsEmpty())
			{
				m_trace.ReadFile(m_traceView, m_fileName.data, m_replay != 0);
				m_traceView.finished = m_replay == 0;
				PostNewTitle(GetTitlePrefix(title).Appendf(L"%s (v%u) - %s", m_fileName.data, m_traceView.version, GetWorldTime((u64)0).data));
			}
			else if (m_usingNamed)
			{
				if (!m_trace.StartReadNamed(m_traceView, m_newTraceName.data, true, m_replay != 0))
					return false;
				m_namedTrace.Clear().Append(m_newTraceName);
				m_traceView.finished = false;
				PostNewTitle(GetTitlePrefix(title).Appendf(L"%s (Listening for new sessions on channel '%s')", m_namedTrace.data, m_listenChannel.data));
			}

			SetTimer(m_hwnd, 0, 200, NULL);
			return 0;
		}

		case WM_SYSCOMMAND:
			// Don't send this message through DefWindowProc as it will destroy the window 
			// and GetMessage will stay stuck indefinitely.
			if (wParam == SC_CLOSE)
			{
				PostQuit();
				return 0;
			}
			break;

		case WM_DESTROY:
			PostQuit();
			return 0;

		case WM_ERASEBKGND:
			return 1;

		case WM_PAINT:
		{
			u64 start = GetTime();
			PaintClient([&](HDC hdc, HDC memDC, RECT& rect)
				{
					FillRect(memDC, &rect, m_backgroundBrush);
					SetBkColor(memDC, m_config.DarkMode ? RGB(70, 70, 70) : RGB(180, 180, 180));

					HDC textDC = CreateCompatibleDC(memDC);
					SetTextColor(textDC, m_textColor);
					SelectObject(textDC, m_processFont.handle);
					SelectObject(textDC, GetStockObject(NULL_BRUSH));
					SetBkMode(textDC, TRANSPARENT);

					HBITMAP nullBmp = CreateCompatibleBitmap(memDC, 1, 1);
					HBITMAP oldBmp = (HBITMAP)SelectObject(textDC, nullBmp);

					PaintContextWin context(*this, m_hwnd, memDC, rect, textDC);
					PaintAll(context, rect);

					SelectObject(textDC, oldBmp);
					DeleteObject(nullBmp);
					DeleteDC(textDC);

					BitBlt(hdc, 0, 0, rect.right - rect.left, rect.bottom - rect.top, memDC, 0, 0, SRCCOPY);
				});
			m_lastPaintTimeMs = TimeToMs(GetTime() - start);
			break;
		}
		case WM_SIZE:
		{
			int height = HIWORD(lParam);
			if (m_contentHeight && m_contentHeight + int(m_scrollPosY) < height)
				m_scrollPosY = float(Min(0, height - m_contentHeight));
			int width = LOWORD(lParam);
			if (m_contentWidth && m_contentWidth + int(m_scrollPosX) < width)
				m_scrollPosX = float(Min(0, width - m_contentWidth));
			UpdateScrollbars(true);
			break;
		}
		case WM_TIMER:
		{
			if (m_handlingTimer) // This is to prevent hangs caused by message boxes from asserts
				break;
			m_handlingTimer = true;

			bool changed = false;
			if (!m_paused)
			{
				u64 timeOffset = (GetTime() - m_startTime - m_pauseTime) * m_replay;
				if (!m_fileName.IsEmpty())
				{
					if (m_replay)
						m_trace.UpdateReadFile(m_traceView, timeOffset, changed);
				}
				else if (m_client)
				{
					if (!m_trace.UpdateReadClient(m_traceView, *m_client, changed))
						m_clientDisconnect.Set();
				}
				else if (m_usingNamed)
				{
					if (!m_trace.UpdateReadNamed(m_traceView, m_replay ? timeOffset : ~u64(0), changed))
						if (m_listenTimeout.IsCreated())
							m_listenTimeout.Set();
				}
			}

			if (m_traceView.finished)
			{
				m_autoScroll = false;
				KillTimer(m_hwnd, 0);
				changed = true;
			}

			changed = UpdateAutoscroll() || changed;
			changed = UpdateSelection() || changed;
			if (changed && !IsIconic(m_hwnd))
			{
				UpdateScrollbars(true);

				RedrawWindow(m_hwnd, NULL, NULL, RDW_INVALIDATE); // Don't use RDW_UPDATENOW.. it will cause stutter
				u32 waitTime = 60u;//u32(Min(m_lastPaintTimeMs * 5, 200ull));
				if (!m_traceView.finished)
					SetTimer(m_hwnd, 0, waitTime, NULL);
			}

			m_handlingTimer = false;
			break;
		}
		case WM_MOUSEWHEEL:
		{
			if (m_dragToScrollCounter > 0)
				break;

			int delta = GET_WHEEL_DELTA_WPARAM(wParam);
			bool controlDown = GetAsyncKeyState(VK_CONTROL) & (1<<15);
			bool shiftDown = GetAsyncKeyState(VK_LSHIFT) & (1<<15);

			if (m_config.ScaleHorizontalWithScrollWheel || controlDown || shiftDown)
			{
				if (m_activeSection == 2 || !controlDown) // process bars
				{
					RECT r;
					GetClientRect(hWnd, &r);

					// Use mouse cursor as scroll anchor point
					POINT cursorPos = {};
					GetCursorPos(&cursorPos);
					ScreenToClient(m_hwnd, &cursorPos);

					float horizontalScaleValue = m_config.horizontalScaleValue;
					float newScaleValue = horizontalScaleValue;
					int newBoxHeight = m_config.boxHeight;

					if (controlDown)
					{
						if (delta < 0)
						{
							if (newBoxHeight > 1)
								--newBoxHeight;
						}
						else if (delta > 0)
							++newBoxHeight;
					}
					else
						newScaleValue = Max(horizontalScaleValue + horizontalScaleValue*float(delta)*0.0006f, 0.001f);

					// TODO: m_progressRectLeft changes with zoom so anchor logic is wrong
					const float scrollAnchorOffsetX = float(cursorPos.x) - float(m_progressRectLeft);
					const float scrollAnchorOffsetY = 0;//float(cursorPos.y)*m_zoomValue;// - m_progressRectLeft;

					float oldZoomValue = m_zoomValue;
					if (newBoxHeight != int(m_config.boxHeight))
					{
						m_config.boxHeight = newBoxHeight;
						UpdateProcessFont();
					}

					m_scrollPosY = Min(0.0f, float(m_scrollPosY - scrollAnchorOffsetY)*(m_zoomValue/oldZoomValue) + scrollAnchorOffsetY);
					m_scrollPosX = Min(0.0f, float(m_scrollPosX - scrollAnchorOffsetX)*(m_zoomValue/oldZoomValue)*(newScaleValue/horizontalScaleValue) + scrollAnchorOffsetX);//LOWORD(lParam);

					if (horizontalScaleValue != newScaleValue)
						m_config.horizontalScaleValue = newScaleValue;


					UpdateAutoscroll();
					UpdateSelection();

					int minScroll = r.right - m_contentWidth;
					m_scrollPosX = Min(0.0f, Max(m_scrollPosX, float(minScroll)));
					m_scrollPosY = Min(0.0f, Max(m_scrollPosY, float(r.bottom - m_contentHeight)));

					//if (!m_traceView.finished && m_scrollPosX <= minScroll)
					//	m_autoScroll = true;


					if (m_config.ShowReadWriteColors)
						for (auto& session : m_traceView.sessions)
							for (auto& processor : session.processors)
								for (auto& process : processor.processes)
									//if (TimeToMs(process.writeFilesTime, m_traceView.frequency) >= 300 || TimeToMs(process.createFilesTime, m_traceView.frequency) >= 300)
									process.bitmapDirty = true;
				}
				else if (m_activeSection == 1) // active processes
				{
					if (delta < 0)
						m_config.maxActiveProcessHeight = Max(m_config.maxActiveProcessHeight - 1u, 5u);
					else if (delta > 0)
						m_config.maxActiveProcessHeight = Min(m_config.maxActiveProcessHeight + 1u, 32u);
				}
				else if (m_activeSection == 0 || m_activeSection == 3) // status/timeline
				{
					if (delta < 0)
						m_config.fontSize -= 1;
					else if (delta > 0)
						m_config.fontSize += 1;
					UpdateDefaultFont();
				}
				UpdateScrollbars(true);
				Redraw(false);
			}
			else
			{
				RECT r;
				GetClientRect(hWnd, &r);
				float oldScrollY = m_scrollPosY;
				m_scrollPosY = m_scrollPosY + float(delta);
				m_scrollPosY = Min(Max(m_scrollPosY, float(r.bottom - m_contentHeight)), 0.0f);
				if (oldScrollY != m_scrollPosY)
				{
					UpdateScrollbars(true);
					Redraw(false);
				}
			}
			break;
		}
		case WM_NCHITTEST:
			if (m_parentHwnd)
				return HTCLIENT;
			break;
		case WM_MOUSEMOVE:
		{
			//m_logger.Info(TC("Section: %u"), m_activeSection);

			POINTS p = MAKEPOINTS(lParam);
			POINT pos{ p.x, p.y };
			if (m_dragToScrollCounter > 0)
			{
				RECT r;
				GetClientRect(hWnd, &r);

				if (m_contentHeight <= r.bottom)
					m_scrollPosY = 0;
				else
					m_scrollPosY = Max(Min(m_scrollAtAnchorY + float(pos.y - m_mouseAnchor.y), 0.0f), float(r.bottom - m_contentHeight));

				if (m_contentWidth <= r.right)
					m_scrollPosX = 0;
				else
				{
					int minScroll = r.right - m_contentWidth;
					m_scrollPosX = Max(Min(m_scrollAtAnchorX + float(pos.x - m_mouseAnchor.x), 0.0f), float(minScroll));
					if (!m_traceView.finished && m_scrollPosX <= float(minScroll))
						m_autoScroll = true;
				}
				UpdateScrollbars(true);
				Redraw(false);
			}
			else
			{
				if (UpdateSelection() || m_config.showCursorLine)
					Redraw(false);
			}

			TRACKMOUSEEVENT tme;
			tme.cbSize = sizeof(tme);
			tme.dwFlags = TME_LEAVE;
			tme.hwndTrack = hWnd;
			TrackMouseEvent(&tme);
			m_mouseOverWindow = true;
			break;
		}
		case WM_MOUSELEAVE:
			m_mouseOverWindow = false;
			TRACKMOUSEEVENT tme;
			tme.cbSize = sizeof(tme);
			tme.dwFlags = TME_CANCEL;
			tme.hwndTrack = hWnd;
			TrackMouseEvent(&tme);

			if (!m_showPopup)
				UnselectAndRedraw();
			break;

		case WM_MBUTTONDOWN:
		{
			POINTS p = MAKEPOINTS(lParam);
			StartDragToScroll(POINT{ p.x, p.y });
			break;
		}

		case WM_LBUTTONDOWN:
		{
			if (!m_parentHwnd && m_traceView.sessions.empty())
			{
				RECT r;
				GetClientRect(hWnd, &r);
				int centerHrz = r.right/2;
				int centerVrt = r.bottom/2;
				r = { centerHrz, centerVrt, centerHrz, centerVrt };
				InflateRect(&r, 180, 40);
				POINTS p = MAKEPOINTS(lParam);
				if (PtInRect(&r, { p.x, p.y }))
				{
					OPENFILENAME ofn;
					tchar szFile[MAX_PATH] = TC("");
					ZeroMemory(&ofn, sizeof(ofn));
					ofn.lStructSize = sizeof(ofn);
					ofn.hwndOwner = m_hwnd;
					ofn.lpstrFilter = L"Uba Files\0*.uba\0All Files\0*.*\0";
					ofn.lpstrFile = szFile;
					ofn.nMaxFile = MAX_PATH;
					ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

					if (GetOpenFileName(&ofn))
					{
						m_fileName.Append(szFile);
						PostNewTrace(0, false);
					}
				}
				break;
			}

			if (m_buttonSelected != ~0u)
			{
				bool* values = &m_config.showProgress;
				values[m_buttonSelected] = !values[m_buttonSelected];

				RECT clientRect;
				GetClientRect(m_hwnd, &clientRect);
				PaintContextWin context(*this, NULL, NULL, clientRect);
				HitTestResult res;
				HitTest(res, context, { -1, -1 });
				UpdateScrollbars(true);
				Redraw(false);
			}
			else if (m_timelineSelected != 0)
			{
				if (!m_client) // Does not work for network streams
				{
					float timelineSelected = Max(m_timelineSelected, 0.0f);
					Reset();

					bool changed;
					u64 time = MsToTime(u64(timelineSelected * 1000.0));

					if (!m_fileName.IsEmpty())
					{
						if (!m_trace.ReadFile(m_traceView, m_fileName.data, true))
							return false;
					}
					else
					{
						if (!m_trace.StartReadNamed(m_traceView, nullptr, true, true))
							return false;
						if (m_traceView.realStartTime + time > m_startTime)
							time = m_startTime - m_traceView.realStartTime;
					}

					m_traceView.finished = false;
					if (!m_fileName.IsEmpty())
						m_trace.UpdateReadFile(m_traceView, time, changed);
					else if (m_usingNamed)
						m_trace.UpdateReadNamed(m_traceView, time, changed);

					m_pauseStart = m_startTime + time;
					m_pauseTime = m_startTime - m_pauseStart;

					if (!m_paused)
					{
						m_autoScroll = true;
						m_replay = 1;
						SetTimer(m_hwnd, 0, 200, NULL);
					}
					else
					{
						m_pauseTime = 0;
					}

					RECT r;
					GetClientRect(hWnd, &r);

					HitTestResult res;
					PaintContextWin context(*this, NULL, NULL, r);
					HitTest(res, context, { -1, -1 });

					m_scrollPosX = Min(Max(m_scrollPosX, float(r.right - m_contentWidth)), 0.0f);
					m_scrollPosY = Min(0.0f, Max(m_scrollPosY, float(r.bottom - m_contentHeight)));

					UpdateScrollbars(true);
					Redraw(true);
				}
			}
			else if (!m_hyperLinkSelected.empty())
			{
				ShellExecuteW(NULL, L"open", m_hyperLinkSelected.c_str(), NULL, NULL, SW_SHOW);
			}
			else if (m_sessionSelectedIndex != ~0u)
			{
				auto& session = m_traceView.sessions[m_sessionSelectedIndex];
				for (auto& info : session.infos)
				{
					if (info.hyperlink.empty())
						continue;
					ShellExecuteW(NULL, L"open", info.hyperlink.c_str(), NULL, NULL, SW_SHOW);
					break;
				}
			}
			else
			{
				POINTS p = MAKEPOINTS(lParam);
				StartDragToScroll(POINT{ p.x, p.y });
			}
			break;
		}

		case WM_SETCURSOR:
		{
			static HCURSOR arrow = LoadCursorW(NULL, IDC_ARROW);
			static HCURSOR hand = LoadCursorW(NULL, IDC_HAND);
			bool useHand = false;
			if (!m_parentHwnd && m_traceView.sessions.empty())
			{
				RECT r;
				GetClientRect(hWnd, &r);
				int centerHrz = r.right/2;
				int centerVrt = r.bottom/2;
				r = { centerHrz, centerVrt, centerHrz, centerVrt };
				InflateRect(&r, 180, 40);
				POINT pt;
				GetCursorPos(&pt);
				ScreenToClient(hWnd, &pt);
				useHand = PtInRect(&r, { pt.x, pt.y });
			}
			else if (!m_hyperLinkSelected.empty())
			{
				useHand = true;
			}
			else if (m_sessionSelectedIndex != ~0u)
			{
				auto& session = m_traceView.sessions[m_sessionSelectedIndex];
				for (auto& info : session.infos)
					if (!info.hyperlink.empty())
						useHand = true;
			}
			SetCursor(useHand ? hand : arrow);
			break;
		}
		case WM_LBUTTONUP:
		{
			if (!(m_buttonSelected != ~0u || m_timelineSelected != 0))
			{
				StopDragToScroll();
			}
			break;
		}

		case WM_RBUTTONUP:
		{
			POINT point;
			point.x = LOWORD(lParam);
			point.y = HIWORD(lParam);

			HMENU hMenu = CreatePopupMenu();
			ClientToScreen(hWnd, &point);

#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) \
				AppendMenuW(hMenu, MF_STRING | (m_config.name ? MF_CHECKED : 0), Popup_##name, desc);
			UBA_VISUALIZER_FLAGS2
#undef UBA_VISUALIZER_FLAG

				AppendMenuW(hMenu, MF_STRING, Popup_IncreaseFontSize, L"&Increase Font Size");
			AppendMenuW(hMenu, MF_STRING, Popup_DecreaseFontSize, L"&Decrease Font Size");

			AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);

			if (m_sessionSelectedIndex != ~0u)
			{
				AppendMenuW(hMenu, MF_STRING, Popup_CopySessionInfo, L"&Copy Session Info");
				AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
			}
			else if (m_processSelected)
			{
				const TraceView::Process& process = m_traceView.GetProcess(m_processSelectedLocation);

				AppendMenuW(hMenu, MF_STRING, Popup_CopyProcessInfo, L"&Copy Process Info");
				if (!process.logLines.empty())
					AppendMenuW(hMenu, MF_STRING, Popup_CopyProcessLog, L"Copy Process &Log");
				if (!process.breadcrumbs.empty())
					AppendMenuW(hMenu, MF_STRING, Popup_CopyProcessBreadcrumbs, L"Copy Process &Breadcrumbs");
				AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
			}
			else if (m_workSelected)
			{
				AppendMenuW(hMenu, MF_STRING, Popup_CopyWorkInfo, L"&Copy Work Info");
			}

			if (!m_traceView.sessions.empty())
			{
				if (!m_client)
				{
					if (!m_replay || m_traceView.finished)
						AppendMenuW(hMenu, MF_STRING, Popup_Replay, L"&Replay Trace");
					else
					{
						if (m_paused)
							AppendMenuW(hMenu, MF_STRING, Popup_Play, L"&Play");
						else
							AppendMenuW(hMenu, MF_STRING, Popup_Pause, L"&Pause");
						AppendMenuW(hMenu, MF_STRING, Popup_JumpToEnd, L"&Jump To End");
					}
				}

				if (m_fileName.IsEmpty())
					AppendMenuW(hMenu, MF_STRING, Popup_SaveAs, L"&Save Trace");

				AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
			}

			AppendMenuW(hMenu, MF_STRING, Popup_SaveSettings, L"Save Position/Settings");
			AppendMenuW(hMenu, MF_STRING, Popup_OpenSettings, L"Open Settings file");
			AppendMenuW(hMenu, MF_STRING, Popup_Quit, L"&Quit");
			m_showPopup = true;
			switch (TrackPopupMenu(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, hWnd, NULL))
			{
			case Popup_SaveAs:
			{
				OPENFILENAME ofn;
				TCHAR szFile[260] = { 0 };

				// Initialize OPENFILENAME
				ZeroMemory(&ofn, sizeof(ofn));
				ofn.lStructSize = sizeof(ofn);
				ofn.hwndOwner = hWnd;
				ofn.lpstrFile = szFile;
				ofn.nMaxFile = sizeof(szFile);
				ofn.lpstrDefExt = TC("uba");
				ofn.lpstrFilter = TC("Uba\0*.uba\0All\0*.*\0");
				ofn.nFilterIndex = 1;
				ofn.lpstrFileTitle = NULL;
				ofn.nMaxFileTitle = 0;
				ofn.lpstrInitialDir = NULL;
				//ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
				if (GetSaveFileName(&ofn))
					m_trace.SaveAs(ofn.lpstrFile);
				break;
			}
			case Popup_ShowProcessText:
				m_config.ShowProcessText = !m_config.ShowProcessText;
				Redraw(true);
				break;
			case Popup_ShowReadWriteColors:
				m_config.ShowReadWriteColors = !m_config.ShowReadWriteColors;
				DirtyBitmaps(false);
				Redraw(true);
				break;
			case Popup_ScaleHorizontalWithScrollWheel:
				m_config.ScaleHorizontalWithScrollWheel = !m_config.ScaleHorizontalWithScrollWheel;
				break;
			case Popup_ShowAllTraces:
				m_config.ShowAllTraces = !m_config.ShowAllTraces;
				break;
			case Popup_SortActiveRemoteSessions:
				m_config.SortActiveRemoteSessions = !m_config.SortActiveRemoteSessions;
				Redraw(true);
				break;
			case Popup_AutoScaleHorizontal:
				m_config.AutoScaleHorizontal = !m_config.AutoScaleHorizontal;
				UpdateScrollbars(true);
				Redraw(true);
				break;
			case Popup_LockTimelineToBottom:
				m_config.LockTimelineToBottom = !m_config.LockTimelineToBottom;
				Redraw(true);
				break;
			case Popup_DarkMode:
			{
				m_config.DarkMode = !m_config.DarkMode;
				DirtyBitmaps(false);
				InitBrushes();
				UpdateTheme();
				Redraw(true);
				break;
			}
			case Popup_AutoSaveSettings:
				m_config.AutoSaveSettings = !m_config.AutoSaveSettings;
				break;

			case Popup_Replay:
				PostNewTrace(1, false);
				break;

			case Popup_Play:
				Pause(false);
				break;

			case Popup_Pause:
				Pause(true);
				break;

			case Popup_JumpToEnd:
				m_traceView.finished = true;
				PostNewTrace(0, false);
				break;

			case Popup_SaveSettings:
				SaveSettings();
				break;

			case Popup_OpenSettings:
				ShellExecuteW(NULL, L"open", m_config.filename.c_str(), NULL, NULL, SW_SHOW);
				break;

			case Popup_Quit: // Quit
				PostQuit();
				break;

			case Popup_IncreaseFontSize:
				ChangeFontSize(1);
				break;
			case Popup_DecreaseFontSize:
				ChangeFontSize(-1);
				break;

			case Popup_CopySessionInfo:
			{
				TString str;
				auto& session = m_traceView.sessions[m_sessionSelectedIndex];
				StringBuffer<> fullName;
				session.GetFullName(fullName);
				str.append(fullName.data).append(TC("\n"));
				for (auto& line : session.summary)
					str.append(line).append(TC("\n"));
				CopyTextToClipboard(str);
				break;
			}

			case Popup_CopyProcessInfo:
			{
				TString str;
				WriteTextLogger logger(str);
				const TraceView::Process& process = m_traceView.GetProcess(m_processSelectedLocation);
				WriteProcessStats(logger, process);
				CopyTextToClipboard(str);
				break;
			}
			case Popup_CopyProcessLog:
			{
				TString str;
				const TraceView::Process& process = m_traceView.GetProcess(m_processSelectedLocation);
				bool isFirst = true;
				for (auto line : process.logLines)
				{
					if (!isFirst)
						str += '\n';
					isFirst = false;
					str += line.text;
				}
				CopyTextToClipboard(str);
				break;
			}
			case Popup_CopyProcessBreadcrumbs:
			{
				const TraceView::Process& process = m_traceView.GetProcess(m_processSelectedLocation);
				CopyTextToClipboard(process.breadcrumbs);
				break;
			}
			case Popup_CopyWorkInfo:
			{
				TString str;
				WriteTextLogger logger(str);
				auto& record = m_traceView.workTracks[m_workTrack].records[m_workIndex];
				WriteWorkStats(logger, record);
				CopyTextToClipboard(str);
				break;
			}
			}

			DestroyMenu(hMenu);
			m_showPopup = false;
			UnselectAndRedraw();
			break;
		}

		case WM_MBUTTONUP:
		{
			StopDragToScroll();
			//m_processSelected = false;
			break;
		}
		case WM_KEYDOWN:
		{
			if (wParam == VK_SPACE)
				Pause(!m_paused);
			if (wParam == VK_ADD)
				++m_replay;
			if (wParam == VK_SUBTRACT)
				--m_replay;
			if (wParam == VK_BACK)
				if (!m_filterString.empty())
				{
					m_filterString.resize(m_filterString.size() -1);
					Redraw(true);
				}
			break;
		}
		case WM_CHAR:
		{
			tchar c = static_cast<tchar>(wParam);
			if (c > 32 && c != '\t' && c != '\n')
				m_filterString += static_cast<tchar>(wParam);
			Redraw(true);
		}
		case WM_VSCROLL:
		{
			RECT r;
			GetClientRect(hWnd, &r);
			float oldScrollY = m_scrollPosY;

			// HIWORD(wParam) only carries 16-bits, so use GetScrollInfo for larger scroll areas
			SCROLLINFO scrollInfo = {};
			scrollInfo.cbSize = sizeof(scrollInfo);
			scrollInfo.fMask = SIF_TRACKPOS;
			GetScrollInfo(m_hwnd, SB_VERT, &scrollInfo);

			switch (LOWORD(wParam))
			{
			case SB_THUMBTRACK:
			case SB_THUMBPOSITION:
				m_scrollPosY = -float(scrollInfo.nTrackPos);
				break;
			case SB_PAGEDOWN:
				m_scrollPosY = m_scrollPosY - float(r.bottom);
				break;
			case SB_PAGEUP:
				m_scrollPosY = m_scrollPosY + float(r.bottom);
				break;
			case SB_LINEDOWN:
				m_scrollPosY -= 30;
				break;
			case SB_LINEUP:
				m_scrollPosY += 30;
				break;
			}
			m_scrollPosY = Min(Max(m_scrollPosY, float(r.bottom - m_contentHeight)), 0.0f);

			if (oldScrollY != m_scrollPosY)
			{
				UpdateScrollbars(true);
				Redraw(false);
			}
			return 0;
		}
		case WM_HSCROLL:
		{
			RECT r;
			GetClientRect(hWnd, &r);
			float oldScrollX = m_scrollPosX;
			bool autoScroll = false;

			// HIWORD(wParam) only carries 16-bits, so use GetScrollInfo for larger scroll areas
			SCROLLINFO scrollInfo = {};
			scrollInfo.cbSize = sizeof(scrollInfo);
			scrollInfo.fMask = SIF_TRACKPOS;
			GetScrollInfo(m_hwnd, SB_HORZ, &scrollInfo);

			switch (LOWORD(wParam))
			{
			case SB_THUMBTRACK:
				m_scrollPosX = -float(scrollInfo.nTrackPos);
				if (m_contentWidthWhenThumbTrack == 0)
					m_contentWidthWhenThumbTrack = m_contentWidth;
				break;
			case SB_THUMBPOSITION:
				autoScroll = m_contentWidthWhenThumbTrack - r.right <= HIWORD(wParam) + 10;
				m_contentWidthWhenThumbTrack = 0;
				m_scrollPosX = -float(scrollInfo.nTrackPos);
				break;
			case SB_PAGEDOWN:
				m_scrollPosX = m_scrollPosX - float(r.right);
				break;
			case SB_PAGEUP:
				m_scrollPosX = m_scrollPosX + float(r.right);
				break;
			case SB_LINEDOWN:
				m_scrollPosX -= 30;
				break;
			case SB_LINEUP:
				m_scrollPosX += 30;
				break;
			case SB_ENDSCROLL:
				return 0;
			}

			int minScroll = r.right - m_contentWidth;
			m_autoScroll = !m_traceView.finished && (m_scrollPosX <= float(minScroll) || autoScroll);
			m_scrollPosX = Min(Max(m_scrollPosX, float(r.right - m_contentWidth)), 0.0f);

			if (oldScrollX != m_scrollPosX)
			{
				UpdateScrollbars(true);
				Redraw(false);
			}
			return 0;
		}
		}
		return DefWindowProc(hWnd, Msg, wParam, lParam);
	}

	LRESULT CALLBACK VisualizerWin::StaticWinProc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam)
	{
		auto thisPtr = (VisualizerWin*)GetWindowLongPtr(hWnd, GWLP_USERDATA);
		if (!thisPtr && Msg == WM_CREATE)
		{
			thisPtr = (VisualizerWin*)lParam;
			SetWindowLongPtr(hWnd, GWLP_USERDATA, lParam);
			//EnableNonClientDpiScaling(hWnd);
		}
		if (thisPtr && hWnd == thisPtr->m_hwnd)
			return thisPtr->WinProc(hWnd, Msg, wParam, lParam);
		else
			return DefWindowProc(hWnd, Msg, wParam, lParam);
	}
}