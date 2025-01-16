// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/AssetDefinition_OutfitAsset.h"
#include "ChaosClothAsset/OutfitAssetEditorStyle.h"
#include "ChaosClothAsset/OutfitEditorCommands.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OutfitAssetEngineModule"

namespace UE::Chaos::ClothAsset
{
	class FOutfitAssetEditorModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			// Register asset icons
			FOutfitAssetEditorStyle::Get();

			// Register editor commands
			FOutfitEditorCommands::Register();

			// TODO Register visualizations (see FChaosClothAssetEditorModule::StartupModule() in ChaosClothAssetEditorModule.cpp)
		}

		virtual void ShutdownModule() override
		{
			if (UObjectInitialized())
			{
				// TODO Deregister visualizations (see FChaosClothAssetEditorModule::StartupModule() in ChaosClothAssetEditorModule.cpp)
				FOutfitEditorCommands::Unregister();
			}
		}
	};
} // namespace UE::Chaos::ClothAsset

IMPLEMENT_MODULE(UE::Chaos::ClothAsset::FOutfitAssetEditorModule, ChaosOutfitAssetEditor);

#undef LOCTEXT_NAMESPACE
