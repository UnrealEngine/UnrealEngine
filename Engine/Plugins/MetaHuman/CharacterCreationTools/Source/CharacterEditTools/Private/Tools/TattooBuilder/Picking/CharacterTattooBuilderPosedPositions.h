// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderTriangleTree.h"
#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"
#include "UObject/NameTypes.h"

class USkinnedMeshComponent;

/** Costs of the last pick / pose update of a picker (Benchmark.Picking: "Picking on posed skin" / "Posed positions for anchors"). */
struct FCharacterTattooBuilderPickTimings
{
	/** Game-thread time of the last Pick/PickNow (submit + poll), ms. */
	double GameThreadMs = 0.0;
	/** Render-thread time of the last GPU pick (0 for the CPU backend), ms. */
	double RenderThreadMs = 0.0;
	/** GPU time of the last GPU pick (0 for the CPU backend or when not measurable), ms. */
	double GpuMs = 0.0;
	/** Time from the request to a usable hit, ms. */
	double LatencyMs = 0.0;
	/** Time of the last posed-position rebuild (CPU skinning + BVH, or compute skinning), ms. */
	double PoseUpdateMs = 0.0;
	/** Pose key of that rebuild. */
	uint64 PoseKey = 0;
};

/** Posed positions of one surface, immutable once published. */
struct FCharacterTattooBuilderPosedSurface
{
	FName Surface;
	/** World position the Positions are relative to (the component's location), so they keep float precision far from the world origin. */
	FVector3d Origin = FVector3d::ZeroVector;
	/**
	 * Per surface-data vertex (gathered through the runtime render binding), world space minus Origin; reference pose when !bPosed.
	 * Rays are moved by -Origin before they are tested against these (and the BVH).
	 */
	TArray<FVector3f> Positions;
	/** Area-weighted vertex normals of the posed triangles, outward (oriented by the data's winding against its reference normals). */
	TArray<FVector3f> Normals;
	/** Posed triangle bounds (expanded by 1e-7, prototype) over the surface data's Indices. */
	FCharacterTattooBuilderTriangleTree TriangleIndex;
	/** Pose key the positions were computed for (0 = reference pose). */
	uint64 PoseKey = 0;
	/** False = reference / bind pose (no host component, or it cannot be CPU-skinned). */
	bool bPosed = false;
};

/**
 * CPU posed positions of the pick surfaces: USkinnedMeshComponent::ComputeSkinnedPositions on LOD0 of the host component's
 * current pose, gathered through the render binding of the surface data on that mesh (FindOrResolveRenderBinding), CPU-readable morph targets applied when active.
 * Cached by a pose key (component-space transforms, leader mapping, morph weights, component transform) and rebuilt on UE::Tasks
 * (latest wins); the game thread only computes the pose key. Surfaces without a usable component publish their BindPose positions.
 */
class FCharacterTattooBuilderPosedPositions
{
public:
	FCharacterTattooBuilderPosedPositions();
	~FCharacterTattooBuilderPosedPositions();

	/** Replaces the surfaces; drops every cached pose and cancels pending work. */
	void SetSurfaces(TConstArrayView<FCharacterTattooBuilderPickSurface> InSurfaces);

	/** Game thread, once per tick: recomputes the pose keys and launches a rebuild for every surface whose key changed. True when one was launched. */
	bool Tick();

	/** Game thread: blocks until the positions of the current pose are published (PickNow, tests). */
	void Flush();

	/** Newest published positions of InSurface, or null before the first rebuild finished. */
	TSharedPtr<const FCharacterTattooBuilderPosedSurface> GetLatest(FName InSurface) const;

	/** Combined pose key of the newest published positions (changes with animation, morphs, transform). */
	uint64 GetPoseKey() const;

	/** Cost of the newest rebuild. */
	FCharacterTattooBuilderPickTimings GetLastTimings() const;

	/** Pose key of InComponent: component-space transforms, leader identity and bone map, morph weights, and component transform. Game thread. */
	static uint64 ComputePoseKey(TNotNull<const USkinnedMeshComponent*> InComponent);

	/** Whether InComponent can be CPU-skinned here (CPU-readable LOD0 data and no GPU-only deformation); OutReason when not. */
	static bool CanSkinOnCPU(TNotNull<const USkinnedMeshComponent*> InComponent, FText& OutReason);

private:
	/** Surfaces, published results, pending tasks. */
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
