// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Components/SkinnedMeshComponent.h"

class FSkeletalMeshRenderData;
class FSkinWeightVertexBuffer;
struct FClothSimulData;
struct FFinalSkinVertex;

namespace UE::SkinnedMesh
{
	/** Simulated cloth blended over the skinned vertices. */
	struct FCPUSkinningCloth
	{
		/** Keyed by FSkelMeshRenderSection::CorrespondClothAssetIndex. */
		const TMap<int32, FClothSimulData>& SimulationData;

		/** Inverse of the cloth provider's LocalToWorld. */
		FMatrix WorldToLocal;

		/** Component scale, used (absolute) to offset cloth positions along the simulated normals. */
		FVector WorldScale;

		float BlendWeight = 0.0f;
	};

	/** Everything the CPU skinning kernel reads. Callable from any thread; requires the LOD's vertex buffers to have CPU access. */
	struct FCPUSkinningInputs
	{
		const FSkeletalMeshRenderData& RenderData;
		int32 LODIndex = 0;

		/** Resolved weights (component override / skin weight profile aware). */
		const FSkinWeightVertexBuffer& Weights;

		/** Render-path reference-to-local matrices (UpdateRefToLocalMatrices), indexed through each section's BoneMap. */
		TConstArrayView<FMatrix44f> ReferenceToLocal;

		const FMorphTargetWeightMap& ActiveMorphTargets;
		TConstArrayView<float> MorphTargetWeights;

		TOptional<FCPUSkinningCloth> Cloth;
	};

	/** The morphed normal of one vertex: the weighted deltas add up first, scaled down when the absolute weights pass one, so the blend is independent of morph order. */
	struct FMorphNormalBlend
	{
		FVector3f DeltaSum = FVector3f::ZeroVector;
		float AbsWeightSum = 0.0f;

		void Add(const FVector3f& Delta, float Weight)
		{
			DeltaSum += Delta * Weight;
			AbsWeightSum += FMath::Abs(Weight);
		}

		/** BaseNormal when the deltas cancel it. */
		FVector3f Resolve(const FVector3f& BaseNormal) const
		{
			const float Scale = (AbsWeightSum > 1.0f) ? (1.0f / AbsWeightSum) : 1.0f;
			return (BaseNormal + DeltaSum * Scale).GetSafeNormal(UE_SMALL_NUMBER, BaseNormal);
		}
	};

	/**
	 * Skins every vertex of LOD Inputs.LODIndex on the calling thread (morph targets, linear blend skinning, cloth blend, UV copy).
	 * OutVertices is resized to the LOD's vertex count and filled in render section order.
	 * Outside the editor, OutVertices is empty when the LOD keeps no CPU vertex data (a cooked mesh without CPU access).
	 */
	ENGINE_API void SkinVertices(const FCPUSkinningInputs& Inputs, TArray<FFinalSkinVertex>& OutVertices);
}
