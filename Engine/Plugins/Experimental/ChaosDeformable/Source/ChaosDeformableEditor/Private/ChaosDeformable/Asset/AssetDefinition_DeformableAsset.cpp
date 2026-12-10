// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/Asset/AssetDefinition_DeformableAsset.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "Dataflow/AssetDefinition_DataflowAsset.h"
#include "Dataflow/DataflowEditor.h"
#include "Dataflow/DataflowEditorModule.h"
#include "Dataflow/DataflowEditorToolkit.h"
#include "Dataflow/DataflowSimulationScene.h"
#include "Math/Color.h"
#include "ThumbnailRendering/SceneThumbnailInfo.h"
#include "Toolkits/SimpleAssetEditor.h"


#define LOCTEXT_NAMESPACE "AssetActions_DeformableAsset"


namespace UE::ChaosDeformable::DeformableAsset
{
	struct FColorScheme
	{
		static inline const FLinearColor Asset = FColor(180, 120, 110);
		static inline const FLinearColor NodeHeader = FColor(180, 120, 110);
		static inline const FLinearColor NodeBody = FColor(18, 12, 11, 127);
	};
}

FText UAssetDefinition_DeformableAsset::GetAssetDisplayName() const
{
	return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_DeformableAsset", "DeformableAsset");
}

TSoftClassPtr<UObject> UAssetDefinition_DeformableAsset::GetAssetClass() const
{
	return UDeformableAsset::StaticClass();
}

FLinearColor UAssetDefinition_DeformableAsset::GetAssetColor() const
{
	return UE::ChaosDeformable::DeformableAsset::FColorScheme::Asset;
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_DeformableAsset::GetAssetCategories() const
{
	static const auto Categories = { EAssetCategoryPaths::Physics };
	return Categories;
}

UThumbnailInfo* UAssetDefinition_DeformableAsset::LoadThumbnailInfo(const FAssetData& InAsset) const
{
	return UE::Editor::FindOrCreateThumbnailInfo(InAsset.GetAsset(), USceneThumbnailInfo::StaticClass());
}

EAssetCommandResult UAssetDefinition_DeformableAsset::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	TArray<UDeformableAsset*> DeformableObjects = OpenArgs.LoadObjects<UDeformableAsset>();

	// For now the deformable editor only works on one asset at a time
	ensure(DeformableObjects.Num() == 0 || DeformableObjects.Num() == 1);
	if (DeformableObjects.Num() == 1)
	{
		// Validate the asset
		if (UDeformableAsset* const DeformableAsset = Cast<UDeformableAsset>(DeformableObjects[0]))
		{
			if (!FDataflowEditorToolkit::HasDataflowAsset(DeformableAsset))
			{
				if (UDataflow* const NewDataflowAsset = Cast<UDataflow>(UE::DataflowAssetDefinitionHelpers::NewOrOpenDataflowAsset(DeformableAsset)))
				{
					DeformableAsset->SetDataflow(NewDataflowAsset);
				}
			}

			if (FDataflowEditorToolkit::HasDataflowAsset(DeformableAsset))
			{
				UAssetEditorSubsystem* const AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
				UDataflowEditor* const AssetEditor = NewObject<UDataflowEditor>(AssetEditorSubsystem, NAME_None, RF_Transient);

				if (UDataflowSimulationSettings* SimulationSettings = NewObject<UDataflowSimulationSettings>())
				{
					SimulationSettings->bIsSimulationPlayingByDefault = false;
					SimulationSettings->bIsAsyncCachingSupported = true;
					SimulationSettings->bIsAsyncCachingEnabledByDefault = true;
					SimulationSettings->bIsStopCacheOnNonFiniteSupported = true;
					// Geometry cache generation is authored via the Geometry Cache Terminal dataflow node, not the preview-scene panel.
					SimulationSettings->bIsGeometryCacheOutputSupported = false;
#if DO_USD_CACHING
					SimulationSettings->bIsRestartSimulationSupported = true;
#else
					SimulationSettings->bIsRestartSimulationSupported = false;
#endif // DO_USD_CACHING
					AssetEditor->AddEditorSettings(SimulationSettings);
				}

				AssetEditor->RegisterToolCategories({"General", "Cloth"});

				const TSubclassOf<AActor> ActorClass = StaticLoadClass(AActor::StaticClass(), nullptr,
					TEXT("/ChaosDeformable/BP_DeformablePreview.BP_DeformablePreview_C"), nullptr, LOAD_None, nullptr);
				AssetEditor->Initialize({ DeformableAsset }, ActorClass);
				
				return EAssetCommandResult::Handled;
			}

			FSimpleAssetEditor::CreateEditor(EToolkitMode::Standalone, OpenArgs.ToolkitHost, DeformableAsset );
			return EAssetCommandResult::Handled;
		}
	}
	return EAssetCommandResult::Unhandled;
}


#undef LOCTEXT_NAMESPACE
