// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceMemory.h"
#include "HAL/LowLevelMemStats.h"

DECLARE_LLM_MEMORY_STAT(TEXT("Cadence/Simulation"), STAT_CadenceSimulationLLM, STATGROUP_LLMFULL);
DECLARE_LLM_MEMORY_STAT(TEXT("Cadence/StateCache"), STAT_CadenceStateCacheLLM, STATGROUP_LLMFULL);
DECLARE_LLM_MEMORY_STAT(TEXT("Cadence/VisualDebugger"), STAT_CadenceVisualDebuggerLLM, STATGROUP_LLMFULL);

LLM_DEFINE_TAG(Cadence_Simulation, NAME_None, NAME_None, GET_STATFNAME(STAT_CadenceSimulationLLM));
LLM_DEFINE_TAG(Cadence_StateCache, NAME_None, NAME_None, GET_STATFNAME(STAT_CadenceStateCacheLLM));
LLM_DEFINE_TAG(Cadence_VisualDebugger, NAME_None, NAME_None, GET_STATFNAME(STAT_CadenceVisualDebuggerLLM));
