// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/LowLevelMemStats.h"
#include "Modules/ModuleManager.h"
#include "SubsonicCoreLog.h"
#include "SubsonicMemory.h"

DEFINE_LOG_CATEGORY(LogSubsonic);

DECLARE_LLM_MEMORY_STAT(TEXT("Subsonic"), STAT_SubsonicLLM, STATGROUP_LLMFULL);
LLM_DEFINE_TAG(Audio_Subsonic, TEXT("Subsonic"), TEXT("Audio"), GET_STATFNAME(STAT_SubsonicLLM), GET_STATFNAME(STAT_AudioSummaryLLM));

IMPLEMENT_MODULE(FDefaultModuleImpl, SubsonicCore)
