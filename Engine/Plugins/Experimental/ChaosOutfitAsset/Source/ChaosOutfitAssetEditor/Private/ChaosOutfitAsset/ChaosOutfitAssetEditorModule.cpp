// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosOutfitAsset/AssetDefinition_OutfitAsset.h"
#include "ChaosOutfitAsset/OutfitAssetEditorStyle.h"
#include "ChaosOutfitAsset/OutfitEditorCommands.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OutfitAssetEngineModule"

namespace UE::Chaos::OutfitAsset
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
} // namespace UE::Chaos::OutfitAsset

IMPLEMENT_MODULE(UE::Chaos::OutfitAsset::FOutfitAssetEditorModule, ChaosOutfitAssetEditor);

#undef LOCTEXT_NAMESPACE
