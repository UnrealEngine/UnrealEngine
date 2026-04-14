// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_ClothAsset.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothEditor.h"
#include "ChaosClothAsset/ColorScheme.h"
#include "Dataflow/DataflowObject.h"
#include "Misc/MessageDialog.h"
#include "Misc/FileHelper.h"
#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "FileHelpers.h"
#include "ThumbnailRendering/SceneThumbnailInfo.h"
#include "Misc/WarnIfAssetsLoadedInScope.h"
#include "Dialog/SMessageDialog.h"
#include "ChaosClothAsset/TerminalNode.h"
#include "Dataflow/DataflowEditor.h"
#include "Dataflow/DataflowSNode.h"
#include "Dataflow/DataflowSimulationScene.h"
#include "Dataflow/DataflowEditorToolkit.h"
#include "Toolkits/SimpleAssetEditor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_ClothAsset)

#define LOCTEXT_NAMESPACE "AssetDefinition_ClothAsset"

namespace UE::Chaos::ClothAsset::Private
{
	static bool bUseClothPanelEditorByDefault = false;
	static FAutoConsoleVariableRef CVarUseClothPanelEditorByDefault(
		TEXT("p.ChaosCloth.UseClothPanelEditorByDefault"),
		bUseClothPanelEditorByDefault,
		TEXT("Enable the use of the Cloth Panel Editor instead of the unified Dataflow one for editing cloth assets."));
}

FText UAssetDefinition_ClothAsset::GetAssetDisplayName() const
{
	return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_ClothAsset", "ClothAsset");
}

TSoftClassPtr<UObject> UAssetDefinition_ClothAsset::GetAssetClass() const
{
	return UChaosClothAsset::StaticClass();
}

FLinearColor UAssetDefinition_ClothAsset::GetAssetColor() const
{
	return UE::Chaos::ClothAsset::FColorScheme::Asset;
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_ClothAsset::GetAssetCategories() const
{
	static const TArray<FAssetCategoryPath> Categories = 
		{
			FAssetCategoryPath(EAssetCategoryPaths::Physics, LOCTEXT("AssetDefinition_ClothAssetSubMenu", "Chaos Cloth"), ECategoryMenuType::Section)
		};
	return Categories;
}

UThumbnailInfo* UAssetDefinition_ClothAsset::LoadThumbnailInfo(const FAssetData& InAsset) const
{
	return UE::Editor::FindOrCreateThumbnailInfo(InAsset.GetAsset(), USceneThumbnailInfo::StaticClass());
}

EAssetCommandResult UAssetDefinition_ClothAsset::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	TArray<UChaosClothAsset*> ClothObjects = OpenArgs.LoadObjects<UChaosClothAsset>();

	// For now the cloth editor only works on one asset at a time
	ensure(ClothObjects.Num() == 0 || ClothObjects.Num() == 1);
	if (ClothObjects.Num() > 0)
	{
		if (ClothObjects[0])
		{
			bool bSuccess = false;
			if (UAssetDefinition_ClothAsset::UseClothPanelEditorByDefault())
			{
				bSuccess = UAssetDefinition_ClothAsset::LaunchClothPanelAssetEditor(ClothObjects[0]);
			}
			else
			{
				bSuccess = UAssetDefinition_ClothAsset::LaunchClothDataflowAssetEditor(ClothObjects[0]);
			}
			if (!bSuccess)
			{
				// fallback to basic property panel editor
				FSimpleAssetEditor::CreateEditor(EToolkitMode::Standalone, OpenArgs.ToolkitHost, ClothObjects[0]);
			}

			return EAssetCommandResult::Handled;
		}
	}
	return EAssetCommandResult::Unhandled;
}

bool UAssetDefinition_ClothAsset::UseClothPanelEditorByDefault()
{
	return UE::Chaos::ClothAsset::Private::bUseClothPanelEditorByDefault;
}

bool UAssetDefinition_ClothAsset::LaunchClothPanelAssetEditor(UChaosClothAsset* InClothAsset)
{
	if (InClothAsset == nullptr)
	{
		return false;
	};
	if (UAssetEditorSubsystem* const AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
	{
		if (UChaosClothAssetEditor* const AssetEditor = NewObject<UChaosClothAssetEditor>(AssetEditorSubsystem, NAME_None, RF_Transient))
		{
			AssetEditor->Initialize({ InClothAsset });
			return true;
		}
	}
	return false;
}

bool UAssetDefinition_ClothAsset::LaunchClothDataflowAssetEditor(UChaosClothAsset* InClothAsset)
{
	if (InClothAsset == nullptr)
	{
		return false;
	};
	// Check if the cloth asset has a Dataflow asset
	if (InClothAsset->GetDataflow())
	{
		if (UAssetEditorSubsystem* const AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
		{
			if (UDataflowEditor* const AssetEditor = NewObject<UDataflowEditor>(AssetEditorSubsystem, NAME_None, RF_Transient))
			{
				if (UDataflowSimulationSettings* SimulationSettings = NewObject<UDataflowSimulationSettings>())
				{
					SimulationSettings->bIsSimulationPlayingByDefault = true;
					SimulationSettings->bIsAsyncCachingSupported = false;
					SimulationSettings->bIsAsyncCachingEnabledByDefault = false;
					AssetEditor->AddEditorSettings(SimulationSettings);
				}

				if (UDataflowEvaluationSettings* EvaluationSettings = NewObject<UDataflowEvaluationSettings>())
				{
					EvaluationSettings->bAllowEvaluationInPIE = true;
					AssetEditor->AddEditorSettings(EvaluationSettings);
				}

				const TSubclassOf<AActor> ActorClass = StaticLoadClass(AActor::StaticClass(), nullptr,
					TEXT("/ChaosClothAssetEditor/BP_ClothPreview.BP_ClothPreview_C"), nullptr, LOAD_None, nullptr);
				AssetEditor->RegisterToolCategories({ "General", "Cloth" });
				AssetEditor->Initialize({ InClothAsset }, ActorClass);

				return true;
			}
		}
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
