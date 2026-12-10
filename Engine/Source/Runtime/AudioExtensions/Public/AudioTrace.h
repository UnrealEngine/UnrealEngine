// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/PlatformMisc.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Stats/Stats.h"

// Named CPU-profiler scopes intended to be left in the hot audio render path.
//
// A bare TRACE_CPUPROFILER_EVENT_SCOPE_TEXT also emits a platform named event (PIX/Razor markers) on every
// call regardless of `stat namedevents` - always-on instrumentation overhead in the audio render path. These
// macros gate the named event on `stat namedevents` (GCycleStatsShouldEmitNamedEvents) and the Unreal Insights
// timing scope on the cpu trace channel, so there is no cost unless one of those is actively enabled. Use the
// _TEXT / _ASSET variants for dynamic per-asset names; keep granularity per-source / per-block (never per-node)
// so the name-building cost stays negligible.
#if !defined(AUDIO_CPUPROFILERTRACE_ENABLED)
	#if CPUPROFILERTRACE_ENABLED && ENABLE_NAMED_EVENTS
		#define AUDIO_CPUPROFILERTRACE_ENABLED 1
	#else
		#define AUDIO_CPUPROFILERTRACE_ENABLED 0
	#endif
#endif

#if AUDIO_CPUPROFILERTRACE_ENABLED

#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_COND(Name, Cond) \
	FScopedNamedEventConditionalStatic ANONYMOUS_VARIABLE(AudioNamedEvent_)(FColor::Green, NAMED_EVENT_STR(#Name), GCycleStatsShouldEmitNamedEvents > 0 && (Cond)); \
	TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(Name, Cond);

#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE(Name) \
	AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_COND(Name, true)

#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_TEXT_COND(Name, Cond) \
	FScopedNamedEventConditional ANONYMOUS_VARIABLE(AudioNamedEvent_)(FColor::Green, Name, GCycleStatsShouldEmitNamedEvents > 0 && (Cond)); \
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT_CONDITIONAL(Name, Cond);

#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(Name) \
	AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_TEXT_COND(Name, true)

// Opens a per-asset CPU timing scope named "<NamePrefix><NameSuffix>" (e.g. "Audio::SourceDecode Footstep"),
// building the name with a string builder so it is visible per-asset in the Unreal Insights
// timing view. NamePrefix is typically a TEXT() literal; NameSuffix is anything FStringBuilderBase supports via
// operator<< (an FName, FString, TCHAR*, ...). The whole thing - including the string build - compiles out when
// audio CPU tracing is disabled, so call sites need no #if AUDIO_CPUPROFILERTRACE_ENABLED guard.
#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_ASSET(NamePrefix, NameSuffix) \
	TStringBuilder<128> UE_JOIN(AudioTraceScopeName, __LINE__); \
	UE_JOIN(AudioTraceScopeName, __LINE__) << NamePrefix << NameSuffix; \
	AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(UE_JOIN(AudioTraceScopeName, __LINE__).ToString())

#else // AUDIO_CPUPROFILERTRACE_ENABLED

#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_COND(Name, Cond)
#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE(Name)
#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_TEXT_COND(Name, Cond)
#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(Name)
#define AUDIO_TRACE_CPUPROFILER_EVENT_SCOPE_ASSET(NamePrefix, NameSuffix)

#endif // AUDIO_CPUPROFILERTRACE_ENABLED
