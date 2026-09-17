// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVMaterialSettings.h"

#include "Curves/CurveFloat.h"

#include "DataTypes/PVLODData.h"
#include "DataTypes/PVMeshBuilderParams.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVPlantFacade.h"
#include "Facades/PVPointFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"

#include "Utils/PVAttributes.h"

#include "PVMeshBuilder.generated.h"

class FGeometryCollection;

namespace PV::Export { class FPVMeshBuffer; }

USTRUCT()
struct FPVMeshBuilderParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Skeleton Shaping", meta=(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVMeshBuilderSkeletonShapingParams SkeletonShaping;

	UPROPERTY(EditAnywhere, Category="Branch Radius", meta=(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVMeshBuilderBranchRadiusParams BranchRadius;

	UPROPERTY(EditAnywhere, Category="Profile Details", meta=(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVMeshBuilderProfileDetailParams ProfileDetails;

	/** Replaced by FPVMeshBuilderLODChainParams. */
	UPROPERTY(meta=(DeprecatedProperty))
	FPVMeshBuilderMeshDetailParams MeshDetails_DEPRECATED;

	UPROPERTY(EditAnywhere, Category="Material Details", meta=(PCG_NotOverridable))
	FPVMaterialSettings MaterialDetails;

	UPROPERTY(EditAnywhere, Category="Displacement", meta=(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVMeshBuilderDisplacementParams Displacement;

	UPROPERTY(EditAnywhere, Category="Import Blend", meta=(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVMeshBuilderImportBlendParams ImportBlend;

	UPROPERTY(EditAnywhere, Category="Import Cull", meta=(ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVMeshBuilderImportCullParams ImportCull;

	UPROPERTY(Transient, NonTransactional)
	TArray<float> DisplacementValues;
};

struct FLocalDynamicMeshData
{
	struct FVertex
	{
		FVector3f Position;
		FVector3f Normal;
		FVector2f UV;
		FVector2f UV1;
		FVector2f UV2;
		FVector3f Tangent;
		int32 BranchIndex;
		int32 BranchPointIndex;
		// GLOBAL Points-group index (not branch-local): the import/graft stitching needs it to test
		// branch/graft membership. Float so consumers round-trip it exactly via FMath::RoundToInt().
		float PointIndex;
	};

	TArray<FVertex> Vertices;
	TArray<FIntVector4> Triangles;
	int MaterialID = 0;
};

struct FDisplacementData
{
	const TArrayView<const float> Values;
	const int32 TextureWidth;
	const int32 TextureHeight;

	FDisplacementData(const TArrayView<const float>& InValues, const int32 InWidth, const int32 InHeight)
		: Values(InValues)
		, TextureWidth(InWidth)
		, TextureHeight(InHeight)
	{
	}
};

struct FMeshPointUVData
{
	float TextureCoordV;
	float TextureCoordUOffset;
	FVector2f URange;
};

struct FSharedSkeletonData
{
	TBitArray<> HardPoints;

	float MaxDeltaBetweenHardPoints = 0.0f;

	float MaxPointScale = 0.0f;
};

struct FSharedDeformData
{
	TArray<int32> BudToRefinedPoint;

	TArray<int32> RefinedPointToBranch;

	TArray<int32> RefinedPointToBranchPoint;
};

struct FPVMeshBuilder
{
	/**
	 * Applies the skeleton work that is the same for every LOD: radius rules, subdivision and noise.
	 * @param InSkeletonCollection The grown skeleton.
	 * @param InPlantProfileCollection Cross-section profiles, or an empty collection when there are none.
	 * @param InMeshBuilderParams Params shared by every LOD.
	 * @param InSkeletonResolution Number of segments the longest branch is split into.
	 * @param OutBaseSkeleton Receives the prepared skeleton.
	 * @return False when the input has no branches.
	 */
	static bool BuildSharedBaseSkeleton(const FManagedArrayCollection& InSkeletonCollection, const FManagedArrayCollection& InPlantProfileCollection,
	                                    const FPVMeshBuilderParams& InMeshBuilderParams, int32 InSkeletonResolution,
	                                    FManagedArrayCollection& OutBaseSkeleton);

	/**
	 * Skins the imported geometry to the original skeleton, then adds new tubes where the skeleton grew past it.
	 * @param InBaseSkeleton The refined skeleton the tubes are built from.
	 * @param InOriginalSkeleton The skeleton the bind pose is read against.
	 * @param InImportedMeshCollection The imported geometry with its bind pose.
	 * @param InPlantProfileCollection Cross-section profiles, or an empty collection when there are none.
	 * @param MeshBuilderParams Params shared by every LOD.
	 * @param InLODParams The LOD being built.
	 * @param InSharedData Skeleton values shared by every LOD.
	 * @param InSharedDeformData Point lookups shared by every deformed LOD.
	 * @param InOutMeshesData Scratch per-branch mesh data.
	 * @param OutGeometryCollection Receives the deformed and stitched geometry.
	 * @param OutMeshedPoints Receives one bit per point of InBaseSkeleton, set when the point got geometry.
	 */
	static void GenerateDeformedGeometryCollection(FManagedArrayCollection& InBaseSkeleton, const FManagedArrayCollection& InOriginalSkeleton,
	                                                const FManagedArrayCollection& InImportedMeshCollection,
	                                                const FManagedArrayCollection& InPlantProfileCollection, const FPVMeshBuilderParams& MeshBuilderParams,
	                                                const FPVMeshBuilderLODParams& InLODParams, const FSharedSkeletonData& InSharedData,
	                                                const FSharedDeformData& InSharedDeformData, TArray<FLocalDynamicMeshData>& InOutMeshesData,
	                                                FGeometryCollection& OutGeometryCollection, TBitArray<>& OutMeshedPoints);

	/**
	 * @param InEntry One entry of the imported chain.
	 * @return Whether the entry holds geometry that can be reused.
	 */
	static bool CanReuseImportedEntry(const FManagedArrayCollection& InEntry);

	/**
	 * Meshes the shared skeleton once per entry in InLODParams, adding one FPVLODData per entry.
	 * @param InBaseSkeleton The prepared skeleton. Consumed.
	 * @param InPlantProfileCollection Cross-section profiles, or an empty collection when there are none.
	 * @param InMeshBuilderParams Params shared by every LOD.
	 * @param InLODParams One entry per LOD to build, ordered highest quality first.
	 * @param InImportedLODMeshes The imported chain, entry i backing LOD i. Entries may be null.
	 * @param InOriginalSkeleton The skeleton imported geometry deforms against, or null to synthesize every LOD.
	 * @param InRefinedToOriginalPoint Refined point index to original point index, INDEX_NONE for a dropped point.
	 * @param OutLODs Receives the generated LODs.
	 */
	static void GenerateMeshLODs(FManagedArrayCollection&& InBaseSkeleton, const FManagedArrayCollection& InPlantProfileCollection,
	                             const FPVMeshBuilderParams& InMeshBuilderParams, TConstArrayView<FPVMeshBuilderLODParams> InLODParams,
	                             TConstArrayView<const FManagedArrayCollection*> InImportedLODMeshes,
	                             const FManagedArrayCollection* InOriginalSkeleton, TConstArrayView<int32> InRefinedToOriginalPoint,
	                             TArray<FPVLODData>& OutLODs);

	/** Builds the whole chain from the skeleton, with no imported geometry to reuse. */
	static void GenerateMeshLODs(FManagedArrayCollection&& InBaseSkeleton, const FManagedArrayCollection& InPlantProfileCollection,
	                             const FPVMeshBuilderParams& InMeshBuilderParams, TConstArrayView<FPVMeshBuilderLODParams> InLODParams,
	                             TArray<FPVLODData>& OutLODs);

	static void AddPointsToSkeleton(FManagedArrayCollection& OutCollection, int32 SkeletonResolution);

	static void ApplyNoiseToSkeleton(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams);

	static bool ExtractDisplacementData(const TObjectPtr<UTexture2D>& Texture, TArray<float>& OutValues, FString& OutError);

private:
	static void GenerateLOD(const FManagedArrayCollection& InPlantProfileCollection, const FPVMeshBuilderParams& InMeshBuilderParams,
	                        const FPVMeshBuilderLODParams& InLODParams, const FSharedSkeletonData& InSharedData,
	                        TArray<FLocalDynamicMeshData>& InOutMeshesData, FPVLODData& InOutLOD);

	static void GenerateDeformedLODInternal(const FManagedArrayCollection& InImportedMeshCollection, const FManagedArrayCollection& InOriginalSkeleton,
	                                        const FManagedArrayCollection& InPlantProfileCollection,
	                                        const FPVMeshBuilderParams& InMeshBuilderParams, const FPVMeshBuilderLODParams& InLODParams,
	                                        const FSharedSkeletonData& InSharedData, const FSharedDeformData& InSharedDeformData,
	                                        TArray<FLocalDynamicMeshData>& InOutMeshesData, FPVLODData& InOutLOD);

	static void BuildMeshBuffer(const FPVMeshBuilderParams& InMeshBuilderParams, TArray<FLocalDynamicMeshData>& InOutMeshesData,
	                            PV::Export::FPVMeshBuffer& OutBuffer, TArray<int32>& OutVertexBranchIds, TArray<int32>& OutVertexBranchPointIds);

	static FSharedSkeletonData BuildSharedSkeletonData(const FManagedArrayCollection& InBaseSkeleton);

	static TBitArray<> CollectHardPoints(const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPointFacade& PointFacade,
	                                     const PV::Facades::FPlantFacade& PlantFacade, PV::FPointNjordPixelIndexAttributeConstView NjordPixelIndexAttribute);

	static TSet<int32> ComputePointGradients(PV::FPointHullGradientAttributeConstView HullGradientAttribute,
		                                     PV::FPointMainTrunkGradientAttributeConstView MainTrunkGradientAttribute,
		                                     PV::FPointGroundGradientAttributeConstView GroundGradientAttribute,
		                                     PV::FPointScaleGradientAttributeConstView ScaleGradientAttribute,
		                                     const FPVMeshBuilderLODParams& InLODParams,
	                                         const TBitArray<>& HardPoints, const float MaxPointScale, TArray<float>& OutMeshDivisionsGradients,
	                                         TArray<float>& OutDeltaModifiers);

	static float GetMaxDeltaBetweenHardPoints(const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPointFacade& PointFacade,
	                                          const TBitArray<>& HardPoints);

	static void PerformPathSimplification(const PV::Facades::FBranchFacade& BranchFacade,
	                                      const PV::Facades::FPointFacade& PointFacade, const FPVMeshBuilderLODParams& InLODParams,
	                                      const FSharedSkeletonData& InSharedData, const TArray<float>& DeltaModifiers,
	                                      TSet<int32>& InOutPointsToRemove);

	static TArray<int32> ComputeMeshDivisions(const PV::Facades::FBranchFacade& BranchFacade, const FPVMeshBuilderLODParams& InLODParams,
	                                          const TArray<float>& MeshDivisionsGradients, const int32 PointCount);

	static void TriangulateRings(const TArray<int32>& PreviousIndices, const TArray<int32>& CurrentIndices, int32& InOutPolyGroupIndex,
	                             FLocalDynamicMeshData& OutMeshData);

	static float GetProfileMultiplier(const TArray<float>& InProfilePoints, const float ProfileUV_U);

	/**
	 * Writes the cross-section radius each point meshes to, so consumers do not have to re-apply the profile.
	 * @param InOutSkeleton The prepared skeleton. Receives PointEffectiveRadius and BranchRootEffectiveRadius.
	 * @param InPlantProfileCollection Cross-section profiles, or an empty collection when there are none.
	 * @param InMeshBuilderParams Params shared by every LOD.
	 */
	static void ComputeEffectiveRadiusAttribute(FManagedArrayCollection& InOutSkeleton,
	                                            const FManagedArrayCollection& InPlantProfileCollection,
	                                            const FPVMeshBuilderParams& InMeshBuilderParams);

	static FMeshPointUVData ComputePointUVData(int32 PointIndex, int32 BranchPointIndex, bool bPrimitiveIsTrunk,
	                                       const TArray<int32>& PrimitivePoints, const PV::Facades::FPointFacade& PointFacade,
	                                       const TManagedArray<FVector3f>& PointPositions, float PointScale);

	static void AppendGrownGeometry(FManagedArrayCollection& InBaseSkeleton, const FManagedArrayCollection& InPlantProfileCollection,
	                                const FPVMeshBuilderParams& MeshBuilderParams, const FPVMeshBuilderLODParams& InLODParams,
	                                const FSharedSkeletonData& InSharedData, const FManagedArrayCollection& InImportedMeshCollection,
	                                TArray<FLocalDynamicMeshData>& InOutMeshesData, FGeometryCollection& OutGeometryCollection,
	                                TBitArray<>& InOutMeshedPoints);

	/**
	 * PrimitivePoints holds only the points that survived path simplification, so its indices do not match the
	 * branch's point list in the collection. BranchLocalPointIndices maps each entry back to that list, and is what
	 * gets written to the VertexBranchPointIds attribute for consumers that resolve vertices against the collection.
	 */
	static void GenerateBranchMeshData(const bool bPrimitiveIsTrunk, const int32 GenerationNumber, int32 BranchIndex, const TArray<int32>& PrimitivePoints,
	                                   const TArray<int32>& BranchLocalPointIndices,
	                                   const FDisplacementData& DisplacementData, const FPVMeshBuilderParams& MeshBuilderParams,
	                                   const FPVMeshBuilderLODParams& InLODParams, float MaxPointScale,
	                                   const TArray<int32>& TargetMeshDivisions, const FManagedArrayCollection& Collection, const FManagedArrayCollection& InPlantProfileCollection,
	                                   FLocalDynamicMeshData& OutLocalMeshData);

	static void GetLocalDynamicMeshData(FManagedArrayCollection& Collection, const FManagedArrayCollection& InPlantProfileCollection, const FPVMeshBuilderParams& MeshBuilderParams,
	                                    const FPVMeshBuilderLODParams& InLODParams, const FSharedSkeletonData& InSharedData, TArray<FLocalDynamicMeshData>& MeshesData,
	                                    TBitArray<>& OutMeshedPoints);

	static void ApplyDaVinciRule(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams);

	static void ApplyBranchGenerationRamps(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams);

	static void ApplyBranchGenerationScales(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams);

	static void ApplyMinRadius(FManagedArrayCollection& OutCollection, const FPVMeshBuilderParams& MeshBuilderParams);
};
