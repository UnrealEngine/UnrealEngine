// Copyright Epic Games, Inc. All Rights Reserved.

#pragma  once 

/*------------------------------------------------------------------------------------
ILinuxTargetPlatformSettingsModule interface
------------------------------------------------------------------------------------*/

#include "CoreMinimal.h"
#include "Interfaces/ITargetPlatformSettingsModule.h"

class ILinuxTargetPlatformSettingsModule : public ITargetPlatformSettingsModule
{
public:
	virtual void GetPlatformSettingsMaps(TMap<FString, ITargetPlatformSettings*>& OutMap) = 0;
	/** Null unless the project sets [CookedEditorSettings] bSupportCookedEditor */
	virtual ITargetPlatformSettings* GetCookedEditorPlatformSettings() = 0;
	virtual ITargetPlatformSettings* GetCookedCookerPlatformSettings() = 0;
};
