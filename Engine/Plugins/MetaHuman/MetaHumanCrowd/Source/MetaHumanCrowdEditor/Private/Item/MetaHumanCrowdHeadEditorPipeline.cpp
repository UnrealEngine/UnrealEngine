// Copyright Epic Games, Inc. All Rights Reserved.

#include "Item/MetaHumanCrowdHeadEditorPipeline.h"

#include "Item/MetaHumanCrowdHeadPipeline.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterGeneratedAssets.h"
#include "MetaHumanCrowdEditorLog.h"
#include "MetaHumanWardrobeItem.h"

#include "Engine/SkeletalMesh.h"

UMetaHumanCrowdHeadEditorPipeline::UMetaHumanCrowdHeadEditorPipeline()
{
	Specification = CreateDefaultSubobject<UMetaHumanCharacterEditorPipelineSpecification>("Specification");
}

void UMetaHumanCrowdHeadEditorPipeline::BuildItem(
	const FMetaHumanPaletteItemPath& ItemPath,
	TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem,
	const FInstancedStruct& BuildInpmut,
	TArrayView<const FMetaHumanPinnedSlotSelection> SortedPinnedSlotSelections,
	TArrayView<const FMetaHumanPaletteItemPath> SortedItemsToExclude,
	FMetaHumanPaletteBuildCacheEntry& BuildCache,
	EMetaHumanCharacterPaletteBuildQuality Quality,
	ITargetPlatform* TargetPlatform,
	TNotNull<UObject*> OuterForGeneratedObjects,
	const FOnBuildComplete& OnComplete) const
{
	UObject* LoadedAsset = WardrobeItem->PrincipalAsset.LoadSynchronous();
	if (!LoadedAsset)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd head pipeline failed to load head mesh {Mesh} during build", WardrobeItem->PrincipalAsset.ToString());
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	const UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(LoadedAsset);
	USkeletalMesh* SourceMesh = Cast<USkeletalMesh>(LoadedAsset);
	if (!Character && !SourceMesh)
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Principal asset {Asset} is not compatible with the Crowd Head Pipeline", WardrobeItem->PrincipalAsset.ToString());
		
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
		(!MetaHumanCharacterEditorSubsystem->TryGenerateCharacterAssets(Character, OuterForGeneratedObjects, Options, GeneratedAssets)
		|| !GeneratedAssets.FaceMesh))
	{
		UE_LOGFMT(LogMetaHumanCrowdEditor, Error, "Crowd head pipeline failed to generate assets from Character {Character}", WardrobeItem->PrincipalAsset.ToString());
		
		OnComplete.ExecuteIfBound(FMetaHumanPaletteBuiltData());
		return;
	}

	if (GeneratedAssets.FaceMesh)
	{
		FMetaHumanCharacterEditorBuild::StripLODsFromMesh(GeneratedAssets.FaceMesh, { 0 });
	}

	USkeletalMesh* HeadMesh = SourceMesh ? SourceMesh : static_cast<USkeletalMesh*>(GeneratedAssets.FaceMesh);
	// The above logic should guarantee this
	check(HeadMesh);

	FMetaHumanPaletteBuiltData BuiltDataResult;
	FMetaHumanPipelineBuiltData& HeadBuiltData = BuiltDataResult.ItemBuiltData.Add(ItemPath);
	FMetaHumanCrowdHeadBuildOutput& HeadBuildOutput = HeadBuiltData.BuildOutput.InitializeAs<FMetaHumanCrowdHeadBuildOutput>();

	HeadBuildOutput.HeadMesh = HeadMesh;

	OnComplete.ExecuteIfBound(MoveTemp(BuiltDataResult));
}

TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> UMetaHumanCrowdHeadEditorPipeline::GetSpecification() const
{
	return Specification;
}
