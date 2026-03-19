// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionEditorPipeline.h"

#include "MetaHumanCrowdEditorPipeline.generated.h"

UCLASS(EditInlineNew)
class UMetaHumanCrowdEditorPipeline : public UMetaHumanCollectionEditorPipeline
{
	GENERATED_BODY()

public:
	UMetaHumanCrowdEditorPipeline();

	void BuildCollection(const FBuildCollectionParams& Params, const FOnBuildComplete& OnComplete) const override;

	bool CanBuild() const override;

	bool TryUnpackInstanceAssets(
		TNotNull<UMetaHumanCharacterInstance*> Instance,
		FInstancedStruct& AssemblyOutput,
		TArray<FMetaHumanGeneratedAssetMetadata>& AssemblyAssetMetadata,
		const FString& TargetFolder) const override;

	TSubclassOf<AActor> GetEditorActorClass() const override;

	TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const override;

	/**
	 * Which LOD indices to keep in generated Face skeletal meshes.
	 * Only the specified LODs will remain after the build; all others are stripped.
	 * Also used for groom binding meshes (hair, eyebrows, eyelashes, etc.).
	 *
	 * @note If the array is empty, contains invalid LOD indices, or has more values
	 * than the number of LODs in the skeletal mesh, the mesh is left unchanged.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	TArray<int32> FaceLODsToKeep = { 4 };

	/**
	 * Which LOD indices to keep in generated Body and Outfit skeletal meshes.
	 * Only the specified LODs will remain after the build; all others are stripped.
	 *
	 * @note If the array is empty, contains invalid LOD indices, or has more values
	 * than the number of LODs in the skeletal mesh, the mesh is left unchanged.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	TArray<int32> BodyLODsToKeep = { 2 };

	/**
	 * Whether to remove bones that have no vertices weighted to them from generated skeletal meshes.
	 * Enabling this reduces skeleton complexity and improves runtime performance for crowd characters
	 * by eliminating unnecessary bone transforms.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	bool bRemoveUnusedBones = true;

	/**
	 * Whether to enable Nanite rendering on generated skeletal meshes.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	bool bGenerateNaniteMeshes = true;

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;
};
