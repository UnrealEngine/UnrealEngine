// Copyright Epic Games, Inc. All Rights Reserved.
#include "UbaVisualizerMenu.h"

namespace uba
{
	using Menu = Vector<VisualizerMenuItem>;
	enum { LayerBase = Popup_LayerFirst - 1,
		#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) Layer_##name,
		UBA_VISUALIZER_FLAGS1
		#undef UBA_VISUALIZER_FLAG
	};
	static void Add(Menu& menu, const tchar* text, u32 command, bool checked = false, bool enabled = true, bool radio = false)
	{
		menu.push_back({text, command, checked, enabled, radio, {}});
	}
	static Menu& Group(Menu& menu, const tchar* text, bool enabled = true)
	{
		menu.push_back({text, 0, false, enabled, false, {}}); return menu.back().children;
	}
	static void Gap(Menu& menu) { menu.emplace_back(); }
	static void GraphHeights(Menu& menu, const VisualizerConfig& c)
	{
		const tchar* labels[] = {TC("Graph height: Compact - 24 px"), TC("Graph height: Medium - 48 px"), TC("Graph height: Large - 80 px"), TC("Graph height: Tall - 128 px")};
		for (u32 i = 0; i < 4; ++i) Add(menu, labels[i], Popup_GraphCompact + i, c.graphHeight == Visualizer::GraphHeightPresets[i], true, true);
	}
	static void HelperActions(Menu& menu, const VisualizerConfig& c)
	{
		Add(menu, TC("Expand all helpers"), Popup_ExpandAll, false, c.showTitleBars);
		Add(menu, TC("Collapse all helpers"), Popup_CollapseAll, false, c.showTitleBars);
		Add(menu, TC("Auto-collapse disconnected helpers"), Popup_AutoCollapseDisconnected, c.AutoCollapseDisconnected);
		Add(menu, TC("New helpers start collapsed"), Popup_CollapseNewHelpers, c.CollapseNewHelpers);
	}

