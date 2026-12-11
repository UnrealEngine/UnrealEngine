// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Fonts/FontCoreGlobals.h"

#include "Fonts/FontMemoryTags.h"

DEFINE_LOG_CATEGORY(LogFontCore);

#if ENABLE_LOW_LEVEL_MEM_TRACKER

LLM_DEFINE_TAG(UI_Text, "UI Text", TEXT("UI"), GET_STATFNAME(STAT_UI_TextLLM), GET_STATFNAME(STAT_UISummaryLLM));
LLM_DEFINE_TAG(UI_Texture, "UI Texture", TEXT("UI"), GET_STATFNAME(STAT_UI_TextureLLM), GET_STATFNAME(STAT_UISummaryLLM));

DEFINE_STAT(STAT_UI_TextLLM);
DEFINE_STAT(STAT_UI_TextureLLM);

#endif // ENABLE_LOW_LEVEL_MEM_TRACKER
