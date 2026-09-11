// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "UbaVisualizerLinuxApi.h"
#include <string>

namespace uba
{
	struct VisualizerLinuxOptions
	{
		std::string file, named, config, font;
		std::string channel = "Default";
		std::string screenshot;
		std::string settingsTest;
		unsigned replay = 0;
		unsigned smokeFrames = 0;
		bool listen = true;
		bool selfTest = false;
		bool liveTest = false;
		VisualizerLinuxDisplay display = VisualizerLinuxDisplay::Auto;
	};
	int RunVisualizerLinux(const VisualizerLinuxOptions& options);
}
