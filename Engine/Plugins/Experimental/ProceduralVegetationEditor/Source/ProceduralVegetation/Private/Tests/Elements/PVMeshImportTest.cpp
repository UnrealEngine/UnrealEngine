// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/PVTestsCommon.h"
#include "Helpers/PVMeshSkinning.h"
#include "Facades/PVAttributesNames.h"
#include "Utils/PVAttributes.h"

#include "GeometryCollection/ManagedArrayCollection.h"

namespace PVMeshImportTest
{
	const FName VertexPositionAttributeName(TEXT("Vertex"));

	// Mirrors the bind-pose snapshot and per-vertex bind attributes PVMeshImport produces,
	// without needing a real UStaticMesh asset.
	void BuildBoundMeshData(const FManagedArrayCollection& InSkeleton, const TArray<FVector3f>& InVertices, FManagedArrayCollection& OutMeshData)
	{
		OutMeshData.AddElements(InVertices.Num(), PV::GroupNames::VerticesGroup);
		TManagedArray<FVector3f>& VertexArray = OutMeshData.AddAttribute<FVector3f>(VertexPositionAttributeName, PV::GroupNames::VerticesGroup);
		for (int32 VertexIndex = 0; VertexIndex < InVertices.Num(); ++VertexIndex)
		{
			VertexArray[VertexIndex] = InVertices[VertexIndex];
		}

		TArray<PV::MeshSkinning::FSkeletonFrame> Frames;
		TMap<int32, int32> BudMap;
		PV::MeshSkinning::ComputeSkeletonFrames(InSkeleton, Frames, BudMap);
		PV::MeshSkinning::WriteBindPose(Frames, OutMeshData);
		PV::MeshSkinning::BindVertices(InSkeleton, Frames, InVertices, OutMeshData);
	}

	// Places one test vertex a fixed lateral distance from each skeleton point, so radial deformation is observable.
	TArray<FVector3f> MakeTestVertices(const FManagedArrayCollection& InSkeleton)
	{
		const PV::FPointPositionAttributeConstView Positions = PV::FPointPositionAttribute::FindAttribute(InSkeleton);
		TArray<FVector3f> Vertices;
		if (!Positions)
		{
			return Vertices;
		}
		for (int32 PointIndex = 0; PointIndex < Positions.Num(); ++PointIndex)
		{
			Vertices.Add(Positions[PointIndex] + FVector3f(5.0f, 3.0f, 0.0f));
		}
		return Vertices;
	}

	bool AllFinite(const TArray<FVector3f>& InValues)
	{
		for (const FVector3f& Value : InValues)
		{
			if (Value.ContainsNaN())
			{
				return false;
			}
		}
		return true;
	}
}

#define PV_MESHIMPORT_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(MeshImport, TestName)

// Deforming against the identical (unedited) skeleton must reconstruct the original vertices.
PV_MESHIMPORT_TEST(DeformIdentityRoundTrip)
{
	TSharedRef<FManagedArrayCollection> Skeleton = PVMockTreeCollection::CreateCollection();
	const TArray<FVector3f> Vertices = PVMeshImportTest::MakeTestVertices(*Skeleton);
	UTEST_TRUE("Have test vertices", Vertices.Num() > 0);

	FManagedArrayCollection MeshData;
	PVMeshImportTest::BuildBoundMeshData(*Skeleton, Vertices, MeshData);

	TArray<FVector3f> Positions = Vertices;
	TArray<FVector3f> Normals;
	Normals.Init(FVector3f::UpVector, Vertices.Num());

	const bool bDeformed = PV::MeshSkinning::DeformVertices(MeshData, *Skeleton, Positions, Normals);
	UTEST_TRUE("Deform ran", bDeformed);
	UTEST_TRUE("Positions finite", PVMeshImportTest::AllFinite(Positions));

	for (int32 VertexIndex = 0; VertexIndex < Vertices.Num(); ++VertexIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("Vertex %d unchanged under identity"), VertexIndex), Positions[VertexIndex].Equals(Vertices[VertexIndex], 0.5f));
	}
	return true;
}

// Translating every skeleton point should translate the mesh rigidly by the same offset.
PV_MESHIMPORT_TEST(DeformTranslation)
{
	TSharedRef<FManagedArrayCollection> Skeleton = PVMockTreeCollection::CreateCollection();
	const TArray<FVector3f> Vertices = PVMeshImportTest::MakeTestVertices(*Skeleton);

	FManagedArrayCollection MeshData;
	PVMeshImportTest::BuildBoundMeshData(*Skeleton, Vertices, MeshData);

	const FVector3f Offset(100.0f, -40.0f, 25.0f);
	FManagedArrayCollection Translated;
	Skeleton->CopyTo(&Translated);
	{
		PV::FPointPositionAttributeView Positions = PV::FPointPositionAttribute::GetAttribute(Translated);
		for (int32 PointIndex = 0; PointIndex < Positions.Num(); ++PointIndex)
		{
			Positions[PointIndex] = Positions[PointIndex] + Offset;
		}
	}

	TArray<FVector3f> DeformedPositions = Vertices;
	TArray<FVector3f> Normals;
	PV::MeshSkinning::DeformVertices(MeshData, Translated, DeformedPositions, Normals);
	UTEST_TRUE("Positions finite", PVMeshImportTest::AllFinite(DeformedPositions));

	for (int32 VertexIndex = 0; VertexIndex < Vertices.Num(); ++VertexIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("Vertex %d translated by offset"), VertexIndex), DeformedPositions[VertexIndex].Equals(Vertices[VertexIndex] + Offset, 1.0f));
	}
	return true;
}

