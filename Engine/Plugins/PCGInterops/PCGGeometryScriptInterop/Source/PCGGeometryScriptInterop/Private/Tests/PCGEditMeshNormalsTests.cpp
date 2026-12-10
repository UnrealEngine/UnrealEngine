// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGEditMeshNormals.h"
#include "Tests/PCGDynamicMeshTestHelpers.h"
#include "Tests/PCGTestsCommon.h"

#include "Data/PCGDynamicMeshData.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGEditMeshNormalsTest, FPCGTestBaseClass, "Plugins.PCG.GeometryScriptInterop.EditMeshNormals", PCGTestsCommon::TestFlags)

bool FPCGEditMeshNormalsTest::RunTest(const FString& Parameters)
{
	using namespace PCGDynamicMeshTestHelpers;
	using UE::Geometry::FDynamicMesh3;
	using UE::Geometry::FDynamicMeshNormalOverlay;
	using UE::Geometry::FIndex3i;

	// Runs the node on Input and returns a copy of the mesh it outputs, which is empty if it did not output one.
	auto EditNormals = [](UPCGDynamicMeshData* Input, TFunctionRef<void(UPCGEditMeshNormalsSettings&)> Configure) -> FDynamicMesh3
	{
		PCGTestsCommon::FTestData TestData;
		UPCGEditMeshNormalsSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGEditMeshNormalsSettings>(TestData);
		Configure(*Settings);

		FDynamicMesh3 Result;
		if (const UPCGDynamicMeshData* Output = Run(TestData, Input))
		{
			Result = Output->GetDynamicMesh()->GetMeshRef();
		}
		return Result;
	};

	auto AllTriangles = [](const FDynamicMesh3& Mesh) -> TArray<int32>
	{
		TArray<int32> Triangles;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			Triangles.Add(TriangleID);
		}
		return Triangles;
	};

	// The triangles of the top of the box. Found by position, so that it still works once they are flipped.
	auto TopTriangles = [](const FDynamicMesh3& Mesh) -> TArray<int32>
	{
		const double TopZ = Mesh.GetBounds().Max.Z;
		TArray<int32> Triangles;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (FMath::IsNearlyEqual(Mesh.GetTriCentroid(TriangleID).Z, TopZ, UE_DOUBLE_KINDA_SMALL_NUMBER))
			{
				Triangles.Add(TriangleID);
			}
		}
		return Triangles;
	};

	auto OtherTriangles = [&AllTriangles](const FDynamicMesh3& Mesh, const TArray<int32>& Excluded) -> TArray<int32>
	{
		return AllTriangles(Mesh).FilterByPredicate([&Excluded](int32 TriangleID) { return !Excluded.Contains(TriangleID); });
	};

	// Whether the three corners of each of the triangles have the normal that Expected gives for that triangle and corner.
	auto CornerNormalsAre = [](const FDynamicMesh3& Mesh, const TArray<int32>& Triangles, TFunctionRef<FVector(int32 TriangleID, int32 Corner)> Expected) -> bool
	{
		if (Triangles.IsEmpty() || !Mesh.HasAttributes())
		{
			return false;
		}

		const FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
		for (const int32 TriangleID : Triangles)
		{
			const FIndex3i Elements = Normals->GetTriangle(TriangleID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (!FVector(Normals->GetElement(Elements[Corner])).Equals(Expected(TriangleID, Corner), UE_KINDA_SMALL_NUMBER))
				{
					return false;
				}
			}
		}
		return true;
	};

	auto NumNormals = [](const FDynamicMesh3& Mesh) -> int32
	{
		return Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryNormals()->ElementCount() : INDEX_NONE;
	};

	auto NumHardEdges = [](const FDynamicMesh3& Mesh) -> int32
	{
		if (!Mesh.HasAttributes())
		{
			return INDEX_NONE;
		}

		int32 NumEdges = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			NumEdges += Mesh.Attributes()->PrimaryNormals()->IsSeamEdge(EdgeID) ? 1 : 0;
		}
		return NumEdges;
	};

	auto NumTrianglesFacingInward = [](const FDynamicMesh3& Mesh) -> int32
	{
		const FVector Center = Mesh.GetBounds().Center();
		int32 NumTriangles = 0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			NumTriangles += Mesh.GetTriNormal(TriangleID).Dot(Mesh.GetTriCentroid(TriangleID) - Center) < 0.0 ? 1 : 0;
		}
		return NumTriangles;
	};

	// A box starts with a hard edge along each of its 12 edges, so each of its 6 sides has its own 4 normals. Smooth, it has one normal per vertex.
	constexpr int32 NumBoxEdges = 12;
	constexpr int32 NumBoxVertices = 8;
	constexpr int32 NumBoxTriangles = 12;
	constexpr int32 NumNormalsPerSide = 6 * 4;

	const FDynamicMesh3 Box = MakeBox()->GetDynamicMesh()->GetMeshRef();
	UTEST_EQUAL("The box has 12 triangles", Box.TriangleCount(), NumBoxTriangles);
	UTEST_EQUAL("The box starts with one normal per corner of each side", NumNormals(Box), NumNormalsPerSide);
	UTEST_EQUAL("The box starts with a hard edge along each of its edges", NumHardEdges(Box), NumBoxEdges);
	UTEST_EQUAL("The box has two top triangles", TopTriangles(Box).Num(), 2);

	// These read the positions of the box, which no operation changes. Flip reverses triangles, so its checks do not use them.
	auto FaceNormal = [&Box](int32 TriangleID, int32 Corner) -> FVector
	{
		return Box.GetTriNormal(TriangleID);
	};

	// The smooth normal of a box corner points away from the center, since the three sides around it weigh the same.
	auto AwayFromCenter = [&Box](int32 TriangleID, int32 Corner) -> FVector
	{
		return (Box.GetVertex(Box.GetTriangle(TriangleID)[Corner]) - Box.GetBounds().Center()).GetSafeNormal();
	};

	// A normal that is wrong for every triangle of the box, to tell the normals an operation recalculated from the ones it left alone.
	const FVector Stale = FVector(1.0, 2.0, 3.0).GetSafeNormal();
	auto StaleNormal = [&Stale](int32 TriangleID, int32 Corner) -> FVector
	{
		return Stale;
	};

	auto MakeStaleBox = [&Stale]() -> UPCGDynamicMeshData*
	{
		UPCGDynamicMeshData* Data = MakeBox();
		Data->GetMutableDynamicMesh()->EditMesh([&Stale](FDynamicMesh3& EditMesh)
		{
			FDynamicMeshNormalOverlay* Normals = EditMesh.Attributes()->PrimaryNormals();
			for (const int32 ElementID : Normals->ElementIndicesItr())
			{
				Normals->SetElement(ElementID, FVector3f(Stale));
			}
		});
		return Data;
	};

	auto MakeSmoothBox = []() -> UPCGDynamicMeshData*
	{
		UPCGDynamicMeshData* Data = MakeBox();
		UGeometryScriptLibrary_MeshNormalsFunctions::SetPerVertexNormals(Data->GetMutableDynamicMesh());
		return Data;
	};

	const FPCGDynamicMeshSelection Top = { .Mode = EPCGDynamicMeshSelectionMode::NormalDirection, .Normal = FVector::UpVector };
	const FPCGDynamicMeshSelection BoxEdges = { .Mode = EPCGDynamicMeshSelectionMode::SharpEdges, .SharpEdgeAngle = 20.0 };
	const FPCGDynamicMeshSelection Nothing = { .Mode = EPCGDynamicMeshSelectionMode::PolyGroupIDs, .PolyGroupIDs = { 999 } };

	UTEST_TRUE("The stale box has the stale normal everywhere", CornerNormalsAre(MakeStaleBox()->GetDynamicMesh()->GetMeshRef(), AllTriangles(Box), StaleNormal));
	UTEST_EQUAL("The smooth box has one normal per vertex", NumNormals(MakeSmoothBox()->GetDynamicMesh()->GetMeshRef()), NumBoxVertices);

	// Facet, Smooth and Split By Angle rebuild the whole mesh, whatever the selection is.
	{
		const FDynamicMesh3 Result = EditNormals(MakeStaleBox(), [&Nothing](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Facet;
			Settings.Selection = Nothing;
		});
		UTEST_EQUAL("Facet gives every triangle corner its own normal", NumNormals(Result), NumBoxTriangles * 3);
		UTEST_EQUAL("Facet makes every edge hard, including the diagonal of each side", NumHardEdges(Result), Result.EdgeCount());
		UTEST_TRUE("Facet sets every normal to the normal of its triangle", CornerNormalsAre(Result, AllTriangles(Result), FaceNormal));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeStaleBox(), [&Nothing](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Smooth;
			Settings.Selection = Nothing;
		});
		UTEST_EQUAL("Smooth shares one normal per vertex", NumNormals(Result), NumBoxVertices);
		UTEST_EQUAL("Smooth leaves no hard edge", NumHardEdges(Result), 0);
		UTEST_TRUE("Smooth points the normal of each corner of the box away from its center", CornerNormalsAre(Result, AllTriangles(Result), AwayFromCenter));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeStaleBox(), [&Nothing](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::SplitByAngle;
			Settings.SplitOptions.OpeningAngleDeg = 15.0f;
			Settings.Selection = Nothing;
		});
		UTEST_EQUAL("Split By Angle gives each side of the box its own four normals", NumNormals(Result), NumNormalsPerSide);
		UTEST_EQUAL("Split By Angle makes the box edges hard and not the diagonal of each side", NumHardEdges(Result), NumBoxEdges);
		UTEST_TRUE("Split By Angle sets every normal to the normal of its side", CornerNormalsAre(Result, AllTriangles(Result), FaceNormal));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeBox(), [](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::SplitByAngle;
			Settings.SplitOptions.OpeningAngleDeg = 120.0f;
		});
		UTEST_EQUAL("Split By Angle above the angle of the box edges leaves no hard edge", NumHardEdges(Result), 0);
		UTEST_EQUAL("Split By Angle above the angle of the box edges shares one normal per vertex", NumNormals(Result), NumBoxVertices);
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeSmoothBox(), [](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::SplitByAngle;
			Settings.SplitOptions.bSplitByOpeningAngle = false;
			Settings.SplitOptions.bSplitByFaceGroup = true;
		});
		UTEST_EQUAL("Split By Angle can split along the PolyGroup borders instead, which are the box edges", NumHardEdges(Result), NumBoxEdges);
	}

	// Recompute keeps the hard edges and only recalculates the normals of the selection.
	{
		const FDynamicMesh3 Result = EditNormals(MakeStaleBox(), [](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Recompute;
		});
		UTEST_EQUAL("Recompute keeps the hard edges", NumHardEdges(Result), NumBoxEdges);
		UTEST_TRUE("Recompute of everything fixes every normal", CornerNormalsAre(Result, AllTriangles(Result), FaceNormal));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeStaleBox(), [&Top](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Recompute;
			Settings.Selection = Top;
		});
		UTEST_TRUE("Recompute of the top fixes the normals of the top", CornerNormalsAre(Result, TopTriangles(Result), FaceNormal));
		UTEST_TRUE("Recompute of the top leaves the other normals alone", CornerNormalsAre(Result, OtherTriangles(Result, TopTriangles(Result)), StaleNormal));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeStaleBox(), [&Nothing](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Recompute;
			Settings.Selection = Nothing;
		});
		UTEST_TRUE("Recompute with an empty selection leaves every normal alone", CornerNormalsAre(Result, AllTriangles(Result), StaleNormal));
	}

	// Harden and Soften add and remove hard edges along the selected edges.
	{
		const FDynamicMesh3 Result = EditNormals(MakeSmoothBox(), [&BoxEdges](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::HardenSelectedEdges;
			Settings.Selection = BoxEdges;
		});
		UTEST_EQUAL("Harden makes the selected box edges hard", NumHardEdges(Result), NumBoxEdges);
		UTEST_TRUE("Harden recalculates the normals along the edges it made hard", CornerNormalsAre(Result, AllTriangles(Result), FaceNormal));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeSmoothBox(), [&Top](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::HardenSelectedEdges;
			Settings.Selection = Top;
		});
		UTEST_EQUAL("Harden of the top makes its four edges and its diagonal hard", NumHardEdges(Result), 5);
		UTEST_TRUE("Harden of the top gives the top its own normals", CornerNormalsAre(Result, TopTriangles(Result), FaceNormal));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeSmoothBox(), [&Nothing](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::HardenSelectedEdges;
			Settings.Selection = Nothing;
		});
		UTEST_EQUAL("Harden with an empty selection adds no hard edge", NumHardEdges(Result), 0);
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeBox(), [&BoxEdges](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::SoftenSelectedEdges;
			Settings.Selection = BoxEdges;
		});
		UTEST_EQUAL("Soften removes the selected hard edges", NumHardEdges(Result), 0);
		UTEST_EQUAL("Soften merges the normals across the edges it made soft", NumNormals(Result), NumBoxVertices);
		UTEST_TRUE("Soften recalculates the normals it merged", CornerNormalsAre(Result, AllTriangles(Result), AwayFromCenter));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeBox(), [&Nothing](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::SoftenSelectedEdges;
			Settings.Selection = Nothing;
		});
		UTEST_EQUAL("Soften with an empty selection removes no hard edge", NumHardEdges(Result), NumBoxEdges);
	}

	// Flip reverses the selected triangles and negates their normals.
	{
		const FDynamicMesh3 Result = EditNormals(MakeBox(), [&Top](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Flip;
			Settings.Selection = Top;
		});
		const TArray<int32> ResultTop = TopTriangles(Result);
		auto ResultFaceNormal = [&Result](int32 TriangleID, int32 Corner) -> FVector
		{
			return Result.GetTriNormal(TriangleID);
		};
		UTEST_EQUAL("Flip of the top reverses its two triangles and no other", NumTrianglesFacingInward(Result), 2);
		UTEST_TRUE("Flip of the top makes it face down", CornerNormalsAre(Result, ResultTop, [](int32, int32) { return FVector::DownVector; }));
		UTEST_TRUE("Flip of the top leaves the other normals alone", CornerNormalsAre(Result, OtherTriangles(Result, ResultTop), ResultFaceNormal));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeBox(), [](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Flip;
		});
		auto ResultFaceNormal = [&Result](int32 TriangleID, int32 Corner) -> FVector
		{
			return Result.GetTriNormal(TriangleID);
		};
		UTEST_EQUAL("Flip of everything reverses every triangle", NumTrianglesFacingInward(Result), NumBoxTriangles);
		UTEST_TRUE("Flip of everything negates every normal, which then matches its reversed triangle", CornerNormalsAre(Result, AllTriangles(Result), ResultFaceNormal));
	}

	{
		const FDynamicMesh3 Result = EditNormals(MakeBox(), [&Nothing](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Flip;
			Settings.Selection = Nothing;
		});
		UTEST_EQUAL("Flip with an empty selection still outputs the mesh", Result.TriangleCount(), NumBoxTriangles);
		UTEST_EQUAL("Flip with an empty selection reverses no triangle", NumTrianglesFacingInward(Result), 0);
	}

	// The weighting options reach the operations that recalculate normals. Without the angle weight, a side that meets a corner with two
	// triangles counts twice as much as a side that meets it with one, which tilts the smooth normal of that corner.
	{
		const FDynamicMesh3 Result = EditNormals(MakeBox(), [](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = EPCGEditMeshNormalsOperation::Smooth;
			Settings.CalculateOptions.bAngleWeighted = false;
		});
		UTEST_EQUAL("Smooth without the angle weight still shares one normal per vertex", NumNormals(Result), NumBoxVertices);
		UTEST_FALSE("Smooth without the angle weight tilts the normals of some corners", CornerNormalsAre(Result, AllTriangles(Result), AwayFromCenter));
	}

	{
		auto HasTangents = [&EditNormals](bool bComputeTangents) -> bool
		{
			const FDynamicMesh3 Result = EditNormals(MakeBox(), [bComputeTangents](UPCGEditMeshNormalsSettings& Settings)
			{
				Settings.Operation = EPCGEditMeshNormalsOperation::Facet;
				Settings.bComputeTangents = bComputeTangents;
			});
			return Result.HasAttributes() && Result.Attributes()->HasTangentSpace();
		};
		UTEST_FALSE("Tangents are not computed unless asked for", HasTangents(false));
		UTEST_TRUE("Compute Tangents adds tangents to the mesh", HasTangents(true));
	}

	{
		AddExpectedError(TEXT("Invalid normals operation"), EAutomationExpectedErrorFlags::Contains, 1);
		const FDynamicMesh3 Result = EditNormals(MakeStaleBox(), [](UPCGEditMeshNormalsSettings& Settings)
		{
			Settings.Operation = static_cast<EPCGEditMeshNormalsOperation>(255);
		});
		UTEST_TRUE("An invalid operation passes the mesh through unchanged", CornerNormalsAre(Result, AllTriangles(Result), StaleNormal));
	}

	return true;
}

#endif // WITH_EDITOR
