// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaTraceReader.h"
#include "UbaVisualizerConfig.h"

namespace uba
{
	class Visualizer
	{
	public:
		Visualizer(VisualizerConfig& config, Logger& logger);


	protected:
		u64 GetPlayTime();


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


		Logger& m_logger;
		VisualizerConfig m_config;
		TraceReader m_trace;
		TraceView m_traceView;

		bool m_paused = false;
		u32 m_replay = 0;
		u64 m_startTime = 0;
		u64 m_pauseTime = 0;
		u64 m_pauseStart = 0;
	};
}
