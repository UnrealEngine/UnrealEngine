// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBase/DeformableSimulationModelBase.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ReferenceSkeleton.h"
#include "Templates/SharedPointer.h"

struct FManagedArrayCollection;
class FSkeletalMeshRenderData;
class UFleshAsset;

namespace UE::Chaos::Deformable::Private
{
	/** Flesh piece skeleton, with every collection transform mapped to a bone so the collection's bone indices stay valid. */
	struct FFleshPieceSkeleton
	{
		FReferenceSkeleton ReferenceSkeleton;
		TArray<int32> TransformToBoneIndex;
	};

	/**
	 * Builds the piece skeleton from a flesh collection's Transform group.
	 * The bones are the recorded skeleton roots (transform sources) and their descendants that own no geometry; without a recorded root every transform that owns no geometry is a bone.
	 * Every other transform maps to its nearest bone ancestor, else to the root bone. FallbackSkeleton is used when the collection has no bones at all.
	 */
	FFleshPieceSkeleton MakeFleshPieceSkeleton(const FManagedArrayCollection* Collection, const FReferenceSkeleton& FallbackSkeleton, const FString& DebugName);

	/** Builds the piece skeleton of a flesh asset's collection, see above. */
	FFleshPieceSkeleton MakeFleshPieceSkeleton(const UFleshAsset& FleshAsset);

	/** Moves the flesh render data's bone references from collection transform indices to the piece skeleton's bone indices. */
	void RemapFleshRenderBones(const TArray<int32>& TransformToBoneIndex, FSkeletalMeshRenderData& InOutRenderData);

	/** Builds the flesh simulation model, whose used bones are indexed like the collection's transforms. */
	FChaosDeformableSimulationModelBase MakeFleshSimulationModel(int32 NumLods, const FFleshPieceSkeleton& FleshSkeleton);

	/** The flesh asset's collection as the piece's single LOD collection, or none. */
	TArray<TSharedRef<const FManagedArrayCollection>> GetFleshCollections(const UFleshAsset& FleshAsset);
}  // namespace UE::Chaos::Deformable::Private
