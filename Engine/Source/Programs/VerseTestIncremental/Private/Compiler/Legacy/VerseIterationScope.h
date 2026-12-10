// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "ProfilingDebugging/CpuProfilerTrace.h"

/**
 * Times blocks of code for the Verse Iteration Times benchmark as CPU trace scopes named VerseIteration/<Name>. They record
 * whenever the cpu trace channel is on, like any other CPU scope. A capture is a root whose call tree and time until the
 * next frame are reported from the trace.
 */
#define VERSE_ITERATION_SCOPE(Name) \
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("VerseIteration/" #Name)

#define VERSE_ITERATION_CAPTURE(Name) \
	TRACE_CPUPROFILER_EVENT_SCOPE_STR("VerseIterationCapture/" #Name)
