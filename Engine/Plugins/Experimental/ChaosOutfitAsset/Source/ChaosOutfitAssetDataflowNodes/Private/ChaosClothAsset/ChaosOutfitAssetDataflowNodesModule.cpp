// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetToOutfitCollectionNode.h"
#include "ChaosClothAsset/GetClothAssetNode.h"
#include "ChaosClothAsset/OutfitAssetTerminalNode.h"
#include "Dataflow/DataflowNodeColorsRegistry.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OutfitAssetDataflowNodesModule"

namespace UE::Chaos::ClothAsset
{
	namespace Private
	{
		static const FLinearColor OutfitAssetNodeHeaderColor = FColor(162, 108, 99);
		static const FLinearColor OutfitAssetNodeBodyColor = FColor(18, 12, 11, 127);

		static void RegisterDataflowNodes()
		{
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Outfit", OutfitAssetNodeHeaderColor, OutfitAssetNodeBodyColor);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosClothAssetToOutfitCollectionNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosGetClothAssetNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosOutfitAssetTerminalNode);
PRAGMA_DISABLE_DEPRECATION_WARNINGS
			// Move any deprecated node registrations under here
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}
	}  // namespace Private

	class FOutfitAssetDataflowNodesModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			Private::RegisterDataflowNodes();
		}

		virtual void ShutdownModule() override
		{
		}
	};
}  // namespace UE::Chaos::ClothAsset

IMPLEMENT_MODULE(UE::Chaos::ClothAsset::FOutfitAssetDataflowNodesModule, ChaosOutfitAssetDataflowNodes);

#undef LOCTEXT_NAMESPACE
