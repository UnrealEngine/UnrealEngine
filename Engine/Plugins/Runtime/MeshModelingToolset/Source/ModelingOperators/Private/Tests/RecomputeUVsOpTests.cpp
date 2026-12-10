// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Misc/AutomationTest.h"
#include "ParameterizationOps/RecomputeUVsOp.h"

namespace UE::ModelingOperatorsTests::RecomputeUVsTestLocals
{

using namespace UE::Geometry;

struct FIsland
{
	TArray<int32> Vertices;
	TArray<int32> Triangles;
};

// Two tilted rectangles that meet only at the origin vertex and share its UV element
TSharedPtr<FDynamicMesh3, ESPMode::ThreadSafe> MakeSharedCornerIslands(TArray<FIsland>& IslandsOut)
{
	TSharedPtr<FDynamicMesh3, ESPMode::ThreadSafe> Mesh = MakeShared<FDynamicMesh3, ESPMode::ThreadSafe>();
	Mesh->EnableAttributes();
	FDynamicMeshUVOverlay* const UVOverlay = Mesh->Attributes()->GetUVLayer(0);

	const int32 SharedVertex = Mesh->AppendVertex(FVector3d::ZeroVector);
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
			Island.Vertices.Add(Mesh->AppendVertex(Corner));
			Elements.Add(UVOverlay->AppendElement(FVector2f(float(Corner.X), float(Corner.Y))));
		}

		const FIndex3i TriangleCorners[2] = { FIndex3i(0, 1, 2), FIndex3i(0, 2, 3) };
		for (const FIndex3i& TriangleCorner : TriangleCorners)
		{
			const int32 TriangleID = Mesh->AppendTriangle(
				Island.Vertices[TriangleCorner.A], Island.Vertices[TriangleCorner.B], Island.Vertices[TriangleCorner.C]);
			UVOverlay->SetTriangle(TriangleID,
				FIndex3i(Elements[TriangleCorner.A], Elements[TriangleCorner.B], Elements[TriangleCorner.C]));
			Island.Triangles.Add(TriangleID);
		}
	}
	return Mesh;
}

// Max relative spread of UV-to-3D distance ratios over all corner pairs; zero for a similarity transform
double SimilarityError(const FDynamicMesh3& Mesh, const FIsland& Island)
{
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

} // namespace UE::ModelingOperatorsTests::RecomputeUVsTestLocals


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecomputeUVsOpSharedCornerTest,
	"MeshModeling.RecomputeUVsOp.ExistingIslandsSharingAVertexKeepTheirShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRecomputeUVsOpSharedCornerTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;
	using namespace UE::ModelingOperatorsTests::RecomputeUVsTestLocals;

	const ERecomputeUVsUnwrapType UnwrapTypes[] = {
		ERecomputeUVsUnwrapType::ExpMap, ERecomputeUVsUnwrapType::ConformalFreeBoundary, ERecomputeUVsUnwrapType::SpectralConformal };

	for (const ERecomputeUVsUnwrapType UnwrapType : UnwrapTypes)
	{
		for (const bool bPackUVs : { false, true })
		{
			TArray<FIsland> Islands;
			FRecomputeUVsOp Op;
			Op.InputMesh = MakeSharedCornerIslands(Islands);
			Op.IslandMode = ERecomputeUVsIslandMode::UVIslands;
			Op.UnwrapType = UnwrapType;
			Op.bAutoRotate = true;
			Op.bNormalizeAreas = true;
			Op.bPackUVs = bPackUVs;
			Op.CalculateResult(nullptr);
			UTEST_TRUE("Operator succeeded", Op.GetResultInfo().Result == EGeometryResultType::Success);

			const TUniquePtr<FDynamicMesh3> Result = Op.ExtractResult();
			UTEST_TRUE("Operator produced a mesh", Result.IsValid());
			for (int32 IslandIndex = 0; IslandIndex < Islands.Num(); ++IslandIndex)
			{
				const double Error = SimilarityError(*Result, Islands[IslandIndex]);
				TestTrue(FString::Printf(TEXT("Island %d keeps its shape (unwrap %d, pack %d, error %g)"),
					IslandIndex, int32(UnwrapType), bPackUVs, Error), Error < 1.e-3);
			}
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
