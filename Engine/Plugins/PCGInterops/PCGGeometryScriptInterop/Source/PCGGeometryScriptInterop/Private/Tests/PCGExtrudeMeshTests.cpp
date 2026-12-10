// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGExtrudeMesh.h"
#include "Tests/PCGDynamicMeshTestHelpers.h"
#include "Tests/PCGTestsCommon.h"

#include "Data/PCGDynamicMeshData.h"
#include "UDynamicMesh.h"
#include "Algo/AllOf.h"
#include "DynamicMesh/DynamicMesh3.h"

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGExtrudeMeshTest, FPCGTestBaseClass, "Plugins.PCG.GeometryScriptInterop.ExtrudeMesh", PCGTestsCommon::TestFlags)

bool FPCGExtrudeMeshTest::RunTest(const FString& Parameters)
{
	using namespace PCGDynamicMeshTestHelpers;
	using UE::Geometry::FDynamicMesh3;

	// Runs the node on a 100cm box and returns a copy of the mesh it outputs, which is empty if it did not output one.
	auto Extrude = [](TFunctionRef<void(UPCGExtrudeMeshSettings&)> Configure) -> FDynamicMesh3
	{
		PCGTestsCommon::FTestData TestData;
		UPCGExtrudeMeshSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGExtrudeMeshSettings>(TestData);
		Configure(*Settings);

		FDynamicMesh3 Result;
		if (const UPCGDynamicMeshData* Output = Run(TestData, MakeBox()))
		{
			Result = Output->GetDynamicMesh()->GetMeshRef();
		}
		return Result;
	};

	auto TrianglesFacing = [](const FDynamicMesh3& Mesh, const FVector& Direction) -> TArray<int32>
	{
		TArray<int32> Triangles;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Mesh.GetTriNormal(TriangleID).Dot(Direction) > 0.99)
			{
				Triangles.Add(TriangleID);
			}
		}
		return Triangles;
	};

	auto HasBounds = [](const FDynamicMesh3& Mesh, const FBox& Expected) -> bool
	{
		return Mesh.TriangleCount() > 0 && static_cast<FBox>(Mesh.GetBounds()).Equals(Expected, UE_KINDA_SMALL_NUMBER);
	};

	const FDynamicMesh3 Box = MakeBox()->GetDynamicMesh()->GetMeshRef();
	const int32 NumBoxTriangles = Box.TriangleCount();
	const FBox BoxBounds = static_cast<FBox>(Box.GetBounds());
	const TArray<int32> BoxTop = TrianglesFacing(Box, FVector::UpVector);
	const TArray<int32> BoxFront = TrianglesFacing(Box, FVector::ForwardVector);
	UTEST_EQUAL("The box has two top triangles", BoxTop.Num(), 2);
	UTEST_EQUAL("The box has two front triangles", BoxFront.Num(), 2);

	const FPCGDynamicMeshSelection Top = { .Mode = EPCGDynamicMeshSelectionMode::NormalDirection, .Normal = FVector::UpVector };
	const FPCGDynamicMeshSelection Front = { .Mode = EPCGDynamicMeshSelectionMode::NormalDirection, .Normal = FVector::ForwardVector };
	const FPCGDynamicMeshSelection TopAndFront = { .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { Box.GetTriangleGroup(BoxTop[0]), Box.GetTriangleGroup(BoxFront[0]) } };

	// Extruding a region adds a wall of two triangles along each edge of its border. One side has four border edges, two adjacent sides have six.
	constexpr int32 NumWallTrianglesForOneSide = 4 * 2;
	constexpr int32 NumWallTrianglesForTwoSides = 6 * 2;

	{
		const FDynamicMesh3 Result = Extrude([&Top](UPCGExtrudeMeshSettings& Settings)
		{
			Settings.Selection = Top;
			Settings.Mode = EPCGExtrudeMeshMode::Linear;
			Settings.LinearOptions.Distance = 20.0f;
		});
		UTEST_EQUAL("Linear extrude adds a wall around the top", Result.TriangleCount(), NumBoxTriangles + NumWallTrianglesForOneSide);
		UTEST_TRUE("Linear extrude raises the top by the distance and moves nothing else", HasBounds(Result, FBox(BoxBounds.Min, BoxBounds.Max + FVector(0.0, 0.0, 20.0))));
	}

	{
		const FDynamicMesh3 Result = Extrude([&Top](UPCGExtrudeMeshSettings& Settings)
		{
			Settings.Selection = Top;
			Settings.Mode = EPCGExtrudeMeshMode::Linear;
			Settings.LinearOptions.Distance = -20.0f;
		});
		const TArray<int32> ResultTop = TrianglesFacing(Result, FVector::UpVector);
		UTEST_EQUAL("A negative linear extrude still adds a wall around the top", Result.TriangleCount(), NumBoxTriangles + NumWallTrianglesForOneSide);
		UTEST_TRUE("A negative linear extrude pushes the top into the box", ResultTop.Num() == 2 && Algo::AllOf(ResultTop, [&Result, &BoxBounds](int32 TriangleID)
		{
			return FMath::IsNearlyEqual(Result.GetTriCentroid(TriangleID).Z, BoxBounds.Max.Z - 20.0, UE_DOUBLE_KINDA_SMALL_NUMBER);
		}));
	}

	{
		const FDynamicMesh3 Result = Extrude([&Top](UPCGExtrudeMeshSettings& Settings)
		{
			Settings.Selection = Top;
			Settings.Mode = EPCGExtrudeMeshMode::Linear;
			Settings.LinearOptions.Distance = 20.0f;
			Settings.LinearOptions.Direction = FVector::ForwardVector;
		});
		UTEST_TRUE("Linear extrude follows the fixed direction, sliding the top sideways", HasBounds(Result, FBox(BoxBounds.Min, BoxBounds.Max + FVector(20.0, 0.0, 0.0))));
	}

	{
		const FDynamicMesh3 Result = Extrude([&Front](UPCGExtrudeMeshSettings& Settings)
		{
			Settings.Selection = Front;
			Settings.Mode = EPCGExtrudeMeshMode::Linear;
			Settings.LinearOptions.Distance = 20.0f;
			Settings.LinearOptions.DirectionMode = EGeometryScriptLinearExtrudeDirection::AverageFaceNormal;
		});
		UTEST_TRUE("Linear extrude along the average normal pushes the front out, ignoring the fixed direction", HasBounds(Result, FBox(BoxBounds.Min, BoxBounds.Max + FVector(20.0, 0.0, 0.0))));
	}

	// The two modes differ once the selection is not flat: Linear moves both sides up, Offset moves each side along its own normal.
	{
		const FDynamicMesh3 Result = Extrude([&TopAndFront](UPCGExtrudeMeshSettings& Settings)
		{
			Settings.Selection = TopAndFront;
			Settings.Mode = EPCGExtrudeMeshMode::Linear;
			Settings.LinearOptions.Distance = 20.0f;
		});
		UTEST_EQUAL("Linear extrude adds a wall around the top and front", Result.TriangleCount(), NumBoxTriangles + NumWallTrianglesForTwoSides);
		UTEST_TRUE("Linear extrude moves the top and front up, so the front stays in its plane", HasBounds(Result, FBox(BoxBounds.Min, BoxBounds.Max + FVector(0.0, 0.0, 20.0))));
	}

	{
		const FDynamicMesh3 Result = Extrude([&TopAndFront](UPCGExtrudeMeshSettings& Settings)
		{
			Settings.Selection = TopAndFront;
			Settings.Mode = EPCGExtrudeMeshMode::Offset;
			Settings.OffsetOptions.Distance = 20.0f;
		});
		UTEST_EQUAL("Offset extrude adds a wall around the top and front", Result.TriangleCount(), NumBoxTriangles + NumWallTrianglesForTwoSides);
		UTEST_TRUE("Offset extrude moves the top up and the front out by the distance", HasBounds(Result, FBox(BoxBounds.Min, BoxBounds.Max + FVector(20.0, 0.0, 20.0))));
	}

	// Each mode reads its own options.
	{
		auto ExtrudeTopWithBothDistances = [&Extrude, &Top](EPCGExtrudeMeshMode Mode) -> FDynamicMesh3
		{
			return Extrude([&Top, Mode](UPCGExtrudeMeshSettings& Settings)
			{
				Settings.Selection = Top;
				Settings.Mode = Mode;
				Settings.LinearOptions.Distance = 20.0f;
				Settings.OffsetOptions.Distance = 40.0f;
			});
		};
		UTEST_TRUE("Linear mode uses the linear distance", HasBounds(ExtrudeTopWithBothDistances(EPCGExtrudeMeshMode::Linear), FBox(BoxBounds.Min, BoxBounds.Max + FVector(0.0, 0.0, 20.0))));
		UTEST_TRUE("Offset mode uses the offset distance", HasBounds(ExtrudeTopWithBothDistances(EPCGExtrudeMeshMode::Offset), FBox(BoxBounds.Min, BoxBounds.Max + FVector(0.0, 0.0, 40.0))));
	}

	// With everything selected there is no border, so the box is turned into a shell: the moved copy outside and the original inside.
	{
		const FDynamicMesh3 Result = Extrude([](UPCGExtrudeMeshSettings& Settings)
		{
			Settings.Selection = { .Mode = EPCGDynamicMeshSelectionMode::All };
			Settings.Mode = EPCGExtrudeMeshMode::Offset;
			Settings.OffsetOptions.Distance = 20.0f;
		});
		UTEST_EQUAL("Offsetting the whole box keeps the original as the inside of a shell", Result.TriangleCount(), NumBoxTriangles * 2);
		UTEST_TRUE("Offsetting the whole box grows it by the distance on every side", HasBounds(Result, BoxBounds.ExpandBy(20.0)));
	}

	{
		const FDynamicMesh3 Result = Extrude([](UPCGExtrudeMeshSettings& Settings)
		{
			Settings.Selection = { .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { 999 } };
			Settings.Mode = EPCGExtrudeMeshMode::Linear;
			Settings.LinearOptions.Distance = 20.0f;
		});
		UTEST_EQUAL("An empty selection adds no triangles", Result.TriangleCount(), NumBoxTriangles);
		UTEST_TRUE("An empty selection leaves the box where it was", HasBounds(Result, BoxBounds));
	}

	return true;
}

#endif // WITH_EDITOR
