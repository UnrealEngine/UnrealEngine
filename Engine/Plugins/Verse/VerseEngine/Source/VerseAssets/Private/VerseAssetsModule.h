// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
