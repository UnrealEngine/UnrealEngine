// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVImporter_MockTree.h"
#include "ProceduralVegetationEditorModule.h"
#include "ProceduralVegetationPreset.h"

#include "PVMockTree.h"
#include "PVImportHelpers.h"

#include "UObject/Package.h"
#include "Misc/PackageName.h"
#include "Helpers/PVUtilities.h"
#include "AssetRegistry/IAssetRegistry.h"

namespace PV::Import::MockTree::Internal
{
	static FAutoConsoleCommand ImportMockTreeCMD(
		TEXT("PVE.Import.MockTree"),
		TEXT("PVE.Import.MockTree {OUTPUT_PATH}"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) {
			if (Args.Num() != 1)
			{
				UE_LOG(LogProceduralVegetationEditor, Error, TEXT("Invalid arguments"));
				return;
			}

			const bool Result = ImportMockTreeAsProceduralVegetation(Args[0]);
			if (Result != true)
			{
				UE_LOG(LogProceduralVegetationEditor, Error, TEXT("Import Failed"));
			}
			else
			{
				UE_LOG(LogProceduralVegetationEditor, Log, TEXT("Import Succeeded"));
			}
		}),
		ECVF_Default
	);
}

bool PV::Import::MockTree::ImportMockTreeAsProceduralVegetation(const FString& OutputPath)
{
	const FString ProceduralVegetationPresetPath = OutputPath;
	const FString PlantDescriptionDataAssetPath = FString::Printf(TEXT("%s_PlantDescription"), *OutputPath);

	if (!FPackageName::IsValidTextForLongPackageName(ProceduralVegetationPresetPath)
		|| !FPackageName::IsValidTextForLongPackageName(PlantDescriptionDataAssetPath))
	{
		return false;
	}

	if (Utilities::DoesConflictingPackageExist(ProceduralVegetationPresetPath, UProceduralVegetationPreset::StaticClass())
		|| Utilities::DoesConflictingPackageExist(PlantDescriptionDataAssetPath, UPVPlantDescriptionDataAsset::StaticClass()))
	{
		return false;
	}

	TSharedRef<FPVBranchHierarchyDescription> BranchHierarchy = PV::MockTree::CreateBranchHierarchyDescription();

	UPackage* PlantDescriptionDataAssetPackage = CreatePackage(*PlantDescriptionDataAssetPath);
	PlantDescriptionDataAssetPackage->FullyLoad();
	TObjectPtr<UPVPlantDescriptionDataAsset> PlantDescriptionDataAsset = Cast<UPVPlantDescriptionDataAsset>(PlantDescriptionDataAssetPackage->FindAssetInPackage());
	if (PlantDescriptionDataAsset)
	{
		PlantDescriptionDataAsset->SetExternalPackage(nullptr);
		PlantDescriptionDataAsset->MarkAsGarbage();
	}

	PlantDescriptionDataAsset = NewObject<UPVPlantDescriptionDataAsset>(PlantDescriptionDataAssetPackage, FPackageName::GetShortFName(PlantDescriptionDataAssetPath), RF_Standalone | RF_Public);

	PlantDescriptionDataAsset->Modify();
	PlantDescriptionDataAsset->PlantDescription.BranchHierarchies.Add(MoveTemp(*BranchHierarchy));
	PlantDescriptionDataAsset->PlantDescription.Foliage = {};
	PlantDescriptionDataAsset->PostEditChange();

	UPackage* ProceduralVegetationPresetPackage = CreatePackage(*ProceduralVegetationPresetPath);
	ProceduralVegetationPresetPackage->FullyLoad();
	TObjectPtr<UProceduralVegetationPreset> ProceduralVegetationPreset = Cast<UProceduralVegetationPreset>(ProceduralVegetationPresetPackage->FindAssetInPackage());
	if (ProceduralVegetationPreset)
	{
		ProceduralVegetationPreset->SetExternalPackage(nullptr);
		ProceduralVegetationPreset->MarkAsGarbage();
	}

	ProceduralVegetationPreset = NewObject<UProceduralVegetationPreset>(ProceduralVegetationPresetPackage, FPackageName::GetShortFName(ProceduralVegetationPresetPath), RF_Standalone | RF_Public);

	Helper::GenerateProceduralVegetationPresetFromPlantDescription(PlantDescriptionDataAsset->PlantDescription, ProceduralVegetationPreset);

	IAssetRegistry::Get()->AssetCreated(PlantDescriptionDataAsset);
	IAssetRegistry::Get()->AssetCreated(ProceduralVegetationPreset);

	return true;
}

