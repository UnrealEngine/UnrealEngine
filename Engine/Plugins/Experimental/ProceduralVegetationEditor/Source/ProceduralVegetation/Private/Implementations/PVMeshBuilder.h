// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVFloatRamp.h"
#include "PVMaterialSettings.h"
#include "UDynamicMesh.h"

#include "Curves/CurveFloat.h"

#include "Engine/Texture2D.h"

#include "Facades/PVBranchFacade.h"
#include "Facades/PVPlantFacade.h"
#include "Facades/PVPointFacade.h"

#include "Generators/MeshShapeGenerator.h"

#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"

#include "PVMeshBuilder.generated.h"

USTRUCT()
struct FPVMeshBuilderParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Materials", meta=(PinHiddenByDefault, InlineEditConditionToggle))
	bool bOverrideMaterial = false;

	UPROPERTY(EditAnywhere, Category="Materials", meta = (ShowOnlyInnerProperties))
	FPVMaterialSettings MaterialSettings;

	UPROPERTY(EditAnywhere, Category="Mesh Settings", DisplayName="Point Removal",
		meta=(ClampMin=0.0f, ClampMax=0.1f, UIMin=0.0f, UIMax=0.1f))
	float PointRemoval = 0.0f;

	UPROPERTY(EditAnywhere, Category="Mesh Settings", DisplayName="Segment Reduction",
		meta=(ClampMin=0.0f, ClampMax=0.1f, UIMin=0.0f, UIMax=0.1f))
	float SegmentReduction = 0.0f;

	UPROPERTY(EditAnywhere, Category="Mesh Settings", DisplayName="Segment Retention Impact",
		meta=(ClampMin=0.0f, ClampMax=2.0f, UIMin=0.0f, UIMax=2.0f))
	float SegmentRetentionImpact = 1.0f;

	UPROPERTY(EditAnywhere, Category="Mesh Settings", DisplayName="Longest Segment Allowed",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float LongestSegmentLength = 0.1f;

	UPROPERTY(EditAnywhere, Category="Mesh Settings", DisplayName="Shortest Segment Allowed",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float ShortestSegmentLength = 0.0f;

	UPROPERTY(EditAnywhere, Category="Mesh Settings", DisplayName="Reduction Accuracy",
		meta=(ClampMin=3, ClampMax=15, UIMin=1, UIMax=15))
	int32 Accuracy = 5;

	UPROPERTY(EditAnywhere, Category="Mesh Settings", DisplayName="Min Divisions",
		meta=(ClampMin=3, ClampMax=1024, UIMin=3, UIMax=36))
	int32 MinMeshDivisions = 6;

	UPROPERTY(EditAnywhere, Category="Mesh Settings", DisplayName="Max Divisions",
		meta=(ClampMin=3, ClampMax=1024, UIMin=3, UIMax=36))
	int32 MaxMeshDivisions = 12;

	UPROPERTY(EditAnywhere, Category="Point Removal Settings", DisplayName="Hull Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float PointHullRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Point Removal Settings", DisplayName="Main Trunk Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float PointMainTrunkRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Point Removal Settings", DisplayName="Ground Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float PointGroundRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Point Removal Settings", DisplayName="Hull Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp PointHullRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Point Removal Settings", DisplayName="Main Trunk Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp PointMainTrunkRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Point Removal Settings", DisplayName="Ground Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp PointGroundRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Segment Removal Settings", DisplayName="Hull Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float SegmentHullRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Segment Removal Settings", DisplayName="Main Trunk Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float SegmentMainTrunkRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Segment Removal Settings", DisplayName="Ground Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float SegmentGroundRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Segment Removal Settings", DisplayName="Scale Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float SegmentScaleRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Segment Removal Settings", DisplayName="Hull Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp SegmentHullRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Segment Removal Settings", DisplayName="Main Trunk Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp SegmentMainTrunkRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Segment Removal Settings", DisplayName="Ground Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp SegmentGroundRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Segment Removal Settings", DisplayName="Scale Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp SegmentScaleRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Division Removal Settings", DisplayName="Hull Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float DivisionHullRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Division Removal Settings", DisplayName="Main Trunk Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float DivisionMainTrunkRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Division Removal Settings", DisplayName="Ground Retention",
		meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float DivisionGroundRetention = 0.0f;

	UPROPERTY(EditAnywhere, Category="Division Removal Settings", DisplayName="Hull Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp DivisionHullRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Division Removal Settings", DisplayName="Main Trunk Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp DivisionMainTrunkRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Division Removal Settings", DisplayName="Ground Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp DivisionGroundRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Division Removal Settings", DisplayName="Scale Retention Gradient", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f))
	FPVFloatRamp DivisionScaleRetentionGradient;

	UPROPERTY(EditAnywhere, Category="Plant Profile Settings", DisplayName="Profile",
		meta=(EditCondition="bIsPlantProfileDropdownEnabled", EditConditionHides, HideEditConditionToggle, GetOptions="GetPlantProfileOptions"))
	FString SelectedPlantProfile = "None";

	UPROPERTY(Transient)
	TArray<FString> PlantProfileOptions = {"None"};

	UPROPERTY(Transient)
	bool bIsPlantProfileDropdownEnabled = false;

	UPROPERTY(EditAnywhere, Category="Plant Profile Settings", DisplayName="Profile Falloff",
		meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=0.0f, YAxisMax=1.0f, EditCondition="bIsPlantProfileDropdownEnabled", EditConditionHides, HideEditConditionToggle))
	FPVFloatRamp PlantProfileFallOff;

	UPROPERTY(EditAnywhere, Category="Plant Profile Settings", DisplayName="Profile Scale",
		meta=(ClampMin=0.0f, ClampMax=3.0f, UIMin=0.0f, UIMax=3.0f, EditCondition="bIsPlantProfileDropdownEnabled", EditConditionHides,
			HideEditConditionToggle))
	float PlantProfileScale = 1.0f;

	UPROPERTY(EditAnywhere, Category="Plant Profile Settings",
		meta=(EditCondition="bIsPlantProfileDropdownEnabled", EditConditionHides, HideEditConditionToggle))
	bool bApplyProfileToBranches = false;

	UPROPERTY(EditAnywhere, Category = "Displacement Settings")
	TObjectPtr<UTexture2D> DisplacementTexture = nullptr;

	UPROPERTY(Transient, NonTransactional)
	TArray<float> DisplacementValues;

	UPROPERTY(EditAnywhere, Category="Displacement Settings", DisplayName="Displacement Scale",
		meta=(ClampMin=0.0f, ClampMax=10.0f, UIMin=0.0f, UIMax=1.0f))
	float DisplacementStrength = 0.5f;

	UPROPERTY(EditAnywhere, Category="Displacement Settings", DisplayName="Displacement Bias",
		meta=(ClampMin=0.0f, ClampMax=10.0f, UIMin=0.0f, UIMax=10.0f))
	float DisplacementBias = 0.0f;

	UPROPERTY(EditAnywhere, Category="Displacement Settings", DisplayName="Displacement UV Scale")
	FIntVector2 DisplacementUVScale = FIntVector2(1.0f, 1.0f);

	UPROPERTY(EditAnywhere, Category="Displacement Settings", DisplayName="Apply Displacement up to generation",
		meta=(ClampMin=1, ClampMax=10, UIMin=1, UIMax=10))
	int32 DisplacementGenerationUpperLimit = 1;

	FPVMeshBuilderParams()
	{
		InitializeLinearCurve(PointHullRetentionGradient);
		InitializeLinearCurve(PointMainTrunkRetentionGradient);
		InitializeLinearCurve(PointGroundRetentionGradient);
		InitializeLinearCurve(SegmentHullRetentionGradient);
		InitializeLinearCurve(SegmentMainTrunkRetentionGradient);
		InitializeLinearCurve(SegmentGroundRetentionGradient);
		InitializeLinearCurve(SegmentScaleRetentionGradient);
		InitializeLinearCurve(DivisionHullRetentionGradient);
		InitializeLinearCurve(DivisionMainTrunkRetentionGradient);
		InitializeLinearCurve(DivisionGroundRetentionGradient);
		InitializeLinearCurve(DivisionScaleRetentionGradient);
		InitializeLinearCurve(PlantProfileFallOff);
	}

private:
	static void InitializeLinearCurve(FPVFloatRamp& Curve)
	{
		if (FRichCurve* RichCurve = Curve.GetRichCurve())
		{
			RichCurve->Reset();
			const FKeyHandle Handle0 = RichCurve->AddKey(0.0f, 0.0f);
			const FKeyHandle Handle1 = RichCurve->AddKey(1.0f, 1.0f);

			RichCurve->SetKeyInterpMode(Handle0, RCIM_Linear);
			RichCurve->SetKeyInterpMode(Handle1, RCIM_Linear);
		}
	}
};

