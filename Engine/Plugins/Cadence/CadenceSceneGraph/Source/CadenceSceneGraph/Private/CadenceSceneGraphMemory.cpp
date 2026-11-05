// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceSceneGraphMemory.h"
#include "HAL/LowLevelMemStats.h"

DECLARE_LLM_MEMORY_STAT(TEXT("Cadence/SceneGraph"), STAT_CadenceSceneGraphLLM, STATGROUP_LLMFULL);

LLM_DEFINE_TAG(Cadence_SceneGraph, NAME_None, NAME_None, GET_STATFNAME(STAT_CadenceSceneGraphLLM));
