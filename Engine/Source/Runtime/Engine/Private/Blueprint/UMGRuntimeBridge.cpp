// Copyright Epic Games, Inc. All Rights Reserved.

#include "Blueprint/UMGRuntimeBridge.h"

#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

const FName IUMGRuntimeBridge::FeatureName(TEXT("UMGRuntimeBridge"));

IUMGRuntimeBridge* GetUMGRuntimeBridge()
{
	static const FName UMGModuleName(TEXT("UMG"));

	// Ensure UMG is loaded so it has had a chance to register the bridge feature.
	FModuleManager::Get().LoadModule(UMGModuleName);

	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.IsModularFeatureAvailable(IUMGRuntimeBridge::FeatureName))
	{
		return &ModularFeatures.GetModularFeature<IUMGRuntimeBridge>(IUMGRuntimeBridge::FeatureName);
	}

	return nullptr;
}
