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
		TNotNull<UMetaHumanInstance*> Instance,
		FInstancedStruct& AssemblyOutput,
		TArray<FMetaHumanGeneratedAssetMetadata>& AssemblyAssetMetadata,
		const FString& TargetFolder) const override;

	TSubclassOf<AActor> GetEditorActorClass() const override;

	TNotNull<const UMetaHumanCharacterEditorPipelineSpecification*> GetSpecification() const override;

	EMetaHumanWardrobeItemCompatibility TestWardrobeItemCompatibilityWithSlot(FName SlotName, TNotNull<const UMetaHumanWardrobeItem*> WardrobeItem) const override;

	bool TryCreateItemForImport(
		TNotNull<UMetaHumanCollection*> Collection,
		FName SlotName,
		TNotNull<const UMetaHumanWardrobeItem*> SourceWardrobeItem,
		FMetaHumanCharacterPaletteItem& OutItem) override;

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

	UPROPERTY(EditAnywhere, Category = "Crowd")
	bool bEnableNaniteOnInstancedMeshes = true;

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
	 * Each entry produces one merged UAnimSequence per head character, on the shared TargetSkeleton.
	 * Two input modes are supported: a face + body pair that gets merged here (face curves are baked
	 * through the head mesh post-process ABP, then merged with body bone tracks), or a pre-merged
	 * sequence that is duplicated and rebound to TargetSkeleton.
	 * If not set, no animation baking is performed during BuildCollection.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	TObjectPtr<UMetaHumanCrowdAnimationConfig> AnimationConfig;

	/**
	 * Bones that should remain in the reference skeleton of body, outfit, and groom meshes
	 * even when no geometry is weighted to them. Keeps the bone hierarchy consistent across
	 * every variant the pipeline produces (instanced and actor) so ISKM playback (which
	 * skips runtime retargeting) lines up with ABP playback.
	 */
	UPROPERTY(EditAnywhere, Category = "Crowd")
	TArray<FName> BodyForceKeepBones = { TEXT("neck_01"), TEXT("neck_02"), TEXT("head") };


private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorPipelineSpecification> Specification;
};
