// Copyright Epic Games, Inc. All Rights Reserved.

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
	};

	/** The latest pose of a single mesh: Revision counts its bone updates, HistoryResetRevision is the revision of its latest history reset. */
	struct FSingleMeshPose
	{
		uint32 Revision = 0;
		uint32 HistoryResetRevision = 0;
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

namespace UE::DeformationInputs
{
	struct FMeshObjectUpdate
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		int32 PrimitiveIndex = INDEX_NONE;
	};

	using FMeshObjectUpdates = TArray<FMeshObjectUpdate, FSceneRenderingArrayAllocator>;
}
