// Copyright Epic Games, Inc. All Rights Reserved.
#define wmain FixtureReplayMain
#include "ReplayRegression.cpp"
#undef wmain
#include "UbaTrace.h"
#include "UbaVisualizerMenu.h"

struct TraceContext : VisualizerBackend::PaintContext
{
	VisualizerBackend::Font font; COLORREF color = 0; int measurements = 0, fills = 0;
	Vector<TString> labels;
	SIZE GetClientSize() override { return {1330, 800}; }
	void SetPen(PenHandle) override {} void SetBrush(BrushHandle) override {}
	void SetFont(const VisualizerBackend::Font& f, bool = false) override { font = f; }
	void SetTextColor(COLORREF c) override { color = c; }
	COLORREF GetTextColor() override { return color; }
	VisualizerBackend::Font& GetFont() override { return font; }
	void Text(int, int, StringView text, const RECT*) override { labels.emplace_back(text.data, text.count); }
	void FillRect(const RECT&, BrushHandle) override { ++fills; }
	void Rectangle(int,int,int,int) override {} void Line(int,int,int,int) override {}
	void Polyline(u32,const Vector<POINT>&) override {} void PolyPolyline(const POINT*,const u32*,u32) override {}
	SIZE GetTextSize(StringView text) override { ++measurements; return {int(text.count) * 7, font.height}; }
	void DrawCached(TraceView::BitmapCache&, RECT, VisualizerBackend::Font&, RECT, const Function<void(PaintContext&)>&) override {}
	POINT GetCursorClientPos() override { return {-1, -1}; }
};
struct TraceBackend : HeadlessBackend
{
	TraceContext context;
	int GetFontTextWidth(const Font&, StringView text) override { return int(text.count) * 7; }
	PaintContext* CreateContext(int, int) override { return &context; }
};

static void Start(Trace& trace, const tchar* suffix, const tchar* channel = nullptr)
{
	StringBuffer<> name; name.Appendf(TC("%s_%u"), suffix, uba::GetCurrentProcessId());
	Check(trace.StartWrite(name.data, 4 * 1024 * 1024, channel ? channel : name.data), "start isolated named trace");
	trace.SessionAdded(0, 0, TCV("Coordinator"), TCV("tabs-regression-host"));
	trace.SessionInfo(0, TCV("CPU:32 @ 3.2GHz Mem:128gb Cas:0b/20gb"));
	trace.StatusUpdate(10, 6, TCV("Running regression build with a private channel, separate from the user's builds"), LogEntryType_Info);
	trace.ProgressUpdate(42, 1, 0);
	trace.ProcessAdded(0, 1, TCV("Example.cpp [Compile]"), {}, TCV("cl.exe"));
	Check(trace.GetPublishedSize() > 128, "publish complete live header and events");
}
static TString Key(Trace& trace) { TString key = TC("named:"); key += trace.GetNamedTrace(); return key; }
static POINT Center(RECT r) { return {(r.left + r.right) / 2, (r.top + r.bottom) / 2}; }
static void Click(Visualizer& v, POINT point)
{
	Visualizer::HitTestResult hit;
	Check(v.HitTestTraceControls(hit, point), "trace control hit target");
	v.m_buttonSelected = hit.buttonSelected; v.m_traceButtonSelected = hit.traceButtonSelected; v.m_tracePinSelected = hit.tracePinSelected;
	Check(v.HandleTraceControl(), "trace click handled");
}

static u32 CountCommand(const Vector<VisualizerMenuItem>& menu, u32 command)
{
	u32 count = 0;
	for (auto& item : menu) { if (item.command == command) ++count; count += CountCommand(item.children, command); }
	return count;
}

static bool HasDirectCommand(const Vector<VisualizerMenuItem>& menu, u32 command)
{
	for (auto& item : menu) if (item.command == command && item.children.empty()) return true;
	return false;
}

static u32 SubmenuCount(const Vector<VisualizerMenuItem>& menu)
{
	u32 count = 0;
	for (auto& item : menu) if (!item.children.empty()) count += 1 + SubmenuCount(item.children);
	return count;
}

