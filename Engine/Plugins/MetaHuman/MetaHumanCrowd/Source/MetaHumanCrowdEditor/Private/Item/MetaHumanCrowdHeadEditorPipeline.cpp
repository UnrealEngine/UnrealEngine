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

UE::Tasks::TTask<FMetaHumanPaletteBuiltData> UMetaHumanCrowdHeadEditorPipeline::BuildItem(const FBuildItemParams& Params) const
{
	UObject* LoadedAsset = Params.WardrobeItem->PrincipalAsset.LoadSynchronous();
	if (!LoadedAsset)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd head pipeline failed to load head mesh {Mesh} during build", Params.WardrobeItem->PrincipalAsset.ToString());
		
		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	const UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(LoadedAsset);
	USkeletalMesh* SourceMesh = Cast<USkeletalMesh>(LoadedAsset);
	if (!Character && !SourceMesh)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Principal asset {Asset} is not compatible with the Crowd Head Pipeline", Params.WardrobeItem->PrincipalAsset.ToString());
		
		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}


	const FMetaHumanCrowdHeadBuildInput& BuildInput = Params.BuildInput.Get<FMetaHumanCrowdHeadBuildInput>();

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

		return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>();
	}

	if (GeneratedAssets.FaceMesh)
	{
		if (BuildInput.bGenerateNaniteMeshes)
		{
			UE::MetaHuman::CrowdEditorUtilities::SafeEnableNanite(GeneratedAssets.FaceMesh);
		}
	}

	USkeletalMesh* HeadMesh = SourceMesh ? SourceMesh : static_cast<USkeletalMesh*>(GeneratedAssets.FaceMesh);
	// The above logic should guarantee this
	check(HeadMesh);

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& HeadBuiltData = BuiltDataResult.ItemBuiltData.Edit().Add(Params.ItemPath);
	HeadBuiltData.DefaultUnpackSubfolder = FString::Format(TEXT("Heads/{0}"), { LoadedAsset->GetName() });

	FMetaHumanCrowdHeadBuildOutput& HeadBuildOutput = HeadBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdHeadBuildOutput>();

	HeadBuildOutput.HeadMesh = HeadMesh;
	HeadBuiltData.Metadata.Emplace(HeadMesh, HeadBuiltData.DefaultUnpackSubfolder, FString::Format(TEXT("SKM_{0}"), { LoadedAsset->GetName() }));

	return UE::Tasks::MakeCompletedTask<FMetaHumanPaletteBuiltData>(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdHeadEditorPipeline::GetSpecification() const
{
	return Specification;
}
