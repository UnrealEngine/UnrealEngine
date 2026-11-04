// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.7)

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"
#include "Misc/CoreDelegates.h"
#include "Interfaces/ITargetPlatformControlsModule.h"
#include "WasmTargetPlatformControls.h"
#include "IWasmTargetPlatformSettingsModule.h"

class FWasmTargetPlatformControlsModule : public ITargetPlatformControlsModule
{
public:
	virtual void StartupModule() override
	{
		// UE59 WEB-21: the editor commands (Wasm.LaunchOn) once the editor exists; not in commandlets (cooks)
		if (GIsEditor && !IsRunningCommandlet())
		{
			FCoreDelegates::GetOnPostEngineInit().AddLambda([]()
			{
				if (FModuleManager::Get().ModuleExists(TEXT("WasmPlatformEditor")))
				{
					FModuleManager::Get().LoadModule(TEXT("WasmPlatformEditor"));
				}
			});
		}
	}

	virtual void GetTargetPlatformControls(TArray<ITargetPlatformControls*>& TargetPlatforms, FName& PlatformSettingsModuleName) override
	{
		if (IWasmTargetPlatformSettingsModule* Settings = FModuleManager::GetModulePtr<IWasmTargetPlatformSettingsModule>(PlatformSettingsModuleName))
		{
			if (Settings->GetSettings())
			{
				TargetPlatforms.Add(new FWasmTargetPlatformControls(Settings->GetSettings()));
				// The ASTC cook flavor (Wasm_ASTC) after the vanilla platform, whose platform info it needs; the same settings
				// object (a flavor keeps no settings of its own)
				TargetPlatforms.Add(new FWasmASTCTargetPlatformControls(Settings->GetSettings()));
			}
		}
	}
};

IMPLEMENT_MODULE(FWasmTargetPlatformControlsModule, WasmTargetPlatformControls);
