// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/ImportNode.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothDataflowTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Materials/Material.h"
#include "PhysicsEngine/PhysicsAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ImportNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetImportNode"

FChaosClothAssetImportNode::FChaosClothAssetImportNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&ClothAsset);
	RegisterOutputConnection(&Collection);
}

void FChaosClothAssetImportNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::ClothAsset;

	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		if (TObjectPtr<const UChaosClothAsset> InClothAsset = GetValue(Context, &ClothAsset))
		{
			bool bSetValue = true;
			// Copy the main cloth asset details to this dataflow's owner if any
			if (const UE::Dataflow::FEngineContext* EngineContext = Context.AsType<UE::Dataflow::FEngineContext>())
			{
				if (const UChaosClothAsset* const OwnerClothAsset = Cast<UChaosClothAsset>(EngineContext->Owner))
				{
					if (OwnerClothAsset == InClothAsset)
					{
						// Can't create a loop
						bSetValue = false;
						Context.Error(LOCTEXT("RecursiveAssetLoopDetails", "The source asset cannot be the same as the terminal asset."), this, Out);
					}
				}
			}

			if (bSetValue)
			{
				const TArray<TSharedRef<const FManagedArrayCollection>>& InClothCollections = InClothAsset->GetClothCollections();
				if (ImportLod >= 0 && InClothCollections.Num() > ImportLod)
				{
					// Whole copy so every facade (springs, selections, ...) comes across; a single LOD needs no index remapping
					SetValue(Context, *InClothCollections[ImportLod], &Collection);
					return;
				}
				Context.Warning(
					FText::Format(
						LOCTEXT("InvalidImportLodDetails", "No valid LOD {0} found for cloth asset {1}."),
						ImportLod,
						FText::FromString(InClothAsset->GetName()))
					, this, Out
				);
			}
		}

		// Nothing was imported, still output a valid empty cloth collection
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>();
		FCollectionClothFacade(ClothCollection).DefineSchema();
		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}

#undef LOCTEXT_NAMESPACE
