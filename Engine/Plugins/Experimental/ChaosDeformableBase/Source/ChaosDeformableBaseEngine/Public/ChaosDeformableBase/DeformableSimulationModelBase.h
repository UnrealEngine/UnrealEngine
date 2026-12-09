// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/MathFwd.h"
#include "ClothVertBoneData.h"
#include "ClothTetherData.h"
#include "SkeletalMeshTypes.h"
#include "DeformableSimulationModelBase.generated.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

class USkeletalMesh;
class UScriptStruct;

/**
 * Simulation LOD model for the deformable asset family (cloth and deformable).
 * Contains the LOD data as fed to the solver for constraints creation.
 */
USTRUCT()
struct FChaosDeformableSimulationLodModel
{
	GENERATED_BODY()

	/** Vertex positions. */
	UPROPERTY()
	TArray<FVector3f> Positions;

	/** Vertex Normals. */
	UPROPERTY()
	TArray<FVector3f> Normals;

	/** Triangles indices. */
	UPROPERTY()
	TArray<uint32> Indices;

	/** Skinning weights. */
	UPROPERTY()
	TArray<FClothVertBoneData> BoneData;

	/** Already remapped using UsedBoneIndices. These are bones that are needed by this LOD for skinning that aren't needed for render.*/
	UPROPERTY()
	TArray<uint16> RequiredExtraBoneIndices;

	/** LOD Transition mesh to mesh skinning weights. */
	TArray<FMeshToMeshVertData> LODTransitionUpData;
	TArray<FMeshToMeshVertData> LODTransitionDownData;

	/** 2d pattern positions. */
	UPROPERTY()
	TArray<FVector2f> PatternPositions;

	/** Pattern triangle indices. Indexing into PatternPositions. */
	UPROPERTY()
	TArray<uint32> PatternIndices;

	/** Map from PatternsPositions indices to Positions indices. */
	UPROPERTY()
	TArray<uint32> PatternToWeldedIndices;

	/** Weight maps for storing painted attributes modifiers on constraint properties. */
	TMap<FName, TArray<float>> WeightMaps;

	/** Tether data*/
	UPROPERTY()
	FClothTetherData TetherData;

	/** Vertex sets */
	TMap<FName, TSet<int32>> VertexSets;

	/** Face int maps (currently used by cloth collision layers)*/
	TMap<FName, TArray<int32>> FaceIntMaps;

	/** Face sets */
	TMap<FName, TSet<int32>> FaceSets;

	// Custom serialize for weight maps
	UE_API bool Serialize(FArchive& Ar);

	UE_API void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize);

	/** Calculate the maximum number of bone influences used by the skinning weights. */
	UE_API int32 CalcMaxBoneInfluences() const;
};

template<>
struct TStructOpsTypeTraits<FChaosDeformableSimulationLodModel> : public TStructOpsTypeTraitsBase2<FChaosDeformableSimulationLodModel>
{
	enum
	{
		WithSerializer = true,
	};
};

/** Bone remap tables built against a target skeleton (see FChaosDeformableSimulationModelBase::BuildBoneRemapTables). */
struct FChaosDeformableBoneRemapTables
{
	TArray<int32> RemappedUsedBoneIndices;
	TArray<TArray<uint16>> PerLodRequiredExtraBoneIndices;
	int32 RemappedReferenceBoneIndex = INDEX_NONE;
	int32 RemappedRotationReferenceBoneIndex = INDEX_NONE;
};

/**
 * Simulation model for the deformable asset family (cloth and deformable).
 * Contains the LOD models.
 */
USTRUCT()
struct FChaosDeformableSimulationModelBase
{
	GENERATED_BODY()

	/** LOD data. */
	UPROPERTY()
	TArray<FChaosDeformableSimulationLodModel> DeformableSimulationLodModels;

	/** List of bones this asset uses from the reference skeleton. */
	UPROPERTY()
	TArray<FName> UsedBoneNames;

	/** List of the indices for the bones in UsedBoneNames, used for remapping. */
	UPROPERTY()
	TArray<int32> UsedBoneIndices;

	/** Bone to treat as the root of the simulation space. */
	UPROPERTY()
	int32 ReferenceBoneIndex = INDEX_NONE;

	/** Optional bone providing the rotation of the simulation space while ReferenceBoneIndex provides its translation. INDEX_NONE uses ReferenceBoneIndex for both. */
	UPROPERTY()
	int32 RotationReferenceBoneIndex = INDEX_NONE;

	virtual ~FChaosDeformableSimulationModelBase() = default;

	/** Return the most derived script struct, so that functions like GetResourceSizeEx account for derived model properties. */
	virtual UScriptStruct* TypedScriptStruct() const { return StaticStruct(); }

	int32 GetNumLods() const { return DeformableSimulationLodModels.Num(); }

	bool IsValidLodIndex(int32 LodIndex) const { return DeformableSimulationLodModels.IsValidIndex(LodIndex); }

	int32 GetNumVertices(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].Positions.Num() : 0; }
	int32 GetNumTriangles(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].Indices.Num() / 3 : 0; }

	TConstArrayView<FVector3f> GetPositions(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].Positions : TConstArrayView<FVector3f>(); }
	TConstArrayView<FVector2f> GetPatternPositions(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].PatternPositions : TConstArrayView<FVector2f>(); }
	TConstArrayView<FVector3f> GetNormals(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].Normals : TConstArrayView<FVector3f>(); }
	TConstArrayView<uint32> GetIndices(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].Indices : TConstArrayView<uint32>(); }
	TConstArrayView<uint32> GetPatternIndices(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].PatternIndices : TConstArrayView<uint32>(); }
	TConstArrayView<uint32> GetPatternToWeldedIndices(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].PatternToWeldedIndices : TConstArrayView<uint32>(); }
	TConstArrayView<FClothVertBoneData> GetBoneData(int32 LodIndex) const { return IsValidLodIndex(LodIndex) ? DeformableSimulationLodModels[LodIndex].BoneData : TConstArrayView<FClothVertBoneData>(); }
	UE_API TArray<TConstArrayView<TTuple<int32, int32, float>>> GetTethers(int32 LodIndex) const;

	UE_API void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize);

	/** Remap used bones to a new skeleton. */
	UE_API void RemapBoneIndices(const TArray<int32>& BoneMap);

	/** Build the bone remap tables for the given mesh's skeleton, and return false when no remap is needed. */
	UE_API bool BuildBoneRemapTables(const USkeletalMesh& SkeletalMesh, FChaosDeformableBoneRemapTables& OutTables) const;

	/** Apply the tables built by BuildBoneRemapTables. */
	UE_API void ApplyBoneRemapTables(FChaosDeformableBoneRemapTables&& Tables);
};

#undef UE_API
