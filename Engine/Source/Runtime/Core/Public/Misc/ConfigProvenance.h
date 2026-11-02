// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

/**
 * UE59 AIX-7: effective configuration for agent runs. When a run result is set up (Misc/RunResult.h), the process prints one
 * `UE_RUN CONFIG {...}` marker after engine init (build, command line, frame-limiter cvars, every console variable away from
 * its default with value, default and SetBy), and Shipping/Test builds warn about switches they ignore. The console command
 * `Config.Explain <cvar>` prints one variable's provenance in any build with console commands.
 */
namespace UE::ConfigProvenance
{
	namespace Private
	{
		/** RunResult's setup calls this once. */
		void Initialize();
	}
}
