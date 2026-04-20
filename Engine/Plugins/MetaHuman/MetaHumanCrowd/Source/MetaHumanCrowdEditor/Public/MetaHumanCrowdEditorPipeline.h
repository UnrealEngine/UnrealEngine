// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCollectionEditorPipeline.h"

#include "MetaHumanCrowdEditorPipeline.generated.h"

class USkeleton;
class UMetaHumanCrowdAnimationConfig;
class UDataflow;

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
	 * Whether to enable Nanite rendering on generated skeletal meshes.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	bool bGenerateNaniteMeshes = true;

	/** Whether to remove hidden body geometry according to the hidden face maps of the clothing items */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	bool bApplyHiddenFaceMaps = true;

	/** The dataflow asset used to resize outfits to fit different body proportions */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	TObjectPtr<UDataflow> OutfitResizeDataflowAsset;

	/**
	 * The skeleton to bind all meshes to.
	 *
	 * The Instanced Skinned Mesh Component requires meshes to use the same skeleton as the animation 
	 * playing on them.
	 *
	 * This skeleton should be in the project or a project plugin, because some unrelated actions, such
	 * as importing a new animation, can modify the skeleton and it's good practise to avoid modifying
 	 * assets provided with the engine.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	TObjectPtr<USkeleton> TargetSkeleton;

	/**
	 * Animation configuration asset defining which animations to bake and merge for this crowd collection.
	 * Each entry specifies a face animation (baked through the character's RigLogic post-process ABP)
	 * and/or a body animation, which are merged into a single sequence on the shared TargetSkeleton.
	 * If not set, no animation baking is performed during BuildCollection.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	TObjectPtr<UMetaHumanCrowdAnimationConfig> AnimationConfig;


private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;
};