struct FLocalDynamicMeshData
{
	struct FVertex
	{
		FVector3f Position;
		FVector3f Normal;
		FVector2f UV;
		float NjordPixelId;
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

class FPVMeshGenerator : public UE::Geometry::FMeshShapeGenerator
{
	int32 VerticesCount = 0;
	int32 TriangleCount = 0;

	TArray<FLocalDynamicMeshData>* MeshesDatas = nullptr;

public:
	FPVMeshGenerator(const int32 InVerticesCount, const int32 InTriangleCount, TArray<FLocalDynamicMeshData>* InMeshesDatas)
		: VerticesCount(InVerticesCount)
		, TriangleCount(InTriangleCount)
		, MeshesDatas(InMeshesDatas)
	{
	}

	virtual FMeshShapeGenerator& Generate() override
	{
		SetBufferSizes(VerticesCount, TriangleCount, VerticesCount, TriangleCount);

		int32 VertexIndex = 0;
		int32 FaceIndex = 0;
		for (auto MeshIndex = MeshesDatas->Num() - 1; MeshIndex >= 0; --MeshIndex)
		{
			const FLocalDynamicMeshData& MeshesData = (*MeshesDatas)[MeshIndex];
			for (const FIntVector4& Triangle : MeshesData.Triangles)
			{
				const FIntVector4 OffsetTriangle = Triangle + FIntVector4(VertexIndex);
				const UE::Geometry::FIndex3i Indices = FIntVector(OffsetTriangle);
				Triangles[FaceIndex] = Indices;
				TriangleUVs[FaceIndex] = Indices;
				TriangleNormals[FaceIndex] = Indices;
				TrianglePolygonIDs[FaceIndex] = OffsetTriangle.W;
				++FaceIndex;
			}
			for (const FLocalDynamicMeshData::FVertex& Vertex : MeshesData.Vertices)
			{
				Vertices[VertexIndex] = static_cast<FVector>(Vertex.Position);
				Normals[VertexIndex] = Vertex.Normal;
				NormalParentVertex[VertexIndex] = VertexIndex;
				UVs[VertexIndex] = Vertex.UV;
				UVParentVertex[VertexIndex] = VertexIndex;
				++VertexIndex;
			}
		}

		return *this;
	}
};

struct FPVMeshBuilder
{
	static void GenerateGeometryCollection(const FManagedArrayCollection& InSkeletonCollection, const FPVMeshBuilderParams& MeshBuilderParams,
	                                       FGeometryCollection& OutGeometryCollection);

