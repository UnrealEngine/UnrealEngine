// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ConvexVolume.h"
#include "SceneRenderingAllocator.h"
#include "Tasks/Task.h"

class FRDGBuilder;
class FSkeletalMeshObject;

namespace UE::SkinningCache
{
	enum class EUse : uint8
	{
		None = 0,
		Raster = 1 << 0,
		RayTracing = 1 << 1,
	};
	ENUM_CLASS_FLAGS(EUse);

	enum class EMeshKind : uint8
	{
		Instanced,
		Single,
	};

	enum class ERasterMode : uint8
	{
		Inline,
		Cache,
	};

	/** The primitive facts ray tracing culling reads besides its bounds. */
	enum class ERayTracingCullingFlags : uint8
	{
		None = 0,
		FarField = 1 << 0,
		/** In a ray tracing group: views that cull by group test the group's bounds. */
		Grouped = 1 << 1,
	};
	ENUM_CLASS_FLAGS(ERayTracingCullingFlags);

	struct FPrimitiveDesc
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		const FSkeletalMeshObject* PreviousMeshObject = nullptr;

		uint32 NumSlots = 0;
		EUse Use = EUse::None;
		EMeshKind MeshKind = EMeshKind::Instanced;
		ERasterMode RasterMode = ERasterMode::Inline;
		uint16 RasterLODMask = MAX_uint16;

		bool bIsRequired = false;
		bool bHasActiveSlotProvider = false;
		bool bHasWPO = false;
	};

	/** Identifies skinned vertices: the bone transform revision and the LOD whose removed bones were reconstructed in the transforms. */
	struct FPoseKey
	{
		uint32 BoneTransformRevision = 0;
		int32 LODIndex = 0;

		bool operator==(const FPoseKey& Other) const
		{
			return BoneTransformRevision == Other.BoneTransformRevision && LODIndex == Other.LODIndex;
		}
	};

	/** The latest pose of a single mesh: Revision counts its bone updates, HistoryResetRevision is the revision of its latest history reset. */
	struct FSingleMeshPose
	{
		uint32 Revision = 0;
		uint32 HistoryResetRevision = 0;
		/** The key of the latest advance's update; unset when that update didn't identify its vertices. */
		TOptional<FPoseKey> PoseKey;
		float ScreenRadiusSquared = 0.0f;
		int8 LODIndex = 0;
	};

	/** Writes the slots the primitive's provider animates; false when it has none to report. */
	using FQueryActiveSlots = TFunctionRef<bool(int32 ScenePrimitiveId, TBitArray<SceneRenderingBitArrayAllocator>& OutActiveSlots)>;

	/** The plan launched in this graph (the frame's first scene update); an empty task in other graphs. */
	UE::Tasks::FTask GetPlanTask(FRDGBuilder& GraphBuilder);
}

namespace UE::SkinningCache::Views
{
	struct FViewSnapshot
	{
		FMatrix ViewToClip = FMatrix::Identity;
		FVector ViewOrigin = FVector::ZeroVector;
		FConvexVolume Frustum;
		bool bIsRayTraced = false;
		bool bIsLODSelectionView = true;
	};

	using FViewSnapshots = TArray<FViewSnapshot, TInlineAllocator<4>>;
}
