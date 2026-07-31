// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"

// Shared logging channel for the audio test helpers.
AUDIOTESTHELPER_API DECLARE_LOG_CATEGORY_EXTERN(LogAudioTestHelper, Log, All);

class FAudioTestHelperModule : public IModuleInterface
{
};
