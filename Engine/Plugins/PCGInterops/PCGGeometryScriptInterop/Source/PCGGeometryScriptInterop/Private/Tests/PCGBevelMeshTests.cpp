// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGBevelMesh.h"
#include "Tests/PCGDynamicMeshTestHelpers.h"
#include "Tests/PCGTestsCommon.h"

#include "Data/PCGDynamicMeshData.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGBevelMeshTest, FPCGTestBaseClass, "Plugins.PCG.GeometryScriptInterop.BevelMesh", PCGTestsCommon::TestFlags)

bool FPCGBevelMeshTest::RunTest(const FString& Parameters)
{
	using namespace PCGDynamicMeshTestHelpers;
	using UE::Geometry::FDynamicMesh3;

	// Runs the node on a 100cm box and returns a copy of the mesh it outputs, which is empty if it did not output one.
	auto Bevel = [](TFunctionRef<void(UPCGBevelMeshSettings&)> Configure) -> FDynamicMesh3
	{
		PCGTestsCommon::FTestData TestData;
		UPCGBevelMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGBevelMeshSettings>(TestData);
		Configure(*Settings);

		FDynamicMesh3 Result;
		if (const UPCGDynamicMeshData* Output = Run(TestData, MakeBox()))
		{
			Result = Output->GetDynamicMesh()->GetMeshRef();
		}
		return Result;
	};

	const FDynamicMesh3 Box = MakeBox()->GetDynamicMesh()->GetMeshRef();
	const int32 NumBoxTriangles = Box.TriangleCount();
	const FBox BoxBounds = static_cast<FBox>(Box.GetBounds());

	auto GroupFacing = [&Box](const FVector& Direction) -> int32
	{
		for (const int32 TriangleID : Box.TriangleIndicesItr())
		{
			if (Box.GetTriNormal(TriangleID).Dot(Direction) > 0.99)
			{
				return Box.GetTriangleGroup(TriangleID);
			}
		}
		return INDEX_NONE;
	};

	const FVector Sides[] = { FVector::ForwardVector, FVector::BackwardVector, FVector::RightVector, FVector::LeftVector, FVector::UpVector, FVector::DownVector };

	// How far the surface is from the middle of the box edge between two sides. Zero while the edge is still there.
	auto DistanceFromEdge = [&BoxBounds](const FDynamicMesh3& Mesh, const FVector& SideA, const FVector& SideB) -> double
	{
		UE::Geometry::FDynamicMeshAABBTree3 Tree(&Mesh);
		double DistanceSquared = 0.0;
		Tree.FindNearestTriangle(BoxBounds.GetCenter() + (SideA + SideB) * BoxBounds.GetExtent(), DistanceSquared);
		return FMath::Sqrt(DistanceSquared);
	};

	// A chamfer cuts each beveled edge back to a flat face that starts Distance away on both sides, which leaves the surface Distance / sqrt(2) away
	// from where the edge was. Checks all twelve box edges.
	auto BeveledEdgesAre = [&Sides, &DistanceFromEdge](const FDynamicMesh3& Mesh, double Distance, TFunctionRef<bool(const FVector& SideA, const FVector& SideB)> IsBeveled) -> bool
	{
		if (Mesh.TriangleCount() == 0)
		{
			return false;
		}

		for (int32 IndexA = 0; IndexA < UE_ARRAY_COUNT(Sides); ++IndexA)
		{
			for (int32 IndexB = IndexA + 1; IndexB < UE_ARRAY_COUNT(Sides); ++IndexB)
			{
				const FVector& SideA = Sides[IndexA];
				const FVector& SideB = Sides[IndexB];
				if (SideA.Dot(SideB) != 0.0)
				{
					continue;
				}

				const double ExpectedDistance = IsBeveled(SideA, SideB) ? Distance / UE_DOUBLE_SQRT_2 : 0.0;
				if (!FMath::IsNearlyEqual(DistanceFromEdge(Mesh, SideA, SideB), ExpectedDistance, 0.01))
				{
					return false;
				}
			}
		}
		return true;
	};

	auto EveryEdge = [](const FVector&, const FVector&) { return true; };
	auto NoEdge = [](const FVector&, const FVector&) { return false; };

	// A chamfered box has its 6 sides, a quad along each of the 12 edges and a triangle at each of the 8 corners.
	constexpr int32 NumChamferedBoxTriangles = 6 * 2 + 12 * 2 + 8;

	{
		const FDynamicMesh3 Result = Bevel([](UPCGBevelMeshSettings& Settings)
		{
			Settings.BevelOptions.BevelDistance = 5.0f;
		});
		UTEST_EQUAL("The default settings chamfer every edge of the box", Result.TriangleCount(), NumChamferedBoxTriangles);
		UTEST_TRUE("The default settings cut every edge back by the bevel distance", BeveledEdgesAre(Result, 5.0, EveryEdge));
		UTEST_TRUE("A bevel stays inside the box and still reaches its sides", static_cast<FBox>(Result.GetBounds()).Equals(BoxBounds, UE_KINDA_SMALL_NUMBER));

		// Each corner is replaced by three vertices, each on one side of the box and the bevel distance away from the two others.
		UTEST_EQUAL("A chamfer replaces each corner with three vertices", Result.VertexCount(), 8 * 3);
		for (const int32 VertexID : Result.VertexIndicesItr())
		{
			const FVector ToMin = Result.GetVertex(VertexID) - BoxBounds.Min;
			const FVector ToMax = BoxBounds.Max - Result.GetVertex(VertexID);
			TArray<double, TInlineAllocator<3>> DistanceToSides = { FMath::Min(ToMin.X, ToMax.X), FMath::Min(ToMin.Y, ToMax.Y), FMath::Min(ToMin.Z, ToMax.Z) };
			DistanceToSides.Sort();
			UTEST_TRUE("Every vertex is on one side and the bevel distance away from two others",
				FMath::IsNearlyZero(DistanceToSides[0], 0.01) && FMath::IsNearlyEqual(DistanceToSides[1], 5.0, 0.01) && FMath::IsNearlyEqual(DistanceToSides[2], 5.0, 0.01));
		}
	}

	{
		const FDynamicMesh3 Result = Bevel([](UPCGBevelMeshSettings& Settings)
		{
			Settings.BevelOptions.BevelDistance = 12.0f;
		});
		UTEST_TRUE("A larger bevel distance cuts the edges back further", BeveledEdgesAre(Result, 12.0, EveryEdge));
	}

	{
		const FDynamicMesh3 Result = Bevel([](UPCGBevelMeshSettings& Settings)
		{
			Settings.Selection.SharpEdgeAngle = 120.0;
			Settings.BevelOptions.BevelDistance = 5.0f;
		});
		UTEST_EQUAL("With no edge sharp enough the mesh keeps its triangles", Result.TriangleCount(), NumBoxTriangles);
		UTEST_TRUE("With no edge sharp enough no edge is beveled", BeveledEdgesAre(Result, 5.0, NoEdge));
	}

	// Each added edge loop splits the quad along an edge once more, and a corner with N loops is a triangle split into (N + 1)^2.
	{
		constexpr int32 NumLoops = 3;
		auto BevelWithLoops = [&Bevel, NumLoops](float RoundWeight) -> FDynamicMesh3
		{
			return Bevel([RoundWeight, NumLoops](UPCGBevelMeshSettings& Settings)
			{
				Settings.BevelOptions.BevelDistance = 5.0f;
				Settings.BevelOptions.Subdivisions = NumLoops;
				Settings.BevelOptions.RoundWeight = RoundWeight;
			});
		};

		const FDynamicMesh3 Round = BevelWithLoops(1.0f);
		UTEST_EQUAL("Subdivisions add edge loops along the bevels and across the corners", Round.TriangleCount(), 6 * 2 + 12 * 2 * (NumLoops + 1) + 8 * (NumLoops + 1) * (NumLoops + 1));
		const double RoundDistanceFromEdge = DistanceFromEdge(Round, FVector::UpVector, FVector::ForwardVector);
		UTEST_TRUE("A round bevel bulges past the flat chamfer without reaching the edge", RoundDistanceFromEdge > 0.1 && RoundDistanceFromEdge < 5.0 / UE_DOUBLE_SQRT_2 - 0.1);
		UTEST_TRUE("A round bevel stays inside the box and still reaches its sides", static_cast<FBox>(Round.GetBounds()).Equals(BoxBounds, UE_KINDA_SMALL_NUMBER));

		const FDynamicMesh3 Flat = BevelWithLoops(0.0f);
		UTEST_EQUAL("The round weight does not change the number of triangles", Flat.TriangleCount(), Round.TriangleCount());
		UTEST_TRUE("Without round weight the subdivided bevel is a flat chamfer", BeveledEdgesAre(Flat, 5.0, EveryEdge));
	}

	// The bevel mode decides which edges a triangle selection turns into. Here the selection is the top and the front of the box.
	{
		const int32 TopGroupID = GroupFacing(FVector::UpVector);
		const int32 FrontGroupID = GroupFacing(FVector::ForwardVector);
		UTEST_TRUE("The top and the front are different PolyGroups", TopGroupID != INDEX_NONE && FrontGroupID != INDEX_NONE && TopGroupID != FrontGroupID);

		auto BevelTopAndFront = [&Bevel, TopGroupID, FrontGroupID](EGeometryScriptMeshBevelSelectionMode BevelMode) -> FDynamicMesh3
		{
			return Bevel([BevelMode, TopGroupID, FrontGroupID](UPCGBevelMeshSettings& Settings)
			{
				Settings.Selection = { .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { TopGroupID, FrontGroupID } };
				Settings.BevelMode = BevelMode;
				Settings.BevelOptions.BevelDistance = 5.0f;
			});
		};

		auto IsSelected = [](const FVector& Side) { return Side == FVector::UpVector || Side == FVector::ForwardVector; };
		auto TouchesSelection = [&IsSelected](const FVector& SideA, const FVector& SideB) { return IsSelected(SideA) || IsSelected(SideB); };
		auto IsBorderOfSelection = [&IsSelected](const FVector& SideA, const FVector& SideB) { return IsSelected(SideA) != IsSelected(SideB); };
		auto IsInsideSelection = [&IsSelected](const FVector& SideA, const FVector& SideB) { return IsSelected(SideA) && IsSelected(SideB); };

		const FDynamicMesh3 SelectedEdges = BevelTopAndFront(EGeometryScriptMeshBevelSelectionMode::SelectedEdges);
		const FDynamicMesh3 AllPolyGroupEdges = BevelTopAndFront(EGeometryScriptMeshBevelSelectionMode::AllPolygroupEdges);
		UTEST_TRUE("Selected Edges bevels every box edge of the selected sides", BeveledEdgesAre(SelectedEdges, 5.0, TouchesSelection));
		UTEST_TRUE("All PolyGroup Edges bevels every border of the selected PolyGroups", BeveledEdgesAre(AllPolyGroupEdges, 5.0, TouchesSelection));
		UTEST_TRUE("Selected Edges also bevels the diagonals inside the selected sides, which are not PolyGroup borders", SelectedEdges.TriangleCount() > AllPolyGroupEdges.TriangleCount());

		UTEST_TRUE("Triangle Area bevels the border of the selection and not the edge inside it", BeveledEdgesAre(BevelTopAndFront(EGeometryScriptMeshBevelSelectionMode::TriangleArea), 5.0, IsBorderOfSelection));
		UTEST_TRUE("Shared PolyGroup Edges bevels only the edge between the two selected PolyGroups", BeveledEdgesAre(BevelTopAndFront(EGeometryScriptMeshBevelSelectionMode::SharedPolygroupEdges), 5.0, IsInsideSelection));
	}

	// The new faces get the material ID from the options, and the sides keep theirs.
	{
		constexpr int32 BevelMaterialID = 3;
		const FDynamicMesh3 Result = Bevel([BevelMaterialID](UPCGBevelMeshSettings& Settings)
		{
			Settings.BevelOptions.BevelDistance = 5.0f;
			Settings.BevelOptions.SetMaterialID = BevelMaterialID;
		});

		int32 NumBevelMaterialTriangles = 0;
		int32 NumOriginalMaterialTriangles = 0;
		if (Result.HasAttributes() && Result.Attributes()->HasMaterialID())
		{
			for (const int32 TriangleID : Result.TriangleIndicesItr())
			{
				const int32 MaterialID = Result.Attributes()->GetMaterialID()->GetValue(TriangleID);
				NumBevelMaterialTriangles += MaterialID == BevelMaterialID ? 1 : 0;
				NumOriginalMaterialTriangles += MaterialID == 0 ? 1 : 0;
			}
		}
		UTEST_EQUAL("The bevel faces get the material ID from the options", NumBevelMaterialTriangles, NumChamferedBoxTriangles - NumBoxTriangles);
		UTEST_EQUAL("The sides of the box keep their material ID", NumOriginalMaterialTriangles, NumBoxTriangles);
	}

	return true;
}

#endif // WITH_EDITOR
