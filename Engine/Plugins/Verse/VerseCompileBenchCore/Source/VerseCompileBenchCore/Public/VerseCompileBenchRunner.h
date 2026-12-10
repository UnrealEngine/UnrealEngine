// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class IBenchmarkProject;

/** How many iterations to run and where to write results for a single benchmarked project. */
struct FVerseCompileBenchRunOptions
{
	// Timed iterations per scenario (median/min reported).
	int32 Iterations = 5;
	// Warmup iterations run before timing starts (not recorded).
	int32 Warmup = 1;
	// Run only the `cold` and `settled_noop` scenarios (applies no source edits).
	bool bColdOnly = false;
	// Directory that receives the per-project `<name>.json` result file.
	FString JsonDir;
};

/**
 * Drives one project through every scenario (cold, body/interface edits, settled checks), prints the timing table,
 * and writes the JSON result. Returns the number of correctness failures (build failures or unexpected rebuild sets);
 * 0 means every scenario built and rebuilt exactly the expected package band, so the timings are trustworthy.
 *
 * Requires the Solaris module to be initialized and the native Verse packages the project resolves against to be
 * loaded by the caller before this runs.
 */
// AUTORTFM_DISABLE must be on this first declaration, not only the definition, because the AutoRTFM compiler rejects
// it otherwise. It must also precede the API macro: in modular builds that macro expands to an attribute after which
// the compiler applies AUTORTFM_DISABLE to the return type and rejects it.
AUTORTFM_DISABLE VERSECOMPILEBENCHCORE_API int32 RunVerseCompileBenchmark(const IBenchmarkProject& Project, const FVerseCompileBenchRunOptions& Options);
