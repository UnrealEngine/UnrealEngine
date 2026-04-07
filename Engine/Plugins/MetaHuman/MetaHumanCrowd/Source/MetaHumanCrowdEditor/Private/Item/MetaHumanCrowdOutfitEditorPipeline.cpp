// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdOutfitEditorPipeline.h"

#include "Item/MetaHumanCrowdOutfitPipeline.h"
#include "Item/MetaHumanOutfitPipeline.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanCrowdEditorUtilities.h"
#include "MetaHumanWardrobeItem.h"
#include "Subsystem/MetaHumanCharacterBuild.h"

#include "ChaosOutfitAsset/OutfitAsset.h"
#include "Dataflow/DataflowObject.h"
#include "Engine/SkeletalMesh.h"
#include "SkeletalMeshTypes.h"

namespace UE::MetaHuman::Private
{
	static const FName OutfitResize_TargetBodyPropertyName("TargetBody");
	static const FName OutfitResize_ResizableOutfitPropertyName("ResizableOutfit");
}

UMetaHumanCrowdOutfitEditorPipeline::UMetaHumanCrowdOutfitEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanCrowdOutfitBuildInput::StaticStruct();
}

UE::Tasks::TTask<FMetaHumanPaletteBuiltData> UMetaHumanCrowdOutfitEditorPipeline::BuildItem(const FBuildItemParams& Params) const
{
	const UMetaHumanCrowdOutfitPipeline* RuntimePipeline = Cast<UMetaHumanCrowdOutfitPipeline>(GetRuntimePipeline());
	if (!RuntimePipeline)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Runtime pipeline for item {ItemPath} must be a UMetaHumanCrowdOutfitPipeline", Params.ItemPath.ToDebugString());
		
		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	if (!Params.BuildInput.GetPtr<FMetaHumanCrowdOutfitBuildInput>())
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Build input not provided to Crowd Outfit pipeline during build");
		
		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	const UObject* LoadedAsset = Params.WardrobeItem->PrincipalAsset.LoadSynchronous();
	const UChaosOutfitAsset* OutfitAsset = Cast<UChaosOutfitAsset>(LoadedAsset);
	if (!OutfitAsset)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd Outfit pipeline failed to load Outfit {Outfit} during build", Params.WardrobeItem->PrincipalAsset.ToString());
		
		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	const FMetaHumanCrowdOutfitBuildInput& OutfitBuildInput = Params.BuildInput.Get<FMetaHumanCrowdOutfitBuildInput>();

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& OutfitBuiltData = BuiltDataResult.ItemBuiltData.Edit().Add(Params.ItemPath);
	OutfitBuiltData.DefaultUnpackSubfolder = FString::Format(TEXT("Outfits/{0}"), { LoadedAsset->GetName() });

	FMetaHumanCrowdOutfitBuildOutput& OutfitBuildOutput = OutfitBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdOutfitBuildOutput>();

	UChaosOutfitAsset* FittedOutfit = NewObject<UChaosOutfitAsset>();
	FittedOutfit->SetDataflow(OutfitResizeDataflowAsset);

	for (const TPair<FMetaHumanPaletteItemKey, FMetaHumanCrowdOutfitFitTarget>& Pair : OutfitBuildInput.FitTargets)
	{
		if (CompatibleBodies.Num() > 0 && !CompatibleBodies.Contains(Pair.Value.BodyCharacter))
		{
			// This body isn't supported by this outfit
			continue;
		}

		// Generate fitted Outfit Asset
		{
			FDataflowVariableOverrides& FittedOutfitVariableOverrides = FittedOutfit->GetDataflowInstance().GetVariableOverrides();

			FittedOutfitVariableOverrides.OverrideVariableObject(UE::MetaHuman::Private::OutfitResize_TargetBodyPropertyName, Pair.Value.MergedHeadAndBodyMesh);
			FittedOutfitVariableOverrides.OverrideVariableObject(UE::MetaHuman::Private::OutfitResize_ResizableOutfitPropertyName, OutfitAsset);

			FittedOutfitVariableOverrides.OverrideVariableBool("TransferSkinWeights", true);
			FittedOutfitVariableOverrides.OverrideVariableBool("GenerateLOD0Only", false);
			FittedOutfitVariableOverrides.OverrideVariableBool("StripSimMesh", true);

			FittedOutfit->GetDataflowInstance().UpdateOwnerAsset(true);
		}

		// Convert fitted Outfit to skeletal mesh
		//
		// This step could be skipped for Preview and the fitted Outfit could be used directly. 
		// It's required for Production, as Outfits can't be cooked.
		USkeletalMesh* OutfitMesh = NewObject<USkeletalMesh>(Params.OuterForGeneratedObjects);

		if (FittedOutfit->ExportToSkeletalMesh(*OutfitMesh))
		{
			OutfitMesh->SetSkeleton(Pair.Value.MergedHeadAndBodyMesh->GetSkeleton());

			{
				FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(OutfitMesh);

				FMetaHumanCharacterEditorBuild::StripLODsFromMesh(OutfitMesh, OutfitBuildInput.LODsToKeep);

				if (OutfitBuildInput.TargetSkeleton)
				{
					UE::MetaHuman::CrowdEditorUtilities::RebindToSkeleton(OutfitMesh, OutfitBuildInput.TargetSkeleton);
				}

				if (OutfitBuildInput.bGenerateNaniteMeshes)
				{
					UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(OutfitMesh);
				}

				UE::MetaHuman::CrowdEditorUtilities::SetOptimizeForInstancing(OutfitMesh);
			}

			OutfitBuildOutput.BodyToOutfitMeshMap.Add(Pair.Key, OutfitMesh);
			// Try to keep the asset name short by leaving the outfit name out of it, since the 
			// outfit name is already part of the folder path.
			OutfitBuiltData.Metadata.Emplace(OutfitMesh, OutfitBuiltData.DefaultUnpackSubfolder, FString::Format(TEXT("SKM_Outfit_{0}"), { Pair.Key.ToAssetNameString() }));
		}
	}

	// Generate Assembly Parameters
	if (RuntimePipeline->SourceOutfitItem)
	{
		if (const UMetaHumanOutfitPipeline* SourcePipeline = Cast<UMetaHumanOutfitPipeline>(RuntimePipeline->SourceOutfitItem->GetPipeline()))
		{
			const TArray<FSkeletalMaterial>& MaterialSections = OutfitAsset->GetMaterials();

			UE::MetaHuman::MaterialUtils::GenerateAssemblyParameters(
				SourcePipeline->OverrideMaterials,
				SourcePipeline->RuntimeMaterialParameters,
				MaterialSections.Num(),
				UE::MetaHuman::MaterialUtils::MakeFetchSlotNameDelegate(MaterialSections),
				UE::MetaHuman::MaterialUtils::MakeFetchSlotMaterialDelegate(MaterialSections),
				OutfitBuiltData.AssemblyParameters);
		}
	}

	return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdOutfitEditorPipeline::GetSpecification() const
{
	return Specification;
}
