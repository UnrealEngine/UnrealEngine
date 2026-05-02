// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UbaLogger.h"
#include "UbaNinjaDepsLog.h"
#include "UbaNinjaParser.h"
#include "UbaStringBuffer.h"

namespace uba
{
	class Scheduler;

	// Absolute directory of the ninja file (trailing sep). Falls back to workingDir.
	void ResolveNinjaDir(StringBufferBase& out, const tchar* ninjaFile, StringView workingDir);

	// Carries edge maps + target set between ParseNinjaFile and EnqueueCommands.
	struct NinjaParseState
	{
		Vector<u32>     outputToEdge;
		Vector<u8>      edgesToBuildFlags;
		Vector<u32>     edgeToProcessIndex;
		Vector<u8>      wantedOutputs;
		u32             phonyId = 0;
		bool            wantAll = false; // set when no targets specified

		// Per-processIdx callback payload via ProcessStartInfo::breadcrumbs.
		// Encoding: <'R'|'N'><16-hex-cmdhash><abs-primary-output>. userData
		// is unusable here — scheduler overwrites it with its ExitProcessInfo.
		Vector<TString> primaryOutByProcessIdx;
	};

	// Phase 1: intern target IDs, register edge-parsed callback, parse the ninja file.
	// Safe to run on a background thread.
	// `buildRoot` is the anchor for relative paths inside the file (ninja's
	// cwd-at-invocation / `-C dir`). Null defaults to the ninja file's own dir,
	// only correct when those coincide (`-C out/Default` for chromium/llvm).
	bool ParseNinjaFile(LoggerWithWriter& logger, NinjaParser& parser,
	                    const tchar* ninjaFile, const Vector<TString>& specifiedTargets,
	                    NinjaParseState& outState, const tchar* buildRoot = nullptr);

	// Phase 2: BFS target selection, output cleaning, weight computation, scheduler enqueue.
	// Call after ParseNinjaFile.
	// `noUpToDate` skips the mtime check and enqueues every needed edge.
	// `verbose` prints `[N/total] <command>` per edge (matches `ninja -v`).
	// `toolCommands` mimics `ninja -t commands`: prints the EXACT post-Expand
	// argv per edge then returns without scheduling.
	// `logIndex` / `logIndexLoaded` owned by caller; populated via NinjaLogIndex::Load,
	// typically on a worker joined just before this call. If unloaded, depfile-
	// discovered scheduling deps and deps-log lookups are skipped.
	bool EnqueueCommands(LoggerWithWriter& logger, NinjaParser& parser, Scheduler& scheduler,
	                     NinjaParseState& state, StringView workingDir,
	                     bool rebuild, bool cleanOnly, bool noShowIncludes, bool noUpToDate,
	                     bool verbose, bool dryRun, const tchar* yamlFile,
	                     u32 cacheBucketId, bool forceRemote, bool toolCommands,
	                     const tchar* ninjaFile,
	                     NinjaLogIndex& logIndex, bool logIndexLoaded);
}