	Vector<VisualizerMenuItem> BuildVisualizerMenu(Visualizer& v, VisualizerMenuKind kind)
	{
		Menu menu;
		auto& c = v.m_config;
		if (kind == VisualizerMenuKind::Traces)
		{
			v.m_traceMenuKeys.clear();
			for (auto& tab : v.m_traceTabs)
			{
				StringBuffer<> label; label.Append(tab.label);
				if (tab.retained) label.Append(TCV("  [Pinned]"));
				if (tab.finished) label.Append(TCV("  [Finished]"));
				Add(menu, label.data, Popup_TraceFirst + u32(v.m_traceMenuKeys.size()), tab.key == v.m_currentTraceKey, true, true);
				v.m_traceMenuKeys.push_back(tab.key);
			}
			return menu;
		}
		if (kind == VisualizerMenuKind::View)
		{
			Add(menu, TC("Overview"), Popup_Overview, !v.IsActiveWorkView(), true, true);
			Add(menu, TC("Active Work\tCtrl+Tab"), Popup_MinimalPanel, v.IsActiveWorkView(), true, true);
			Gap(menu);
			if (v.IsActiveWorkView())
			{
				Add(menu, TC("Animate process transitions"), Popup_AnimatePanel, c.AnimateActiveWork);
				Add(menu, TC("Fit timeline automatically"), Popup_AutoScaleHorizontal, c.AutoScaleHorizontal);
				return menu; // Overview-only checkboxes cannot change this distinct view.
			}
			Add(menu, TC("Process labels"), Popup_ShowProcessText, c.ShowProcessText);
			Add(menu, TC("Finished processes"), Layer_FinishedProcesses, c.showFinishedProcesses);
			Add(menu, TC("Read/write shading"), Popup_ShowReadWriteColors, c.ShowReadWriteColors);
			Add(menu, TC("CPU and memory graphs"), Layer_CpuMemStats, c.showCpuMemStats);
			Add(menu, TC("Network graphs"), Layer_NetworkStats, c.showNetworkStats);
			Add(menu, TC("Disk graphs"), Layer_DriveStats, c.showDriveStats);
			Gap(menu);
			GraphHeights(menu, c);
			Gap(menu);
			HelperActions(menu, c);
			Gap(menu);
			Add(menu, TC("Fit timeline automatically"), Popup_AutoScaleHorizontal, c.AutoScaleHorizontal);
			// Keep the everyday actions direct. Only infrequent display switches
			// share one submenu, so the main menu still fits ordinary screens.
			auto& details = Group(menu, TC("Advanced display"));
			Add(details, TC("Process bars"), Layer_ProcessBars, c.showProcessBars);
			Add(details, TC("Session headers"), Layer_TitleBars, c.showTitleBars);
			Add(details, TC("Compact session layout"), Popup_CompactView, c.CompactView);
			Add(details, TC("Active helpers first"), Popup_SortActiveRemoteSessions, c.SortActiveRemoteSessions);
			Gap(details);
			Add(details, TC("Timeline ruler"), Layer_Timeline, c.showTimeline);
			Add(details, TC("Keep ruler at bottom"), Popup_LockTimelineToBottom, c.LockTimelineToBottom);
			Add(details, TC("Vertical cursor line"), Layer_CursorLine, c.showCursorLine);
			Gap(details);
			Add(details, TC("Progress indicator"), Layer_Progress, c.showProgress);
			Add(details, TC("Build status messages"), Layer_Status, c.showStatus);
			Gap(details);
			Add(details, TC("Active-process list"), Layer_ActiveProcesses, c.showActiveProcesses);
			Add(details, TC("Active-process count graph"), Layer_ActiveProcessGraph, c.showActiveProcessGraph);
			Add(details, TC("Detailed session counters"), Layer_DetailedData, c.showDetailedData);
			Add(details, TC("Host worker threads"), Layer_Workers, c.showWorkers);
			return menu;
		}
		if (kind == VisualizerMenuKind::Options)
		{
			bool canPlay = !v.m_traceView.sessions.empty() && !v.m_client;
			Add(menu, TC("Replay from start"), Popup_Replay, false, canPlay);
			Add(menu, v.m_paused ? TC("Resume\tSpace") : TC("Pause\tSpace"), v.m_paused ? Popup_Play : Popup_Pause, false, canPlay && !v.m_traceView.finished);
			Add(menu, v.m_fileName.IsEmpty() ? TC("Return to live") : TC("Jump to end"), Popup_JumpToEnd, false, canPlay && (v.m_replay || v.m_paused));
			Gap(menu);
			auto* tab = v.FindTraceTab(v.m_currentTraceKey);
			Add(menu, TC("Keep this trace pinned"), Popup_PinTrace, tab && tab->retained, tab != nullptr);
			Add(menu, TC("Save trace..."), Popup_SaveAs, false, v.m_trace.m_memoryBegin != nullptr);
			Gap(menu);
			Add(menu, TC("Dark theme"), Popup_DarkMode, c.DarkMode);
			Add(menu, TC("Larger interface text"), Popup_IncreaseFontSize);
			Add(menu, TC("Smaller interface text"), Popup_DecreaseFontSize, false, c.fontSize > 10);
			Gap(menu);
			Add(menu, TC("Wheel zooms horizontally"), Popup_ScaleHorizontalWithScrollWheel, c.ScaleHorizontalWithScrollWheel);
			Add(menu, TC("Pop up the first error"), Popup_AutoShowFirstError, c.AutoShowFirstError);
			Add(menu, TC("Show all traces on the channel"), Popup_ShowAllTraces, c.ShowAllTraces);
			Add(menu, TC("Remember window and settings"), Popup_AutoSaveSettings, c.AutoSaveSettings);
			Gap(menu);
			Add(menu, TC("Save settings now"), Popup_SaveSettings);
			Add(menu, TC("Open settings file..."), Popup_OpenSettings);
			Gap(menu); Add(menu, TC("Quit"), Popup_Quit);
			return menu;
		}
		if (v.m_errorsSelected || v.m_processSelected || v.m_sessionSelectedIndex != ~0u || v.m_workSelected || v.m_statsSelected || v.m_activeProcessGraphSelected)
			Add(menu, TC("Pin details"), Popup_PinDetails);
		if (v.m_sessionSelectedIndex != ~0u)
		{
			Add(menu, v.IsSessionCollapsed(v.m_sessionSelectedIndex) ? TC("Expand session") : TC("Collapse session"), Popup_ToggleSession);
			Add(menu, TC("Copy session info"), Popup_CopySessionInfo);
			if (!v.IsActiveWorkView()) { Gap(menu); HelperActions(menu, c); }
		}
		else if (v.m_processSelected)
		{
			auto& process = v.m_traceView.GetProcess(v.m_processSelectedLocation);
			Add(menu, TC("Copy process info"), Popup_CopyProcessInfo);
			if (!process.logLines.empty()) Add(menu, TC("Copy process log"), Popup_CopyProcessLog);
			if (!process.breadcrumbs.empty()) Add(menu, TC("Copy process breadcrumbs"), Popup_CopyProcessBreadcrumbs);
			if (!v.IsActiveWorkView())
			{
				Gap(menu);
				Add(menu, TC("Process labels"), Popup_ShowProcessText, c.ShowProcessText);
				Add(menu, TC("Finished processes"), Layer_FinishedProcesses, c.showFinishedProcesses);
				Add(menu, TC("Read/write shading"), Popup_ShowReadWriteColors, c.ShowReadWriteColors);
			}
		}
		else if (v.m_workSelected) Add(menu, TC("Copy work info"), Popup_CopyWorkInfo);
		else if (v.m_statsSelected)
		{
			Gap(menu); GraphHeights(menu, c);
			Gap(menu);
			Add(menu, TC("CPU and memory graphs"), Layer_CpuMemStats, c.showCpuMemStats);
			Add(menu, TC("Network graphs"), Layer_NetworkStats, c.showNetworkStats);
			Add(menu, TC("Disk graphs"), Layer_DriveStats, c.showDriveStats);
		}
		if (menu.empty()) return BuildVisualizerMenu(v, VisualizerMenuKind::View);
		return menu;
	}
}
