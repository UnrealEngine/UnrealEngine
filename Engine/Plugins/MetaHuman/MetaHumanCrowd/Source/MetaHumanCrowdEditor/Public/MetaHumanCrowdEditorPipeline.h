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

	/** Face LOD indices for actor meshes. Also used for actor groom binding meshes. */
	UPROPERTY(EditAnywhere, Category = "Actor Meshes")
	TArray<int32> ActorFaceLODs = { 2, 3 };

	/** Body/outfit LOD indices for actor meshes. */
	UPROPERTY(EditAnywhere, Category = "Actor Meshes")
	TArray<int32> ActorBodyLODs = { 1 };

	/** Face LOD indices for instanced meshes. Also used for instanced groom binding meshes. */
	UPROPERTY(EditAnywhere, Category = "Instanced Meshes")
	TArray<int32> InstancedFaceLODs = { 4, 6 };

	/** Body/outfit LOD indices for instanced meshes. */
	UPROPERTY(EditAnywhere, Category = "Instanced Meshes")
	TArray<int32> InstancedBodyLODs = { 2, 3 };

	/** Whether to include the teeth mesh section in instanced meshes. */
	UPROPERTY(EditAnywhere, Category = "Instanced Meshes")
	bool bKeepTeethInInstancedMeshes = false;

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
