// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "ObjectTrace.h"
#include "CoreMinimal.h"
#include "Trace/Trace.h"

#define ANIMNEXT_TRACE_ENABLED (OBJECT_TRACE_ENABLED && !(UE_BUILD_SHIPPING || UE_BUILD_TEST))

#if ANIMNEXT_TRACE_ENABLED

UE_TRACE_CHANNEL_EXTERN(AnimNextChannel, ANIMNEXT_API);

struct FAnimNextModuleInstance;

namespace UE::AnimNext
{

struct FAnimNextTrace
{
	ANIMNEXT_API static void Reset();
	ANIMNEXT_API static void OutputAnimNextModuleInstance(const FAnimNextModuleInstance* ModuleInstance);
	ANIMNEXT_API static void OutputAnimNextModuleInstanceVariables(const FAnimNextModuleInstance* ModuleInstance);
};

}


#define TRACE_ANIMNEXT_MODULE(Module) UE::AnimNext::FAnimNextTrace::OutputAnimNextModuleInstance(Module);
#define TRACE_ANIMNEXT_MODULE_VARIABLES(Module) UE::AnimNext::FAnimNextTrace::OutputAnimNextModuleInstanceVariables(Module);
#else
#define TRACE_ANIMNEXT_MODULE(Module)
#define TRACE_ANIMNEXT_MODULE_VARIABLES(Module)
#endif
