// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceMemoryTracker.h"
#include "HAL/LowLevelMemStats.h"

DECLARE_LLM_MEMORY_STAT(TEXT("Cadence"), STAT_CadenceLLM, STATGROUP_LLMFULL);
DECLARE_LLM_MEMORY_STAT(TEXT("Cadence/Input"), STAT_CadenceInputLLM, STATGROUP_LLMFULL);

/** A child of Networking: its amount rolls into the parent's, and the parent alone feeds the Networking summary stat, a set every tag writing it would overwrite. */
LLM_DEFINE_TAG(Cadence, NAME_None, TEXT("Networking"), GET_STATFNAME(STAT_CadenceLLM), NAME_None);
LLM_DEFINE_TAG(Cadence_Input, NAME_None, NAME_None, GET_STATFNAME(STAT_CadenceInputLLM));
