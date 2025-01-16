// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OutfitAssetEngineModule"

namespace UE::Chaos::ClothAsset
{
	class FOutfitAssetEngineModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
		}

		virtual void ShutdownModule() override
		{
		}
	};
}  // namespace UE::Chaos::ClothAsset

IMPLEMENT_MODULE(UE::Chaos::ClothAsset::FOutfitAssetEngineModule, ChaosOutfitAssetEngine);

#undef LOCTEXT_NAMESPACE
