// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/LowLevelMemTracker.h"

#if ENABLE_LOW_LEVEL_MEM_TRACKER

// Private defines configuring LLM; see also public defines in LowLevelMemTracker.h
// LLM_ALLOW_NAMES_TAGS: Set to 1 to allow arbitrary FNames to be used as tags, at the cost of more LLM memory usage per allocation. Set to 0 to store only the top-level ELLMTag for each allocation.
// LLM_SCOPES always use FNames for the definition of their tag
// Storing these tags on each allocation however requires 4 bytes per allocation
// To reduce the memory overhead of LLM, this can be reduced to 1 byte per allocation at the cost of showing only the top-level 256 Tags; tags are replaced with their containing toplevel tag during allocation.
// This setting is ignored if features requiring more information per allocation (LLM_ALLOW_STATS, LLM_ALLOW_ASSETS_TAGS) are enabled
#ifndef LLM_ALLOW_NAMES_TAGS
#define LLM_ALLOW_NAMES_TAGS 1
#endif

// Enable storing the full tag for each alloc if (1) arbitrary names tags are allowed or (2) Stats are allowed (stats use names tags) or (3) Asset tags are allowed (assets use names tags)
#define LLM_ENABLED_FULL_TAGS (LLM_ALLOW_NAMES_TAGS || LLM_ALLOW_STATS || LLM_ALLOW_ASSETS_TAGS)

// Whether to enable running with reduced threads. This is currently enabled because the engine crashes with -norenderthread
#define LLM_ENABLED_REDUCE_THREADS 0

// this controls if the commandline is used to enable tracking, or to disable it. If LLM_COMMANDLINE_ENABLES_FUNCTIONALITY is true, 
// then tracking will only happen through Engine::Init(), at which point it will be disabled unless the commandline tells 
// it to keep going (with -llm). If LLM_COMMANDLINE_ENABLES_FUNCTIONALITY is false, then tracking will be on unless the commandline
// disables it (with -nollm)
#ifndef LLM_COMMANDLINE_ENABLES_FUNCTIONALITY
#define LLM_COMMANDLINE_ENABLES_FUNCTIONALITY 1
#endif 

// when set to 1, forces LLM to be enabled without having to parse the command line.
#ifndef LLM_AUTO_ENABLE
#define LLM_AUTO_ENABLE 0
#endif

// There is a little memory and cpu overhead in tracking peak memory but it is generally more useful than current memory.
// Disable if you need a little more memory or speed
#define LLM_ENABLED_TRACK_PEAK_MEMORY 1

// Enable to allow memory tracking to be passed through to external tools without the extra overhead of LLM also tracking allocations.
#define UE_ONLY_USE_PLATFORM_TRACKER 0

#define LLM_CSV_PROFILER_WRITER_ENABLED CSV_PROFILER_STATS

static_assert(static_cast<uint32>(ELLMTagSet::Max) == 4, "You added a new TagSet, please update the #ifs below");
#if LLM_ALLOW_ASSETS_TAGS
#define LLM_TAGSET_MAX 3
#else
#define LLM_TAGSET_MAX 2
#endif

namespace UE::LLMPrivate
{

enum class ETagReferenceSource : uint8
{
	Scope,
	Declare,
	EnumTag,
	CustomEnumTag,
	FunctionAPI,
	ImplicitParent
};

} // namespace UE::LLMPrivate

#endif		// #if ENABLE_LOW_LEVEL_MEM_TRACKER