// Doubling PointScale should push vertices radially outward (radial offset scales with PointScale).
PV_MESHIMPORT_TEST(DeformRadiusScaling)
{
	TSharedRef<FManagedArrayCollection> Skeleton = PVMockTreeCollection::CreateCollection();
	const TArray<FVector3f> Vertices = PVMeshImportTest::MakeTestVertices(*Skeleton);

	FManagedArrayCollection MeshData;
	PVMeshImportTest::BuildBoundMeshData(*Skeleton, Vertices, MeshData);

	FManagedArrayCollection Scaled;
	Skeleton->CopyTo(&Scaled);
	{
		PV::FPointScaleAttributeView Scales = PV::FPointScaleAttribute::GetAttribute(Scaled);
		for (int32 PointIndex = 0; PointIndex < Scales.Num(); ++PointIndex)
		{
			Scales[PointIndex] = FMath::Max(Scales[PointIndex], 1.0f) * 2.0f;
		}
	}

	TArray<FVector3f> ReferencePositions = Vertices;
	TArray<FVector3f> ReferenceNormals;
	PV::MeshSkinning::DeformVertices(MeshData, *Skeleton, ReferencePositions, ReferenceNormals);

	TArray<FVector3f> ScaledDeformedPositions = Vertices;
	TArray<FVector3f> Normals;
	PV::MeshSkinning::DeformVertices(MeshData, Scaled, ScaledDeformedPositions, Normals);
	UTEST_TRUE("Positions finite", PVMeshImportTest::AllFinite(ScaledDeformedPositions));

	// At least one vertex should move further from its reference (radial expansion) with larger scale.
	bool bAnyExpanded = false;
	for (int32 VertexIndex = 0; VertexIndex < Vertices.Num(); ++VertexIndex)
	{
		if ((ScaledDeformedPositions[VertexIndex] - ReferencePositions[VertexIndex]).Size() > 1.0f)
		{
			bAnyExpanded = true;
			break;
		}
	}
	UTEST_TRUE("Radius scaling moved geometry", bAnyExpanded);
	return true;
}

// Deforming against a skeleton with no matching BudNumbers (all points removed) must not crash or NaN;
// vertices fall back to their bind positions (graceful degradation).
PV_MESHIMPORT_TEST(DeformGracefulRemoval)
{
	TSharedRef<FManagedArrayCollection> Skeleton = PVMockTreeCollection::CreateCollection();
	const TArray<FVector3f> Vertices = PVMeshImportTest::MakeTestVertices(*Skeleton);

	FManagedArrayCollection MeshData;
	PVMeshImportTest::BuildBoundMeshData(*Skeleton, Vertices, MeshData);

	// Renumber every bud so none of the bound influences resolve in the "current" skeleton.
	FManagedArrayCollection Renumbered;
	Skeleton->CopyTo(&Renumbered);
	{
		PV::FPointBudNumberAttributeView BudNumbers = PV::FPointBudNumberAttribute::GetAttribute(Renumbered);
		for (int32 PointIndex = 0; PointIndex < BudNumbers.Num(); ++PointIndex)
		{
			BudNumbers[PointIndex] = BudNumbers[PointIndex] + 1000000;
		}
	}

	TArray<FVector3f> Positions = Vertices;
	TArray<FVector3f> Normals;
	PV::MeshSkinning::DeformVertices(MeshData, Renumbered, Positions, Normals);

	UTEST_TRUE("Positions finite after full removal", PVMeshImportTest::AllFinite(Positions));
	for (int32 VertexIndex = 0; VertexIndex < Vertices.Num(); ++VertexIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("Vertex %d kept at bind position"), VertexIndex), Positions[VertexIndex].Equals(Vertices[VertexIndex], 0.5f));
	}
	return true;
}

// The mock tree contains fused (parent-shared) branch roots. Frame computation must produce a valid,
// finite frame for every point without reading a fused child's point-0 raw value.
PV_MESHIMPORT_TEST(FusedFramesValid)
{
	TSharedRef<FManagedArrayCollection> Skeleton = PVMockTreeCollection::CreateCollection();

	TArray<PV::MeshSkinning::FSkeletonFrame> Frames;
	TMap<int32, int32> BudMap;
	PV::MeshSkinning::ComputeSkeletonFrames(*Skeleton, Frames, BudMap);

	const PV::FPointPositionAttributeConstView Positions = PV::FPointPositionAttribute::FindAttribute(*Skeleton);
	UTEST_TRUE("Have positions", (bool)Positions);
	UTEST_EQUAL("Frame per point", Frames.Num(), Positions.Num());

	for (int32 FrameIndex = 0; FrameIndex < Frames.Num(); ++FrameIndex)
	{
		const PV::MeshSkinning::FSkeletonFrame& Frame = Frames[FrameIndex];
		UTEST_TRUE(FString::Printf(TEXT("Frame %d valid"), FrameIndex), Frame.bValid);
		UTEST_TRUE(FString::Printf(TEXT("Frame %d tangent normalized"), FrameIndex), FMath::IsNearlyEqual(Frame.Tangent.Size(), 1.0f, 0.05f));
		UTEST_FALSE(FString::Printf(TEXT("Frame %d finite"), FrameIndex), Frame.Position.ContainsNaN() || Frame.Tangent.ContainsNaN() || Frame.Up.ContainsNaN());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
