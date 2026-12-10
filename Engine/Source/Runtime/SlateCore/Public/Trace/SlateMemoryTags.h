// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/LowLevelMemTracker.h"
#include "HAL/LowLevelMemStats.h"

#define UE_API SLATECORE_API

/**
 * This file contains LLM tags for subcategories of the UI LLM tag. 
 * 
 * For more into on each macro, please see: LowLevelMemTracker
 */

#if ENABLE_LOW_LEVEL_MEM_TRACKER

// Declare LLM tags, note that these can only be used by modules that include SlateCore
LLM_DECLARE_TAG_API(UI_Slate, UE_API);
LLM_DECLARE_TAG_API(UI_UMG, UE_API);
LLM_DECLARE_TAG_API(UI_Text, UE_API);
LLM_DECLARE_TAG_API(UI_Texture, UE_API);
LLM_DECLARE_TAG_API(UI_Style, UE_API);

// Declare stat groups per tag, definition and association with UI tag is done in .cpp
DECLARE_LLM_MEMORY_STAT_EXTERN(TEXT("UI_Slate"), STAT_UI_SlateLLM, STATGROUP_LLMFULL, UE_API);
DECLARE_LLM_MEMORY_STAT_EXTERN(TEXT("UI_UMG"), STAT_UI_UMGLLM, STATGROUP_LLMFULL, UE_API);
DECLARE_LLM_MEMORY_STAT_EXTERN(TEXT("UI_Text"), STAT_UI_TextLLM, STATGROUP_LLMFULL, UE_API);
DECLARE_LLM_MEMORY_STAT_EXTERN(TEXT("UI_Texture"), STAT_UI_TextureLLM, STATGROUP_LLMFULL, UE_API);
DECLARE_LLM_MEMORY_STAT_EXTERN(TEXT("UI_Style"), STAT_UI_StyleLLM, STATGROUP_LLMFULL, UE_API);

#endif // ENABLE_LOW_LEVEL_MEM_TRACKER

#undef UE_API
