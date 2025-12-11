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
}