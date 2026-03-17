// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdHeadEditorPipeline.h"

#include "Item/MetaHumanCrowdHeadPipeline.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterGeneratedAssets.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanCrowdEditorUtilities.h"
#include "MetaHumanWardrobeItem.h"

#include "Engine/SkeletalMesh.h"
#include "SkeletalMeshTypes.h"

UMetaHumanCrowdHeadEditorPipeline::UMetaHumanCrowdHeadEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
	Specification->BuildInputStruct = FMetaHumanCrowdHeadBuildInput::StaticStruct();
}

void UMetaHumanCrowdHeadEditorPipeline::BuildItem(const FBuildItemParams& Params, const FOnBuildComplete& OnComplete) const
{
	UObject* LoadedAsset = Params.WardrobeItem->PrincipalAsset.LoadSynchronous();
	if (!LoadedAsset)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd head pipeline failed to load head mesh {Mesh} during build", Params.WardrobeItem->PrincipalAsset.ToString());
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(LoadedAsset);
	USkeletalMesh* SourceMesh = Cast<USkeletalMesh>(LoadedAsset);
	if (!Character && !SourceMesh)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Principal asset {Asset} is not compatible with the Crowd Head Pipeline", Params.WardrobeItem->PrincipalAsset.ToString());
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const FMetaHumanCharacterGeneratedAssetOptions Options
	{
		.bGenerateBodyMesh = false,
		.bGenerateMergedHeadAndBodyMesh = false,
		.bGenerateBodyMeasurements = false
	};

	UMetaHumanCharacterEditorSubsystem* MetaHumanCharacterEditorSubsystem = UMetaHumanCharacterEditorSubsystem::Get();
	FMetaHumanCharacterGeneratedAssets GeneratedAssets;
	if (Character && 
		(!MetaHumanCharacterEditorSubsystem->TryGenerateCharacterAssets(Character, Params.OuterForGeneratedObjects, Options, GeneratedAssets)
		|| !GeneratedAssets.FaceMesh))
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd head pipeline failed to generate assets from Character {Character}", Params.WardrobeItem->PrincipalAsset.ToString());
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	if (GeneratedAssets.FaceMesh)
	{
		FScopedSkeletalMeshPostEditChange ScopedSkeletalMeshPostEditChange(GeneratedAssets.FaceMesh);

		FMetaHumanCharacterEditorBuild::StripLODsFromMesh(GeneratedAssets.FaceMesh, { 4 });
		UE::MetaHuman::CrowdEditorUtilities::RemoveUnusedBones(GeneratedAssets.FaceMesh);

		if (const FMetaHumanCrowdHeadBuildInput* BuildInput = Params.BuildInput.GetPtr<FMetaHumanCrowdHeadBuildInput>())
		{
			if (BuildInput->bGenerateNaniteMeshes)
			{
				UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(GeneratedAssets.FaceMesh);
			}
		}
	}

	USkeletalMesh* HeadMesh = SourceMesh ? SourceMesh : static_cast<USkeletalMesh*>(GeneratedAssets.FaceMesh);
	// The above logic should guarantee this
	check(HeadMesh);

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& HeadBuiltData = BuiltDataResult.ItemBuiltData.Edit().Add(Params.ItemPath);
	FMetaHumanCrowdHeadBuildOutput& HeadBuildOutput = HeadBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdHeadBuildOutput>();

	HeadBuildOutput.HeadMesh = HeadMesh;

	OnComplete.ExecuteIfBound(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdHeadEditorPipeline::GetSpecification() const
{
	return Specification;
}