int wmain(int argc, wchar_t** argv)
{
	Check(argc > 1, "pass file fixture");
	TestLogger logger; TraceBackend backend; VisualizerConfig config(TC(""));
	config.ShowAllTraces = true; config.showStatus = false; config.AutoShowFirstError = false;
	Visualizer v(config, logger, backend); auto& context = backend.context;
	v.m_clientWidth = 1330; v.m_clientHeight = 800; v.UpdateDefaultFont(); v.UpdateProcessFont();
	auto viewMenu = BuildVisualizerMenu(v, VisualizerMenuKind::View);
	auto options = BuildVisualizerMenu(v, VisualizerMenuKind::Options);
	for (u32 id = Popup_LayerFirst; id <= Popup_LayerLast; ++id)
		Check(CountCommand(viewMenu, id) == 1 && !CountCommand(options, id), "every legacy layer appears once, in View only");
	Check(viewMenu.size() == 23 && options.size() == 20, "flat menus remain a bounded size");
	Check(SubmenuCount(viewMenu) == 1 && !SubmenuCount(options), "only infrequent display toggles use a submenu");
	for (u32 id : {u32(Popup_ShowProcessText), u32(Popup_LayerFirst + Visualizer::VisualizerFlag_DetailedData), u32(Popup_ShowReadWriteColors), u32(Popup_ExpandAll), u32(Popup_CollapseAll), u32(Popup_AutoCollapseDisconnected), u32(Popup_CollapseNewHelpers), u32(Popup_GraphCompact), u32(Popup_GraphMedium), u32(Popup_GraphLarge), u32(Popup_GraphTall)})
		Check(HasDirectCommand(viewMenu, id), "common layers, graph sizes and helper actions require no submenu");
	for (u32 id = Popup_ShowProcessText; id < Popup_IncreaseFontSize; ++id)
		Check(CountCommand(viewMenu, id) + CountCommand(options, id) == 1, "all existing preferences remain available exactly once");
	Check(!options[0].enabled && !options[1].enabled && !options[2].enabled, "playback commands disabled without a trace, no disabled parent required");
	Check(CountCommand(options, Popup_SaveAs) == 1 && CountCommand(options, Popup_ShowAllTraces) == 1 && CountCommand(options, Popup_DarkMode) == 1, "trace actions and preferences remain available");
	Check(!CountCommand(viewMenu, Popup_SaveAs) && !CountCommand(viewMenu, Popup_DarkMode), "View excludes trace/settings actions");
	v.SetActiveWorkView(true);
	auto workMenu = BuildVisualizerMenu(v, VisualizerMenuKind::View);
	Check(workMenu.size() == 5 && workMenu[1].checked && !CountCommand(workMenu, Popup_LayerFirst), "Active Work has its own small, relevant menu");
	v.SetActiveWorkView(false);
	auto viewRect = v.GetSummaryButtonRect(Visualizer::Button_Layers);
	Check(viewRect.right - viewRect.left == v.m_viewButtonWidth && v.m_viewButtonWidth <= 40, "View is measured once with small padding");
	Check(v.GetSummaryButtonRect(Visualizer::Button_Help).right == v.m_clientWidth - 2, "help is at far right");
	context.fills = 0; v.PaintTracePin(context, {0,0,24,24}, false, false);
	Check(!context.fills, "unpinned icon has no solid fill");
	v.PaintTracePin(context, {0,0,24,24}, true, false);
	Check(context.fills >= 3, "pinned icon is visibly solid");
	Trace a(g_nullLogWriter), b(g_nullLogWriter), c(g_nullLogWriter);
	if (argc > 2 && TCV("--preview").Equals(argv[2]))
	{
		// Short-lived, private-channel producers for native screenshot checks.
		Trace d(g_nullLogWriter);
		Start(a, TC("260831_220302"), TC("VisualizerTabsPreview")); Start(b, TC("260831_220241"), TC("VisualizerTabsPreview"));
		Start(c, TC("260831_223915"), TC("VisualizerTabsPreview")); Start(d, TC("260831_224002"), TC("VisualizerTabsPreview"));
		for (u32 i = 2; i < 20; ++i)
		{
			a.ProcessAdded(0, i, TCV("Module.Engine.cpp [Compile]"), {}, TCV("cl.exe"));
			b.ProcessAdded(0, i, TCV("Module.Core.cpp [Compile]"), {}, TCV("cl.exe"));
			c.ProcessAdded(0, i, TCV("Module.Core.cpp [Compile]"), {}, TCV("cl.exe"));
			d.ProcessAdded(0, i, TCV("Module.Core.cpp [Compile]"), {}, TCV("cl.exe"));
		}
		puts("Preview channel ready: VisualizerTabsPreview"); fflush(stdout);
		uba::Sleep(45000); a.StopWrite(nullptr); b.StopWrite(nullptr); c.StopWrite(nullptr); d.StopWrite(nullptr); return 0;
	}
	Start(a, TC("A")); TString ka = Key(a);
	v.m_activeTraces = {a.GetNamedTrace()}; Check(v.RefreshTraceTabs(), "discover and attach first trace");
	Check(v.m_currentTraceKey == ka && v.m_traceView.progressProcessesDone == 1, "first trace parses correctly");
	v.m_sessionSelectedIndex = 0;
	auto sessionMenu = BuildVisualizerMenu(v, VisualizerMenuKind::Context);
	Check(!SubmenuCount(sessionMenu) && HasDirectCommand(sessionMenu, Popup_ToggleSession) && HasDirectCommand(sessionMenu, Popup_CollapseAll), "helper context menu has direct collapse and copy controls");
	v.Unselect(); v.m_processSelected = true; v.m_processSelectedLocation = {0,0,0};
	auto processMenu = BuildVisualizerMenu(v, VisualizerMenuKind::Context);
	Check(!SubmenuCount(processMenu) && HasDirectCommand(processMenu, Popup_CopyProcessInfo) && HasDirectCommand(processMenu, Popup_ShowProcessText), "process context menu is focused and flat");
	v.Unselect(); v.m_statsSelected = true;
	auto graphMenu = BuildVisualizerMenu(v, VisualizerMenuKind::Context);
	Check(!SubmenuCount(graphMenu) && HasDirectCommand(graphMenu, Popup_GraphTall) && !CountCommand(graphMenu, Popup_DarkMode), "graph context menu offers presets directly, not unrelated settings");
	v.Unselect();
	int overviewHeight = v.GetSummaryHeight(), panelHeight = v.GetPanelHeaderHeight();
	v.PaintTraceTabs(context);
	Check(v.m_traceButtons.empty() && v.GetTracePinRect().right > v.GetTracePinRect().left, "single trace has header pin, no tabs");
	Click(v, Center(v.GetTracePinRect()));
	Check(v.FindTraceTab(ka)->retained != nullptr, "single-trace header pin retains recording");
	// Header controls are quiet; only the pin gets a short, padded hint.
	v.Unselect(); context.labels.clear(); v.PaintAll(context, {0,0,1330,800});
	u32 ordinaryText = u32(context.labels.size());
	for (u32 button : {Visualizer::Button_Layers, Visualizer::Button_Options, Visualizer::Button_Help, Visualizer::Button_TraceMore})
	{
		v.m_buttonSelected = button; context.labels.clear(); v.PaintAll(context, {0,0,1330,800});
		Check(context.labels.size() == ordinaryText, "header controls have no hover tooltip");
	}
	v.m_buttonSelected = Visualizer::Button_TracePin; context.labels.clear(); v.PaintAll(context, {0,0,1330,800});
	Check(context.labels.back() == TC("Unpin trace"), "only pin displays compact action hint");
	v.m_menuOpen = true; context.labels.clear(); v.PaintAll(context, {0,0,1330,800});
	Check(context.labels.size() == ordinaryText, "menu suppresses pin hint");
	v.m_buttonSelected = ~0u; v.m_sessionSelectedIndex = 0; v.m_sessionInfoSelected = true;
	v.m_tooltipTextReport = nullptr; v.PaintAll(context, {0,0,1330,800});
	Check(!v.m_tooltipTextReport, "menu suppresses transient session report without clearing context selection");
	v.m_menuOpen = false; v.PaintAll(context, {0,0,1330,800});
	Check(v.m_tooltipTextReport == &v.m_sessionReport, "session report renders when menu is closed");
	v.m_menuOpen = true; v.m_selectionPinned = true; v.m_tooltipTextReport = nullptr;
	v.PaintAll(context, {0,0,1330,800});
	Check(v.m_tooltipTextReport == &v.m_sessionReport, "pinned report stays visible with menu open");
	v.m_selectionPinned = false; v.m_menuOpen = false; v.Unselect();
	std::weak_ptr<TraceReader::RetainedData> retainedA = v.FindTraceTab(ka)->retained;
	Start(b, TC("B")); TString kb = Key(b);
	v.m_activeTraces = {b.GetNamedTrace(), a.GetNamedTrace()}; v.RefreshTraceTabs(); v.PaintTraceTabs(context);
	Check(v.m_currentTraceKey == kb && v.FindTraceTab(ka)->retained, "new trace takes focus even when previous trace is pinned");
	Check(v.m_traceTabs.size() == 2 && v.m_traceButtons.size() == 2, "two live traces have two inline tabs");
	Check(v.GetSummaryHeight() == overviewHeight && v.GetPanelHeaderHeight() == panelHeight, "trace tabs consume no vertical canvas space");
	Check(v.GetTracePinRect().right == 0, "multiple traces use their own pins instead of another header pin");
	Check(v.ActivateTraceTab(ka), "manually revisit first build"); v.PaintTraceTabs(context);
	for (auto button : v.m_traceButtons) if (v.m_traceTabs[button.tabIndex].key == kb) { Click(v, {button.rect.left + 20, (button.rect.top + button.rect.bottom) / 2}); break; }
	Check(v.m_currentTraceKey == kb, "tab body switches current trace");
	a.ProcessExited(1, 0); a.ProgressUpdate(42, 42, 0); Check(a.StopWrite(nullptr), "finish and release first writer");
	v.m_activeTraces = {b.GetNamedTrace()}; v.RefreshTraceTabs();
	Check(v.FindTraceTab(ka) && !retainedA.expired(), "pinned inactive trace survives producer destruction");
	Check(v.ActivateTraceTab(ka), "open completed pin after producer exit");
	Check(v.m_traceView.finished && v.m_traceView.progressProcessesDone == 42 && v.m_traceView.totalProcessExitedCount == 1, "pin includes events written after switching away");
	Check(v.NewTrace(1, true) && v.Seek(0), "completed pinned trace can replay and seek without producer");
	Check(v.m_traceView.progressProcessesDone == 0, "pinned replay does not consume future progress");
	Check(v.NewTrace(0, false), "return pinned trace to final state");
	Check(v.ActivateTraceTab(kb), "switch back to live build");
	Check(v.ToggleTracePin(ka) && !v.FindTraceTab(ka) && retainedA.expired(), "unpin inactive completed trace removes tab and frees retained mapping");

	Start(c, TC("C")); TString kc = Key(c);
	v.m_menuOpen = true;
	v.m_activeTraces = {c.GetNamedTrace(), b.GetNamedTrace()}; v.RefreshTraceTabs();
	Check(v.m_currentTraceKey == kb, "new trace cannot change the context of an open menu");
	v.m_menuOpen = false; v.RefreshTraceTabs();
	Check(v.m_currentTraceKey == kc, "new trace selects when menu is closed");
	Check(v.ActivateTraceTab(kb), "manually select older live trace");
	v.RefreshTraceTabs(); v.PaintTraceTabs(context);
	Check(v.m_currentTraceKey == kb, "polling existing traces does not undo manual selection");
	for (auto button : v.m_traceButtons) if (v.m_traceTabs[button.tabIndex].key == kc) { Click(v, Center(button.pinRect)); break; }
	Check(v.m_currentTraceKey == kb && v.FindTraceTab(kc)->retained, "pin within inactive tab does not switch builds");
	v.ToggleTracePin(kb); b.ProcessExited(1, 0); b.ProgressUpdate(42, 42, 0); b.StopWrite(nullptr);
	v.m_activeTraces = {c.GetNamedTrace()}; v.UpdateTrace(); v.RefreshTraceTabs();
	Check(v.m_currentTraceKey == kb, "existing running trace does not replace a manually selected finished pin");
	v.ToggleTracePin(kb);
	Check(v.m_currentTraceKey == kc && !v.FindTraceTab(kb), "unpin selected completed build resumes automatic live selection");
	v.PaintTraceTabs(context); Check(v.m_traceButtons.empty(), "last remaining trace hides tabs again");
	Trace d(g_nullLogWriter); Check(v.NewTrace(1, true), "explicitly pause/replay current build");
	Start(d, TC("D")); TString kd = Key(d);
	v.m_activeTraces = {d.GetNamedTrace(), c.GetNamedTrace()}; v.RefreshTraceTabs();
	Check(v.m_currentTraceKey == kc && v.m_paused, "new trace does not interrupt explicit replay");
	Check(v.NewTrace(0, false), "return from replay"); v.RefreshTraceTabs();
	Check(v.m_currentTraceKey == kd, "deferred new trace selects on return to live");
	d.ProcessExited(1, 0); d.StopWrite(nullptr); v.m_activeTraces = {c.GetNamedTrace()}; v.RefreshTraceTabs();
	Check(v.m_currentTraceKey == kc && !v.FindTraceTab(kd), "finished unpinned trace yields to available live trace");

	// Retained file sources use the same model and reader, including replay/seek.
	v.m_fileName.Clear().Append(argv[1]); Check(v.NewTrace(0, false), "open file alongside pinned live trace");
	TString fileKey = v.m_currentTraceKey; u32 fileDone = v.m_traceView.progressProcessesDone;
	Check(v.ToggleTracePin(fileKey), "pin file");
	auto fileData = v.FindTraceTab(fileKey)->retained;
	Check(v.ActivateTraceTab(kc) && v.ActivateTraceTab(fileKey), "switch away and return to file");
	Check(v.m_trace.m_retainedData == fileData && v.m_traceView.progressProcessesDone == fileDone, "retained file reads full original contents");
	Check(v.NewTrace(1, true) && v.Seek(0) && v.m_trace.m_retainedData == fileData, "file replay/seek reuses retained source");
	v.NewTrace(0, false);
	for (u32 i = 0; i < 12; ++i) v.m_activeTraces.emplace_back(StringBuffer<>().Appendf(TC("NonexistentTrace_%u"), i).data);
	v.RefreshTraceTabs(false);
	TString oldKey = v.m_currentTraceKey;
	Check(!v.ActivateTraceTab(TCV("named:NonexistentTrace_0")) && v.m_currentTraceKey == oldKey && v.m_traceView.progressProcessesDone == fileDone, "failed attachment preserves current view");
	for (int windowWidth : {450, 656, 850, 1330, 1920})
	{
		v.m_clientWidth = windowWidth; int height = v.GetSummaryHeight(); v.m_firstTraceTab = 0;
		for (u32 page = 0; page < v.m_traceTabs.size(); ++page)
		{
			int measurements = context.measurements; v.PaintTraceTabs(context);
			Check(context.measurements == measurements, "tab paint needs no text measurement");
			Check(v.GetSummaryHeight() == height, "overflow does not change header height");
			auto area = v.GetTraceControlsRect();
			Check(area.right < v.GetSummaryButtonRect(Visualizer::Button_Layers).left, "trace controls do not overlap Layers/Options/Help");
			Check(!v.m_traceButtons.empty(), "narrow header retains a visible trace tab");
			bool currentVisible = false;
			for (auto& button : v.m_traceButtons)
			{
				currentVisible |= v.m_traceTabs[button.tabIndex].key == v.m_currentTraceKey;
				Check(button.rect.left >= area.left && button.rect.right <= area.right && button.pinRect.left > button.rect.left, "tab and pin stay in reserved header area");
				Check(button.rect.bottom <= v.m_summaryFont.height + 9, "tabs stay inside primary row");
				Check(button.rect.right <= v.m_traceMoreRect.left, "tabs do not overlap +N chooser");
			}
			Check(currentVisible, "current trace stays visible after resizing");
			Visualizer::HitTestResult hit;
			Check(v.HitTestTraceControls(hit, Center(v.m_traceMoreRect)) && hit.buttonSelected == Visualizer::Button_TraceMore, "+N hit target opens trace chooser");
			auto chooser = BuildVisualizerMenu(v, VisualizerMenuKind::Traces);
			Check(chooser.size() == v.m_traceTabs.size() && v.m_traceMenuKeys.size() == chooser.size(), "chooser lists every trace");
			u32 selected = 0;
			for (u32 i = 0; i < chooser.size(); ++i)
			{
				Check(chooser[i].command == Popup_TraceFirst + i && v.m_traceMenuKeys[i] == v.m_traceTabs[i].key, "chooser stores stable keys for all traces");
				if (chooser[i].checked) { ++selected; Check(v.m_traceMenuKeys[i] == v.m_currentTraceKey, "chooser checks current trace"); }
				Check((chooser[i].text.find(TC("[Pinned]")) != TString::npos) == bool(v.m_traceTabs[i].retained), "chooser labels pins");
			}
			Check(selected == 1, "exactly one selected trace in chooser");
			v.m_firstTraceTab = page;
		}
	}
	c.ProcessExited(1, 0); c.StopWrite(nullptr);
	puts("PASS: compact shared menus, solid pins, automatic new-trace selection, manual/replay/menu holds, retained live/file data, +N chooser and measurement-free tab layout");
	return 0;
}
