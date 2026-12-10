// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialGrassDataProvider.h"

#include "Features/IModularFeatures.h"

const FName IMaterialGrassDataProvider::FeatureName(TEXT("MaterialGrassDataProvider"));

IMaterialGrassDataProvider* GetMaterialGrassDataProvider()
{
	// Deliberately does not load the Landscape module: if no provider is registered there is no
	// landscape grass-output expression in play, so there is nothing to gather.
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.IsModularFeatureAvailable(IMaterialGrassDataProvider::FeatureName))
	{
		return &ModularFeatures.GetModularFeature<IMaterialGrassDataProvider>(IMaterialGrassDataProvider::FeatureName);
	}

	return nullptr;
}