	static void SetNjordPixelID(FGeometryCollection& OutGeometryCollection);

	static void GenerateDynamicMesh(FManagedArrayCollection& Collection, const FPVMeshBuilderParams& MeshBuilderParams,
	                                TObjectPtr<UDynamicMesh>& OutMesh);

	static void ExtractDisplacementData(const TObjectPtr<UTexture2D>& Texture, TArray<float>& OutValues);

private:
	static TSet<int32> CollectHardPoints(const PV::Facades::FBranchFacade& BranchFacade, const PV::Facades::FPointFacade& PointFacade,
	                                     const PV::Facades::FPlantFacade& PlantFacade);

	static TSet<int32> ComputePointGradients(const PV::Facades::FPointFacade& PointFacade, const FPVMeshBuilderParams& MeshBuilderParams,
	                                         const TSet<int32>& HardPoints, const float MaxPointScale, TArray<float>& OutMeshDivisionsGradients,
	                                         TArray<float>& OutDeltaModifiers);

	static void PerformPathSimplification(const PV::Facades::FBranchFacade& BranchFacade,
	                                      const PV::Facades::FPointFacade& PointFacade, const FPVMeshBuilderParams& MeshBuilderParams,
	                                      const TSet<int32>& HardPoints, const TArray<float>& DeltaModifiers, TSet<int32>& InOutPointsToRemove);

	static TArray<int32> ComputeMeshDivisions(const PV::Facades::FBranchFacade& BranchFacade, const FPVMeshBuilderParams& MeshBuilderParams,
	                                          const TArray<float>& MeshDivisionsGradients, const int32 PointCount);

	static void TriangulateRings(const TArray<int32>& PreviousIndices, const TArray<int32>& CurrentIndices, int32& InOutPolyGroupIndex,
	                             FLocalDynamicMeshData& OutMeshData);

	static float GetProfileMultiplier(const TArray<float>& InProfilePoints, const float ProfileUV_U);

	static TMap<int32, TArray<int32>> GetPointsIndicesToFoliageIndicesMap(const FManagedArrayCollection& Collection);

	static void GenerateBranchMeshData(const bool bPrimitiveIsTrunk, const int32 GenerationNumber, const TArray<int32>& PrimitivePoints,
	                                   const FDisplacementData& DisplacementData, const FPVMeshBuilderParams& MeshBuilderParams,
	                                   const TArray<int32>& TargetMeshDivisions, const FManagedArrayCollection& Collection,
	                                   FLocalDynamicMeshData& OutLocalMeshData);

	static void UpdateFoliagePivotPoints(const TSet<int32>& PointsToRemove, FManagedArrayCollection& OutCollection);

	static void GetLocalDynamicMeshData(FManagedArrayCollection& Collection, const FPVMeshBuilderParams& MeshBuilderParams,
	                                    TArray<FLocalDynamicMeshData>& MeshesData);
};
