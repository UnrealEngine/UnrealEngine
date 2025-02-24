// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RewindDebugger/AnimNextTrace.h"

#if ANIMNEXT_TRACE_ENABLED

struct FAnimNextGraphInstance;

namespace UE::AnimNext
{
	void TraceGraphInstances(const FAnimNextGraphInstance& RootGraph);
}

#define TRACE_ANIMNEXT_GRAPHINSTANCES(RootGraph) UE::AnimNext::TraceGraphInstances(RootGraph);

#else

#define TRACE_ANIMNEXT_GRAPHINSTANCES(RootGraph)

#endif
