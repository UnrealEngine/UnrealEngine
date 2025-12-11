// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaNetworkClient.h"
#include "UbaThread.h"
#include "UbaTraceReader.h"
#include "UbaVisualizerConfig.h"

namespace uba
{
	class Visualizer
	{
	public:
		Visualizer(VisualizerConfig& config, Logger& logger);

		Logger& m_logger;
		VisualizerConfig m_config;
		TraceReader m_trace;
		TraceView m_traceView;
	};
}
