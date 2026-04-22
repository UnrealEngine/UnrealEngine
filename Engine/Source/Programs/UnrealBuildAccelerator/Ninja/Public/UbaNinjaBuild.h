// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaLogger.h"
#include "UbaNinjaParser.h"

namespace uba
{
	class Scheduler;

	// State produced by ParseNinjaFile and consumed by EnqueueCommands.
	// Carries the edge maps and target set across the two phases.
	struct NinjaParseState
	{
		Vector<u32> outputToEdge;
		Vector<u8>  edgesToBuildFlags;
		Vector<u32> edgeToProcessIndex;
		Vector<u8>  wantedOutputs;
		u32         phonyId = 0;
		bool        wantAll = false; // True when no targets specified; set by ParseNinjaFile
	};

	// Phase 1: intern target IDs, register the edge-parsed callback, and parse the ninja file.
	// Can be run on a background thread while the caller does other initialization work.
	bool ParseNinjaFile(LoggerWithWriter& logger, NinjaParser& parser,
	                    const tchar* ninjaFile, const Vector<TString>& specifiedTargets,
	                    NinjaParseState& outState);

	// Phase 2: BFS target selection, output cleaning, weight computation, and scheduler enqueue.
	// Must be called after ParseNinjaFile has completed.
	bool EnqueueCommands(LoggerWithWriter& logger, NinjaParser& parser, Scheduler& scheduler,
	                     NinjaParseState& state, StringView workingDir,
	                     bool rebuild, bool cleanOnly, bool noShowIncludes,
	                     bool dryRun, const tchar* yamlFile, u32 cacheBucketId, bool forceRemote);
}
