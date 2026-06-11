// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseAssets, Log, All);

class FVerseAssetsModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	AUTORTFM_DISABLE virtual void StartupModule() override;
	AUTORTFM_DISABLE virtual void ShutdownModule() override;
};
