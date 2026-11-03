// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.7): one Wasm target platform (the game; no editor, server or client variants).

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "IWasmTargetPlatformSettingsModule.h"
#include "WasmTargetPlatformSettings.h"

class FWasmTargetPlatformSettingsModule : public IWasmTargetPlatformSettingsModule
{
public:
	virtual void GetTargetPlatformSettings(TArray<ITargetPlatformSettings*>& TargetPlatforms) override
	{
		if (!Settings)
		{
			Settings = new FWasmTargetPlatformSettings();
		}
		TargetPlatforms.Add(Settings);
	}

	virtual ITargetPlatformSettings* GetSettings() const override
	{
		return Settings;
	}

private:
	ITargetPlatformSettings* Settings = nullptr;
};

IMPLEMENT_MODULE(FWasmTargetPlatformSettingsModule, WasmTargetPlatformSettings);
