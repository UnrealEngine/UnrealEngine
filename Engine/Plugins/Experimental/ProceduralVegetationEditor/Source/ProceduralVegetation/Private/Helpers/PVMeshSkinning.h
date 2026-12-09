// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"

struct FManagedArrayCollection;

// Weighted linear-blend skinning of imported mesh geometry to a PV plant skeleton: each vertex bakes up to
// MaxInfluences point influences expressed in each point's LOCAL FRAME, keyed by stable BudNumber (never PointIndex).
namespace PV::MeshSkinning
{
	// Maximum skeleton-point influences per vertex.
	inline constexpr int32 MaxInfluences = 4;

	// An orthonormal frame + scale for a single skeleton point.
	struct FSkeletonFrame
	{
		int32 BudNumber = INDEX_NONE;
		FVector3f Position = FVector3f::ZeroVector;
		float Scale = 0.0f;
		FVector3f Tangent = FVector3f::ForwardVector;
		FVector3f Up = FVector3f::UpVector;
		FVector3f Binormal = FVector3f::RightVector;
		int32 BranchIndex = INDEX_NONE;
		int32 BranchPointIndex = INDEX_NONE;
		// Set only by the graft merge (AppendGraftBindPose); import-time frames leave it false.
		bool bIsGraft = false;
		bool bValid = false;
	};

	// Frame per skeleton point (indexed by PointIndex); fused root points defer to their parent branch.
	// ReferenceFrames rigidly rotates each bind Up onto the current tangent, so edits cannot spin the cross-section (torsional collapse).
	// Bud-less points are left out of OutBudNumberToPointIndex, so looking one up misses rather than aliasing another point.
	void ComputeSkeletonFrames(
		const FManagedArrayCollection& Skeleton,
		TArray<FSkeletonFrame>& OutFrames,
		TMap<int32, int32>& OutBudNumberToPointIndex,
		const TArray<FSkeletonFrame>* ReferenceFrames = nullptr,
		const TMap<int32, int32>* BudNumberToReferenceFrame = nullptr);

	// Bind-time branch index -> that branch's thickest bind-pose scale, used to recognise degenerate tapered-tip
	// points (see ComputeEffectiveRadialScale).
	void ComputeBranchMaxBindScale(const TArray<FSkeletonFrame>& BindFrames, TMap<int32, float>& OutBranchMaxBindScale);

	// Radial scale for a bind-pose point against the current skeleton. Degenerate-tapered-tip freeze: a near-zero tip
	// bind scale keeps its imported radius (reported via bOutFrozenTip) so bound end caps don't fan out as the tip grows.
	float ComputeEffectiveRadialScale(const FSkeletonFrame& BindFrame, float CurrentScale, const TMap<int32, float>& BranchMaxBindScale, bool* bOutFrozenTip = nullptr);

	// Invalid frames are skipped, so the written group is not index-parallel with Frames.
	void WriteBindPose(const TArray<FSkeletonFrame>& Frames, FManagedArrayCollection& OutMeshData);

	// OutFrames is indexed arbitrarily (not by PointIndex). Returns false if the bind-pose group is absent.
	// Entries with no bud number come back invalid and are left out of OutBudNumberToFrameIndex.
	bool ReadBindPose(
		const FManagedArrayCollection& MeshData,
		TArray<FSkeletonFrame>& OutFrames,
		TMap<int32, int32>& OutBudNumberToFrameIndex);

	// VertexPositions must be in the same order as the collection's Vertices group.
	void BindVertices(
		const FManagedArrayCollection& Skeleton,
		const TArray<FSkeletonFrame>& Frames,
		const TArray<FVector3f>& VertexPositions,
		FManagedArrayCollection& OutMeshData);

	// Positions/Normals are updated in place and must already be sized to the vertex count, in Vertices-group order.
	// Returns false if MeshData lacks bind data.
	bool DeformVertices(
		const FManagedArrayCollection& MeshData,
		const FManagedArrayCollection& CurrentSkeleton,
		TArray<FVector3f>& InOutPositions,
		TArray<FVector3f>& InOutNormals);
}
