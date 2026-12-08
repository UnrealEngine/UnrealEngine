// Copyright Epic Games, Inc. All Rights Reserved.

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
