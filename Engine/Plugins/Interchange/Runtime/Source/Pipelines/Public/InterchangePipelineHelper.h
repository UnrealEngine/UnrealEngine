// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InterchangePipelineBase.h"

class UInterchangeAnimSequenceFactoryNode;
class UInterchangeBaseNode;
class UInterchangeBaseNodeContainer;
class UInterchangeFactoryBaseNode;
class UInterchangePipelineMeshesUtilities;
class UInterchangeSceneNode;
class UInterchangeSourceNode;

namespace UE::Interchange::PipelineHelper
{
	// Synthesized skeletal-animation-track uid prefixes shared by the animation and level pipelines.
	// Real (translator-authored) animation tracks carry none of these; each prefix below marks a synthesized clip.
	// Single source of truth so the two pipelines' exclusion/classification logic can never drift.

	// Multi-frame clip converted from a rigid (transform-only) node animation. Real motion; asset-import only.
	inline const FString ConvertedFromRigidAnimationPrefixIdentifier = TEXT("\\SkeletalAnimation\\ConvertedFromRigidAnimation\\");
	// Single-frame clip baking a mesh instance's non-zero morph-target curve weights. A static pose, not motion.
	inline const FString MorphPoseAnimationPrefixIdentifier = TEXT("\\SkeletalAnimation\\MorphPose\\");
	// Single-frame clip baking a skeletal-mesh instance's scene (node-default) pose when its bind pose differs from rest.
	inline const FString ScenePoseAnimationPrefixIdentifier = TEXT("\\SkeletalAnimation\\ScenePose\\");

	/**
	 * Finds the AnimSequence factory node that AnimationTrackNodeUid produced for the skeleton MeshFactoryNode was built
	 * against, or null when the track produced none for it.
	 *
	 * Do not compose this uid by hand. With BakeMeshes on, one skeleton can be imported several times, and a single
	 * animation track then yields one AnimSequence factory node per skeleton occurrence - each built against a different
	 * USkeleton. Only the first occurrence is named TEXT("\\AnimSequence") + AnimationTrackNodeUid; the rest carry a
	 * "\Skeleton\" suffix. Composing the uid therefore silently hands every actor the first occurrence's asset, which
	 * for all but the first is an animation authored against another skeleton.
	 */
	INTERCHANGEPIPELINES_API UInterchangeAnimSequenceFactoryNode* FindAnimSequenceFactoryNodeForMesh(const UInterchangeBaseNodeContainer& NodeContainer, const FString& AnimationTrackNodeUid, const UInterchangeFactoryBaseNode* MeshFactoryNode);

	/**
	 * Decides which animation a skeletal mesh placed by a scene node should play, applying the precedence
	 * morph pose -> real animation -> scene pose -> nothing.
	 *
	 * Shared by every pipeline that assigns animations, so the precedence cannot drift between them. Only the write
	 * differs: the level pipeline puts the result on an actor factory node, the scene graph pipeline on a mesh entity
	 * component factory node.
	 *
	 * Default-constructed means "no assignment available", which is what a pipeline whose assign option is off should
	 * hold: Resolve is total and then simply returns what the scene node already carried.
	 */
	struct FAnimationAssignmentResolver
	{
		FAnimationAssignmentResolver() = default;

		/**
		 * Indexes every animation track in the container. Which indexes come out non-empty follows from the import
		 * context, because the animation pipeline only synthesizes some of the track kinds in each: a scene import has
		 * no rigid-converted track, so RigidAnimatedSceneNodeToTrackUid stays empty there without the caller saying so.
		 */
		INTERCHANGEPIPELINES_API explicit FAnimationAssignmentResolver(const UInterchangeBaseNodeContainer& InNodeContainer);

		/**
		 * Returns the translated animation-track uid the mesh should play, empty for none.
		 *
		 * bOutAssigned, when asked for, is true only where the result replaced what SceneNode carried. That is what a
		 * caller needs to tell an animation it chose from one the translator bound itself, before stamping anything of
		 * its own onto it.
		 */
		INTERCHANGEPIPELINES_API FString Resolve(const UInterchangeSceneNode& SceneNode, const UInterchangeBaseNode& TranslatedAssetNode, bool* bOutAssigned = nullptr) const;

	private:
		const UInterchangeBaseNodeContainer* NodeContainer = nullptr;

		/** Skeleton root joint uid -> lexically-first translator-authored animation track targeting it. */
		TMap<FString, FString> SkeletonToFirstAnimationTrackUid;

		/** Skeleton root joint uid -> its synthesized scene-pose clip, the fallback when no real animation targets it. */
		TMap<FString, FString> SkeletonToScenePoseTrackUid;

		/**
		 * Animated scene node uid -> rigid-converted animation track uid, for meshes promoted to skeletal by
		 * bConvertStaticsWithAnimatedTransformToSkeletals. Those carry no skeleton dependency to key the map above
		 * with, so they are matched on the animation instead.
		 */
		TMap<FString, FString> RigidAnimatedSceneNodeToTrackUid;
	};

	void ShowModalDialog(TSharedRef<SInterchangeBaseConflictWidget> ConflictWidget, const FText& Title, const FVector2D& WindowSize);

	// Fills in the FactoryNode's SubPath custom attribute with the SourceNode's sub path prefixes and suffixes
	INTERCHANGEPIPELINES_API bool FillSubPathFromSourceNode(UInterchangeFactoryBaseNode* FactoryNode, const UInterchangeSourceNode* SourceNode);

	/** Returns the mesh instances of each type, or the mesh geometries when the source has no instance of that type. */
	void GetTranslatedMeshUids(const UInterchangePipelineMeshesUtilities* PipelineMeshesUtilities, TArray<FString>& OutSkeletalMeshUids, TArray<FString>& OutStaticMeshUids, TArray<FString>& OutGeometryCacheUids);

	bool HasTranslatedAnimations(const UInterchangeBaseNodeContainer* BaseNodeContainer);
}
