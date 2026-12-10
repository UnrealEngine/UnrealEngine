// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshUVFunctions.h"
#include "Misc/AutomationTest.h"
#include "UDynamicMesh.h"

namespace UE::GeometryScriptTests::UVRepackTestLocals
{

struct FIsland
{
	TArray<int32> Vertices;
	TArray<int32> Triangles;
};

// Two rectangles that meet only at the origin vertex, sharing its UV element. Each is tilted so
// orienting it requires a rotation.
UDynamicMesh* MakeSharedCornerIslands(TArray<FIsland>& IslandsOut)
{
	using namespace UE::Geometry;

	UDynamicMesh* const Mesh = NewObject<UDynamicMesh>();
	Mesh->EditMesh([&IslandsOut](FDynamicMesh3& EditMesh)
	{
		EditMesh.EnableAttributes();
		FDynamicMeshUVOverlay* const UVOverlay = EditMesh.Attributes()->GetUVLayer(0);

		const int32 SharedVertex = EditMesh.AppendVertex(FVector3d::ZeroVector);
		const int32 SharedElement = UVOverlay->AppendElement(FVector2f::ZeroVector);

		struct FRectangle
		{
			double Length;
			double Width;
			double AngleDegrees;
		};
		const FRectangle Rectangles[2] = { { 4.0, 1.0, 30.0 }, { 3.0, 0.5, -130.0 } };

		for (const FRectangle& Rectangle : Rectangles)
		{
			const double AngleRadians = FMathd::DegToRad * Rectangle.AngleDegrees;
			const FVector3d Axis(FMathd::Cos(AngleRadians), FMathd::Sin(AngleRadians), 0);
			const FVector3d Normal(-Axis.Y, Axis.X, 0);
			const FVector3d Corners[3] = {
				Rectangle.Length * Axis,
				Rectangle.Length * Axis + Rectangle.Width * Normal,
				Rectangle.Width * Normal };

			FIsland& Island = IslandsOut.AddDefaulted_GetRef();
			Island.Vertices.Add(SharedVertex);
			TArray<int32> Elements = { SharedElement };
			for (const FVector3d& Corner : Corners)
			{
				Island.Vertices.Add(EditMesh.AppendVertex(Corner));
				Elements.Add(UVOverlay->AppendElement(FVector2f(float(Corner.X), float(Corner.Y))));
			}

			const FIndex3i TriangleCorners[2] = { FIndex3i(0, 1, 2), FIndex3i(0, 2, 3) };
			for (const FIndex3i& TriangleCorner : TriangleCorners)
			{
				const int32 TriangleID = EditMesh.AppendTriangle(
					Island.Vertices[TriangleCorner.A], Island.Vertices[TriangleCorner.B], Island.Vertices[TriangleCorner.C]);
				UVOverlay->SetTriangle(TriangleID,
					FIndex3i(Elements[TriangleCorner.A], Elements[TriangleCorner.B], Elements[TriangleCorner.C]));
				Island.Triangles.Add(TriangleID);
			}
		}
	});
	return Mesh;
}

// Max relative spread of UV-to-3D distance ratios over all corner pairs; zero for a similarity transform
double SimilarityError(const UE::Geometry::FDynamicMesh3& Mesh, const FIsland& Island)
{
	using namespace UE::Geometry;

	const FDynamicMeshUVOverlay* const UVOverlay = Mesh.Attributes()->GetUVLayer(0);
	TMap<int32, FVector2f> VertexUVs;
	for (const int32 TriangleID : Island.Triangles)
	{
		const FIndex3i Vertices = Mesh.GetTriangle(TriangleID);
		const FIndex3i Elements = UVOverlay->GetTriangle(TriangleID);
		for (int32 CornerIndex = 0; CornerIndex < 3; ++CornerIndex)
		{
			const FVector2f UV = UVOverlay->GetElement(Elements[CornerIndex]);
			if (const FVector2f* const ExistingUV = VertexUVs.Find(Vertices[CornerIndex]))
			{
				// Two UVs for one vertex inside an island is a tear
				if (*ExistingUV != UV)
				{
					return TNumericLimits<double>::Max();
				}
			}
			else
			{
				VertexUVs.Add(Vertices[CornerIndex], UV);
			}
		}
	}

	TArray<double> Ratios;
	for (int32 First = 0; First < Island.Vertices.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Island.Vertices.Num(); ++Second)
		{
			const int32 VertexA = Island.Vertices[First];
			const int32 VertexB = Island.Vertices[Second];
			const double Distance3D = Distance(Mesh.GetVertex(VertexA), Mesh.GetVertex(VertexB));
			const double DistanceUV = Distance(FVector2d(VertexUVs[VertexA]), FVector2d(VertexUVs[VertexB]));
			Ratios.Add(DistanceUV / Distance3D);
		}
	}

	double MeanRatio = 0;
	for (const double Ratio : Ratios)
	{
		MeanRatio += Ratio / double(Ratios.Num());
	}
	double MaxDeviation = 0;
	for (const double Ratio : Ratios)
	{
		MaxDeviation = FMathd::Max(MaxDeviation, FMathd::Abs(Ratio - MeanRatio));
	}
	return MaxDeviation / MeanRatio;
}

} // namespace UE::GeometryScriptTests::UVRepackTestLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeometryScriptRepackUVsSharedCornerTest,
	"GeometryScript.UVs.RepackMeshUVs.IslandsSharingAVertexKeepTheirShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeometryScriptRepackUVsSharedCornerTest::RunTest(const FString& Parameters)
{
	using namespace UE::GeometryScriptTests::UVRepackTestLocals;

	for (const bool bOptimizeIslandRotation : { true, false })
	{
		TArray<FIsland> Islands;
		UDynamicMesh* const Mesh = MakeSharedCornerIslands(Islands);

		UGeometryScriptDebug* const Debug = NewObject<UGeometryScriptDebug>();
		FGeometryScriptRepackUVsOptions Options;
		Options.TargetImageWidth = 128;
		Options.bOptimizeIslandRotation = bOptimizeIslandRotation;
		UGeometryScriptLibrary_MeshUVFunctions::RepackMeshUVs(Mesh, 0, Options, Debug);
		UTEST_EQUAL("No errors were reported", Debug->Messages.Num(), 0);

		Mesh->ProcessMesh([this, &Islands, bOptimizeIslandRotation](const UE::Geometry::FDynamicMesh3& ReadMesh)
		{
			for (const FIsland& Island : Islands)
			{
				const double Error = SimilarityError(ReadMesh, Island);
				TestTrue(FString::Printf(TEXT("Island keeps its shape (rotation %d, error %g)"), bOptimizeIslandRotation, Error),
					Error < 1.e-4);
			}
		});
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
