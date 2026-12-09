// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "WasmTargetPlatformControls.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/ITargetPlatformModule.h"
#include "Interfaces/ITargetPlatformControlsModule.h"
#include "IWasmTargetPlatformControlsModule.h"
#include "Interfaces/ITargetPlatformSettingsModule.h"

/**
 * Module for the HTML5 target platform controls
 */
class FWasmTargetPlatformControlsModule : public IWasmTargetPlatformControlsModule
{
	/** Destructor. */
	virtual ~FWasmTargetPlatformControlsModule()
	{
	}

protected:
	virtual void GetTargetPlatformControls(TArray<ITargetPlatformControls*>& TargetPlatforms, FName& PlatformSettingsModuleName) override
	{
		if (FWasmTargetPlatformControls::IsUsable())
		{
			ITargetPlatformSettingsModule* ModuleSettings = FModuleManager::GetModulePtr<ITargetPlatformSettingsModule>(PlatformSettingsModuleName);
			if (ModuleSettings != nullptr)
			{
				TArray<ITargetPlatformSettings*> TargetPlatformSettings = ModuleSettings->GetTargetPlatformSettings();
				// Only need one TPS for PS4
				check(TargetPlatformSettings.Num() == 1);

				TargetPlatforms.Add(new FWasmTargetPlatformControls(false, TargetPlatformSettings[0]));
				TargetPlatforms.Add(new FWasmTargetPlatformControls(true, TargetPlatformSettings[0]));

				RefreshAvailableDevices();
			}
		}
	}

	virtual void RefreshAvailableDevices() override
	{
		// @todo wasm: cache the TP, or be able to query it to refresh
		//if (Singleton)
		//{
		//	((FHTML5TargetPlatform*)Singleton)->RefreshHTML5Setup();
		//}
	}

public:

	// Begin IModuleInterface interface

	virtual void StartupModule() override
	{

	}

	virtual void ShutdownModule() override
	{

	}

	// End IModuleInterface interface


private:

};


IMPLEMENT_MODULE( FWasmTargetPlatformControlsModule, WasmTargetPlatformControls);
