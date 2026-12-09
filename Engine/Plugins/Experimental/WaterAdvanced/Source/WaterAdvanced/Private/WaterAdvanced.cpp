// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WaterAdvanced.h"
#include "ShallowWaterRiverDetails.h"
#include "ShallowWaterRiverActor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "ShaderCore.h" // AddShaderSourceDirectoryMapping

#if WITH_EDITOR
#include "Engine/Engine.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorModule.h"
#endif

#define LOCTEXT_NAMESPACE "FWaterAdvancedModule"

void FWaterAdvancedModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
#if WITH_EDITOR
	// This module loads at PostConfigInit so its global shaders register in time, which is too early to load
	// PropertyEditor. A module loaded later than that (hot reload, late plugin enable) has already missed the delegate.
	if (GEngine != nullptr && GEngine->IsInitialized())
	{
		RegisterDetailCustomizations();
	}
	else
	{
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FWaterAdvancedModule::RegisterDetailCustomizations);
	}
#endif
	FString PluginShaderDir = FPaths::Combine(IPluginManager::Get().FindPlugin(TEXT("WaterAdvanced"))->GetBaseDir(), TEXT("Shaders"));
	AddShaderSourceDirectoryMapping(TEXT("/Plugin/Experimental/WaterAdvanced"), PluginShaderDir);
}

void FWaterAdvancedModule::ShutdownModule()
{
#if WITH_EDITOR
	FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
#endif
}

#if WITH_EDITOR
void FWaterAdvancedModule::RegisterDetailCustomizations()
{
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	PropertyModule.RegisterCustomClassLayout(
		UShallowWaterRiverComponent::StaticClass()->GetFName(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FShallowWaterRiverDetails::MakeInstance));
}
#endif

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FWaterAdvancedModule, WaterAdvanced)
