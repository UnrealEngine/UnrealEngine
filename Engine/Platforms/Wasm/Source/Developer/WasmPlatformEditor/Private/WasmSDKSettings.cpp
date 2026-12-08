// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmSDKSettings.h"
#include "IWasmTargetPlatformControlsModule.h"
#include "Modules/ModuleManager.h"

//#include "EngineTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WasmSDKSettings)

#define LOCTEXT_NAMESPACE "FWasmPlatformEditorModule"

DEFINE_LOG_CATEGORY_STATIC(WasmSDKSettings, Log, All);

UWasmSDKSettings::UWasmSDKSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, TargetPlatformModule(nullptr)
{
}

#if WITH_EDITOR
void UWasmSDKSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (!TargetPlatformModule)
	{
		TargetPlatformModule = FModuleManager::LoadModulePtr<IWasmTargetPlatformControlsModule>("WasmTargetPlatformControls");
	}
	if (TargetPlatformModule)
	{
		UpdateGlobalUserConfigFile();
		TargetPlatformModule->RefreshAvailableDevices();
	}
}

#endif //WITH_EDITOR
#undef LOCTEXT_NAMESPACE
