// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaVisualizer.h"

namespace uba
{
	Visualizer::Visualizer(VisualizerConfig& config, Logger& logger)
	:	m_logger(logger)
	,	m_config(config)
	,	m_trace(logger)
	{
	}

	u64 Visualizer::GetPlayTime()
	{
		u64 currentTime = m_paused ? m_pauseStart : GetTime();
		u64 playTime = 0;
		if (m_traceView.startTime && currentTime > (m_traceView.startTime + m_pauseTime))
			playTime = currentTime - m_traceView.startTime - m_pauseTime;
		if (m_replay)
			playTime *= m_replay;
		return playTime;
	}
}