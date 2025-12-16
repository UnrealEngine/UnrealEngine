// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaMemory.h"

namespace uba
{
	class Config;
	class Logger;

	#define UBA_VISUALIZER_FLAGS1 \
		UBA_VISUALIZER_FLAG(Progress, true, L"progress") \
		UBA_VISUALIZER_FLAG(Status, true, L"status") \
		UBA_VISUALIZER_FLAG(ActiveProcesses, false, L"active processes") \
		UBA_VISUALIZER_FLAG(TitleBars, true, L"instance title bars") \
		UBA_VISUALIZER_FLAG(DetailedData, false, L"detailed data (use -UbaDetailedTrace for even more)") \
		UBA_VISUALIZER_FLAG(CpuMemStats, true, L"cpu/mem stats") \
		UBA_VISUALIZER_FLAG(NetworkStats, true, L"network stats") \
		UBA_VISUALIZER_FLAG(DriveStats, true, L"drive stats") \
		UBA_VISUALIZER_FLAG(ActiveProcessGraph, false, L"graph of active processes over time") \
		UBA_VISUALIZER_FLAG(ProcessBars, true, L"process bars") \
		UBA_VISUALIZER_FLAG(FinishedProcesses, true, L"finished process bars") \
		UBA_VISUALIZER_FLAG(Timeline, true, L"timeline") \
		UBA_VISUALIZER_FLAG(Workers, false, L"workers (threads on host taking care of requests from helpers)") \
		UBA_VISUALIZER_FLAG(CursorLine, false, L"cursor (vertical line)") \

	#define UBA_VISUALIZER_FLAGS2 \
		UBA_VISUALIZER_FLAG(ShowProcessText, true, L"Show text in process bars") \
		UBA_VISUALIZER_FLAG(ShowReadWriteColors, true, L"Show colors for read/write times in process bars") \
		UBA_VISUALIZER_FLAG(ScaleHorizontalWithScrollWheel, false, L"Use scroll wheel to scale horizontally") \
		UBA_VISUALIZER_FLAG(DarkMode, false, L"Use dark mode to draw visualizer") \
		UBA_VISUALIZER_FLAG(AutoSaveSettings, true, L"Auto save Position/Settings on close") \
		UBA_VISUALIZER_FLAG(ShowAllTraces, true, L"Show all traces started on channel") \
		UBA_VISUALIZER_FLAG(SortActiveRemoteSessions, true, L"Sort active sessions on top") \
		UBA_VISUALIZER_FLAG(AutoScaleHorizontal, true, L"Automatically scale horizontally to fit processes") \
		UBA_VISUALIZER_FLAG(LockTimelineToBottom, true, L"Lock timeline to always paint at bottom") \

	struct VisualizerConfig
	{
		VisualizerConfig(const tchar* filename);

		bool Load(Logger& logger);
		bool Save(Logger& logger);

		TString filename;

		int x = 100;
		int y = 100;
		u32 width = 1500;
		u32 height = 1500;
		u32 fontSize = 13;
		TString fontName;
		u32 maxActiveVisible = 5;
		u32 maxActiveProcessHeight = 16;
		u32 boxHeight = 12;
		float horizontalScaleValue = 0.5f;
		bool useD2D = false;

		#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) bool show##name = defaultValue;
		UBA_VISUALIZER_FLAGS1
		#undef UBA_VISUALIZER_FLAG

		#define UBA_VISUALIZER_FLAG(name, defaultValue, desc) bool name = defaultValue;
		UBA_VISUALIZER_FLAGS2
		#undef UBA_VISUALIZER_FLAG

		u64 parent = 0;
	};
}
