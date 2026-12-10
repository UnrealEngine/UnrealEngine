// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Math/Vector.h"

// RenderCore
#include "RenderGraphFwd.h"

class FRHIShaderResourceView;

#define UE_API CHARACTEREDITTOOLSSHADERS_API

/**
 * RDG pass helpers of the tattoo builder GPU skin picker (PickCS.usf): a ray cast over skinned
 * vertex positions and a compute skinning pass for components without GPU skin cache geometry.
 */
namespace UE::CharacterEditTools::Shaders
{
	/**
	 * A pick ray in the space of the positions: world space for AddTattooComputeSkinningPass output (its bone matrices are
	 * ref-to-world), component space for the GPU skin cache's positions. Direction is unit length.
	 */
	struct FTattooSkinRay
	{
		FVector3f Origin = FVector3f::ZeroVector;
		FVector3f Direction = FVector3f::ForwardVector;
		/** Hits farther than this are ignored. */
		float MaxDistance = UE_BIG_NUMBER;
	};

	/**
	 * Layout of the raycast result buffer (7 uint): [0] asfloat(distance) bits, [1] render triangle index (0xFFFFFFFF = miss),
	 * [2] asfloat(barycentric u), [3] asfloat(barycentric v) of corners (A, B, C) as (1 - u - v, u, v), and [4..6] the hit triangle's
	 * unnormalized face normal in the position buffer's space.
	 */
	inline constexpr int32 TattooSkinRaycastResultUints = 7;

	/** True if the pick shaders are compiled and usable (same conditions as IsTattooBuilderShadersAvailable). */
	UE_API bool IsTattooPickShadersAvailable();

	/**
	 * Nearest hit of Ray over NumTriangles triangles: Positions = typed float buffer, 3 floats per render vertex (the GPU skin cache
	 * layout); Indices = typed uint buffer, 3 per triangle. Möller–Trumbore without back-face culling (|det| < 1e-10 and t <= 1e-6
	 * rejected, as the CPU backend) in three dispatches: InterlockedMin of the distance bits (one thread per triangle), InterlockedMin of
	 * the index of the triangles at that distance (lowest index wins a tie), then one thread writes the barycentric of the winner.
	 * Result (TattooSkinRaycastResultUints uints) is cleared by the pass.
	 */
	UE_API void AddTattooSkinRaycastPass(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef InPositions, FRDGBufferSRVRef InIndices, int32 InNumTriangles,
		const FTattooSkinRay& InRay, FRDGBufferUAVRef InResult);

	/**
	 * AddTattooSkinRaycastPass over positions RDG does not own (the GPU skin cache's position buffer, an RHI SRV only): bound as a plain
	 * SRV, untracked (the skin cache leaves it shader-readable between its dispatches), never registered as an external RDG buffer.
	 * The caller keeps ExternalPositions alive until the GPU work finished.
	 */
	UE_API void AddTattooSkinRaycastPassExternal(FRDGBuilder& GraphBuilder, FRHIShaderResourceView* InExternalPositions, FRDGBufferSRVRef InIndices,
		int32 InNumTriangles, const FTattooSkinRay& InRay, FRDGBufferUAVRef InResult);

	/**
	 * Linear blend skinning of NumVertices bind-pose vertices: BindPositions = float, 3 per vertex; BoneIndices = uint, NumInfluences per
	 * vertex; BoneWeights = float, NumInfluences per vertex (sum 1); BoneMatrices = float4, 3 rows per bone (ref-to-world, transposed
	 * 3x4). Writes 3 floats per vertex to OutPositions (the raycast pass's Positions layout).
	 */
	UE_API void AddTattooComputeSkinningPass(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef InBindPositions, FRDGBufferSRVRef InBoneIndices,
		FRDGBufferSRVRef InBoneWeights, int32 InNumInfluences, FRDGBufferSRVRef InBoneMatrices, int32 InNumVertices, FRDGBufferUAVRef OutPositions);
}

#undef UE_API
