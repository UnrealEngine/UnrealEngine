// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/ITargetPlatformSettingsModule.h"
#include "WasmTargetPlatformSettings.h"

/**
 * Module for the HTML5 target platform.
 */
class FWasmTargetPlatformSettingsModule : public ITargetPlatformSettingsModule
{
public:

	~FWasmTargetPlatformSettingsModule( )
	{
	}
	
	virtual void GetTargetPlatformSettings(TArray<ITargetPlatformSettings*>& TargetPlatforms) override
	{
		TargetPlatforms.Add(new FWasmTargetPlatformSettings());
	}

};

IMPLEMENT_MODULE(FWasmTargetPlatformSettingsModule, WasmTargetPlatformSettings);
