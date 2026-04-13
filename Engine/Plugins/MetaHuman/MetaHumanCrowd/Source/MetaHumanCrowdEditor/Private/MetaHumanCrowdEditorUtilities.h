// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoHash.h"
#include "Misc/NotNull.h"
#include "UObject/NameTypes.h"

class UAnimSequence;
class UObject;
class UScriptStruct;
class USkeletalMesh;
class USkeleton;

namespace UE::MetaHuman::CrowdEditorUtilities
{
	/**
	 * Hashes state of a UObject via its Serialize path.
	 *
	 * The hash is stable across editor sessions.
	 */
	FIoHash HashUObject(TNotNull<const UObject*> Object);

	/**
	 * Hashes state of a USTRUCT instance via UStruct::SerializeItem.
	 *
	 * The hash is stable across editor sessions.
	 */
	FIoHash HashUStruct(TNotNull<const UScriptStruct*> Struct, TNotNull<const void*> StructData);

	/**
	 * Enables Nanite on a mesh, changing any settings necessary to ensure it will render correctly.
	 */
	void SafeEnableNanite(TNotNull<USkeletalMesh*> Mesh);

	/** Remove unskinned bones to reduce animation cost */
	void RemoveUnusedBones(TNotNull<USkeletalMesh*> Mesh);

	/** Set bOptimizeForInstancing on all LODs so the mesh works efficiently with ISMKs */
	void SetOptimizeForInstancing(TNotNull<USkeletalMesh*> Mesh);

	/**
	 * Rebind a skeletal mesh to a different skeleton. For each LOD, skin weights on bones that do not
	 * exist in the new skeleton are redistributed to the nearest surviving ancestor bone. The mesh's
	 * reference skeleton is then rebuilt to match the new skeleton and the skeleton pointer is updated.
	 *
	 * @param Mesh			The skeletal mesh to rebind.
	 * @param NewSkeleton	The target skeleton. Must share at least one bone with the mesh.
	 * @return true if the rebind succeeded, false otherwise.
	 */
	bool TryRebindToSkeleton(TNotNull<USkeletalMesh*> Mesh, TNotNull<USkeleton*> NewSkeleton);

	/**
	 * Bake a source animation through a target mesh's post-process ABP, producing a UAnimSequence
	 * with standard bone transforms evaluated per-frame.
	 *
	 * Per-frame evaluation drives the source animation through the mesh's post-process ABP
	 * (e.g. RigLogic or control rig) to produce final bone transforms. Meshes without a
	 * post-process ABP are baked as-is (bone transforms only).
	 *
	 * @param SourceAnim		The animation to evaluate (float curves drive the ABP, bone tracks body).
	 * @param TargetMesh		The mesh whose skeleton and optional post-process ABP drive the bake.
	 * @param AnimAssetName		Asset name for the new UAnimSequence.
	 * @param Outer				Outer object for the new UAnimSequence.
	 * @return					The baked UAnimSequence, or nullptr on failure.
	 */
	UAnimSequence* BakeAnimation(
		TNotNull<UAnimSequence*> SourceAnim,
		TNotNull<USkeletalMesh*> TargetMesh,
		const FString& AnimAssetName,
		UObject* Outer);

	/**
	 * Merge a baked face animation and/or a raw body animation into a single UAnimSequence on
	 * TargetSkeleton. Face bone tracks (filtered to FaceRootBoneName and its children when set) take
	 * priority over body bone tracks for any shared bones.
	 *
	 * Cases handled:
	 *   FaceAnim + BodyAnim  -> face bone tracks + body bone tracks
	 *   FaceAnim only        -> face bone tracks only; body bone tracks omitted
	 *   BodyAnim only        -> body bone tracks only; face bone tracks omitted
	 *
	 * @param FaceAnim			Optional pre-baked face animation (from BakeAnimation).
	 * @param BodyAnim			Optional raw body animation.
	 * @param TargetSkeleton	The merged skeleton covering all bones.
	 * @param AnimAssetName		Name of the output UAnimSequence asset.
	 * @param Outer				Outer object for the new UAnimSequence.
	 * @param FaceRootBoneName	If set, only face tracks from this bone and its children are used.
	 * @return					The merged UAnimSequence, or nullptr on failure.
	 */
	UAnimSequence* MergeAnimations(
		UAnimSequence* FaceAnim,
		UAnimSequence* BodyAnim,
		TNotNull<USkeleton*> TargetSkeleton,
		const FString& AnimAssetName,
		UObject* Outer,
		FName FaceRootBoneName = NAME_None);
};
