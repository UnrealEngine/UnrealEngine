// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Math/IntVector.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSkinGeometry.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceDataBuilder.h"
#include "TattooBuilder/SurfaceData/CharacterTattooBuilderSurfaceGeometryBuilder.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceGeometryTests
{
	/** Saved surface data of the Fort config: InSurface "Body" with a body id, or "Face" with NAME_None. Null when it isn't there. */
	const UCharacterTattooBuilderSurfaceData* FindSavedSurfaceData(FName InSurface, FName InBodyId)
	{
		const UCharacterTattooBuilderConfig* Config = LoadObject<UCharacterTattooBuilderConfig>(nullptr,
			TEXT("/MetaHumanFortClass/TattooBuilderToolPack/DA_FortTattooBuilderConfig.DA_FortTattooBuilderConfig"), nullptr, LOAD_NoWarn | LOAD_Quiet);
		const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(InSurface) : nullptr;
		return Surface ? Surface->SurfaceData.FindRef(InBodyId).Get() : nullptr;
	}

	/** The skin meshes of the surface data skin geometry: 4 reference bodies (section 0) and the face archetype. */
	struct FReferenceMesh
	{
		const TCHAR* Label;
		const TCHAR* Path;
		/**
		 * TopologyRevision (Indices, UV0s, TriangleIds, RenderVertexIndices: what anchors key on), asserted exactly. Recorded on a
		 * Vulkan agent at r805217, equal on every agent so far.
		 */
		const TCHAR* TopologyRevision;
		/**
		 * Offline dump from this test's -TattooGeometryDumpDir output: revision, adjacency pairs, and ambiguous counts. The digest
		 * hashes render positions and normals, which DDC can produce differently on some agents (e.g. face 508b8f0b... instead
		 * of 2dc6a445... at r805201 with the same code), so these values are informational.
		 */
		const TCHAR* PrototypeRevision;
		int32 PrototypeAdjacentPairs;
		int32 PrototypeAmbiguous;
	};

	const FReferenceMesh ReferenceMeshes[] =
	{
		{ TEXT("m_med"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_M_MED_Body.SKM_M_MED_Body"),
			TEXT("f77d400b0bc3df5addef335cc3f8877910aeaeb6b8665d873e43532a65f1855c"), TEXT("62585302941910e1383e080cc6b8ba7ba71d33cfe43b97276e8c943effa65337"), 18843, 0 },
		{ TEXT("f_med"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_F_MED_Body.SKM_F_MED_Body"),
			TEXT("d2d84083ea80a3652193c42f2962bba9252d870477f51968a88b64aa229bddab"), TEXT("0fe073b7cf3478a8887cb7406b92de3fc0609adf20f4eb681d984a1f990b45d8"), 18843, 0 },
		{ TEXT("f_lrg"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_F_LRG_Body.SKM_F_LRG_Body"),
			TEXT("b33cbea52d5ba0d18f50c77787dffdf10dde34c13adf02ef5b3febc6f993a22f"), TEXT("52bfd9728f36ca0f31516e893217e425e5c927b2c8ee83f28d215634afc8bee5"), 18843, 0 },
		{ TEXT("m_lrg"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Body/SKM_M_LRG_Body.SKM_M_LRG_Body"),
			TEXT("52c7858e8596568d90cca5e9a9e353ab5fa2ce9d6edb4d4c795d76cfc7c46a4c"), TEXT("239d1e03969c4c913df9a52a088b41ff106581c14eb173ddf59255a7ba99d943"), 18843, 0 },
		{ TEXT("face"), TEXT("/MetaHumanFortClass/SkeletalMeshEditToolPack/Face/SKM_Fort_FaceArchetype.SKM_Fort_FaceArchetype"),
			TEXT("b3ecdf36ecd12e634f6539fa1cd259d4b22bf5c61dd5e175a1069c98a0963df1"), TEXT("94dcd986e4c69c7498ac89fed45a218a4e3a56378f5ac2b0b57675de0b8c7abd"), 8193, 0 },
	};

	/** Output folder of the tattoo tests (-TSBaselineDir= in the EMA runs). */
	FString GetOutputDir()
	{
		FString Dir;
		if (!FParse::Value(FCommandLine::Get(), TEXT("TSBaselineDir="), Dir))
		{
			Dir = FPaths::ProjectSavedDir() / TEXT("Automation/TattooBuilder");
		}
		IFileManager::Get().MakeDirectory(*Dir, /*Tree*/ true);
		return Dir;
	}

	/** Transient data holding raw vertices/triangles, as Build leaves them before FinalizeSkinGeometry. */
	UCharacterTattooBuilderSurfaceData* MakeRaw(TConstArrayView<FVector3f> InPositions, TConstArrayView<int32> InIndices, TConstArrayView<FVector2f> InUVs = {})
	{
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		Data->Positions = InPositions;
		for (int32 Vertex = 0; Vertex < InPositions.Num(); ++Vertex)
		{
			Data->Normals.Add(FVector3f(0.f, 0.f, 1.f));
			Data->UV0s.Add(InUVs.IsValidIndex(Vertex) ? InUVs[Vertex] : FVector2f(0.5f, 0.5f));
			Data->RenderVertexIndices.Add(Vertex);
		}
		Data->Indices = InIndices;
		for (int32 Triangle = 0; Triangle < InIndices.Num() / 3; ++Triangle)
		{
			Data->TriangleIds.Add(Triangle);
		}
		return Data;
	}

	bool IsAmbiguous(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, int32 InTriangle)
	{
		return (InData->TriangleFlags[InTriangle] & static_cast<uint8>(ECharacterTattooBuilderTriangleFlags::Ambiguous)) != 0;
	}

	FIntVector WeldKey(const FVector3f& InPosition)
	{
		const double Scale = FCharacterTattooBuilderSurfaceGeometryBuilder::WeldScale;
		return FIntVector(static_cast<int32>(FMath::RoundHalfToEven(double(InPosition.X) * Scale)), static_cast<int32>(FMath::RoundHalfToEven(double(InPosition.Y) * Scale)),
			static_cast<int32>(FMath::RoundHalfToEven(double(InPosition.Z) * Scale)));
	}

	/** Structural invariants of a finished geometry: array sizes, symmetric adjacency whose packed corners weld, boundary edges, components. */
	void CheckInvariants(FAutomationTestBase& InTest, const FString& InLabel, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
	{
		const int32 NumTriangles = InData->GetNumTriangles();
		const int32 NumVertices = InData->Positions.Num();
		const bool bVertexArraysAgree = InData->Normals.Num() == NumVertices && InData->UV0s.Num() == NumVertices
			&& InData->RenderVertexIndices.Num() == NumVertices;
		InTest.TestTrue(*FString::Printf(TEXT("%s: per-vertex arrays agree"), *InLabel), bVertexArraysAgree);
		const bool bTriangleArraysAgree = InData->TriangleIds.Num() == NumTriangles && InData->TriangleFlags.Num() == NumTriangles
			&& InData->ComponentIds.Num() == NumTriangles && InData->Adjacency.Num() == NumTriangles * 3 && InData->AdjacencyCorners.Num() == NumTriangles * 3;
		InTest.TestTrue(*FString::Printf(TEXT("%s: per-triangle arrays agree"), *InLabel), bTriangleArraysAgree);
		if (!bVertexArraysAgree || !bTriangleArraysAgree)
		{
			return;
		}

		int32 Asymmetric = 0;
		int32 Unwelded = 0;
		int32 CrossComponent = 0;
		for (int32 Edge = 0; Edge < InData->Adjacency.Num(); ++Edge)
		{
			const int32 Neighbour = InData->Adjacency[Edge];
			if (Neighbour == INDEX_NONE)
			{
				continue;
			}
			const int32 Triangle = Edge / 3;
			const int32 Corner = Edge % 3;
			const uint8 Packed = InData->AdjacencyCorners[Edge];
			const int32 MatchC = Packed & 3;
			const int32 MatchC1 = (Packed >> 2) & 3;
			Unwelded += (WeldKey(InData->Positions[InData->Indices[Triangle * 3 + Corner]]) != WeldKey(InData->Positions[InData->Indices[Neighbour * 3 + MatchC]])
				|| WeldKey(InData->Positions[InData->Indices[Triangle * 3 + (Corner + 1) % 3]]) != WeldKey(InData->Positions[InData->Indices[Neighbour * 3 + MatchC1]])) ? 1 : 0;
			// The neighbour's shared edge starts at whichever of its two corners comes first in its winding.
			const int32 BackEdge = (MatchC + 1) % 3 == MatchC1 ? MatchC : MatchC1;
			Asymmetric += InData->Adjacency[Neighbour * 3 + BackEdge] != Triangle ? 1 : 0;
			CrossComponent += InData->ComponentIds[Triangle] != InData->ComponentIds[Neighbour] ? 1 : 0;
		}
		InTest.TestEqual(*FString::Printf(TEXT("%s: adjacency is symmetric"), *InLabel), Asymmetric, 0);
		InTest.TestEqual(*FString::Printf(TEXT("%s: packed adjacency corners weld to the edge's corners"), *InLabel), Unwelded, 0);
		InTest.TestEqual(*FString::Printf(TEXT("%s: neighbours share a component"), *InLabel), CrossComponent, 0);

		int32 BadBoundary = 0;
		for (int32 Index = 0; Index < InData->BoundaryEdges.Num(); ++Index)
		{
			const FCharacterTattooBuilderBoundaryEdge& Edge = InData->BoundaryEdges[Index];
			BadBoundary += (Edge.Triangle < 0 || Edge.Triangle >= NumTriangles || Edge.Corner1 != (Edge.Corner0 + 1) % 3
				|| InData->Adjacency[Edge.Triangle * 3 + Edge.Corner0] != INDEX_NONE) ? 1 : 0;
			if (Index > 0)
			{
				const FCharacterTattooBuilderBoundaryEdge& Previous = InData->BoundaryEdges[Index - 1];
				BadBoundary += (Previous.Triangle > Edge.Triangle || (Previous.Triangle == Edge.Triangle && Previous.Corner0 >= Edge.Corner0)) ? 1 : 0;
			}
		}
		InTest.TestEqual(*FString::Printf(TEXT("%s: boundary edges are open, in triangle order"), *InLabel), BadBoundary, 0);
	}

	/** Distinct unordered neighbour pairs over welded edges (shared edges of one pair count once). */
	int32 CountAdjacentPairs(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
	{
		TSet<TPair<int32, int32>> Pairs;
		for (int32 Edge = 0; Edge < InData->Adjacency.Num(); ++Edge)
		{
			const int32 A = Edge / 3;
			const int32 B = InData->Adjacency[Edge];
			if (B != INDEX_NONE)
			{
				Pairs.Add(TPair<int32, int32>(FMath::Min(A, B), FMath::Max(A, B)));
			}
		}
		return Pairs.Num();
	}

	int32 CountAmbiguous(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
	{
		int32 Count = 0;
		for (int32 Triangle = 0; Triangle < InData->GetNumTriangles(); ++Triangle)
		{
			Count += IsAmbiguous(InData, Triangle) ? 1 : 0;
		}
		return Count;
	}

	/** Welded boundary edge keys of a surface (matching multi_surface._boundaries). */
	TSet<TPair<FIntVector, FIntVector>> BoundaryKeys(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
	{
		TSet<TPair<FIntVector, FIntVector>> Keys;
		for (const FCharacterTattooBuilderBoundaryEdge& Edge : InData->BoundaryEdges)
		{
			const FIntVector A = WeldKey(InData->Positions[InData->Indices[Edge.Triangle * 3 + Edge.Corner0]]);
			const FIntVector B = WeldKey(InData->Positions[InData->Indices[Edge.Triangle * 3 + Edge.Corner1]]);
			const bool bOrdered = A.X != B.X ? A.X < B.X : (A.Y != B.Y ? A.Y < B.Y : A.Z < B.Z);
			Keys.Add(bOrdered ? TPair<FIntVector, FIntVector>(A, B) : TPair<FIntVector, FIntVector>(B, A));
		}
		return Keys;
	}

	/** Boundary vertices (positions) of a surface. */
	TArray<FVector3f> BoundaryVertices(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData)
	{
		TSet<int32> Vertices;
		for (const FCharacterTattooBuilderBoundaryEdge& Edge : InData->BoundaryEdges)
		{
			Vertices.Add(InData->Indices[Edge.Triangle * 3 + Edge.Corner0]);
			Vertices.Add(InData->Indices[Edge.Triangle * 3 + Edge.Corner1]);
		}
		TArray<FVector3f> Result;
		for (const int32 Vertex : Vertices)
		{
			Result.Add(InData->Positions[Vertex]);
		}
		return Result;
	}

	bool BuildGeometry(TNotNull<const USkeletalMesh*> InMesh, TNotNull<UCharacterTattooBuilderSurfaceData*> OutData, FCharacterTattooBuilderSurfaceDataBuildReport& OutReport, FText& OutError,
		const FString& InDumpPath = FString())
	{
		FCharacterTattooBuilderSurfaceDataBuildOptions Options;
		Options.Body = InMesh;
		Options.bTransfer = false;
		Options.bGeometry = true;
		Options.DumpJsonPath = InDumpPath;
		return FCharacterTattooBuilderSurfaceDataBuilder::Build(Options, OutData, OutReport, OutError);
	}
}

/** Surface construction rules on synthetic data (welding across UV seams, degenerate/zero-area/non-manifold → ambiguous, components, revisions). */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderSurfaceGeometryRulesTest, "CharacterCreationTools.TattooBuilder.SurfaceData.GeometryRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderSurfaceGeometryRulesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo;
	using namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceGeometryTests;

	FCharacterTattooBuilderSkinGeometryStats Stats;
	FText Error;

	// 2 x 2 grid of 1 cm cells; the middle column is split in UV (duplicated vertices at the same positions), as on a UV seam.
	{
		TArray<FVector3f> Positions;
		TArray<FVector2f> UVs;
		TMap<FIntVector, int32> Ids;
		auto Vertex = [&](int32 InX, int32 InY, int32 InSide)
		{
			const FIntVector Key(InX, InY, InX == 1 ? InSide : 0);
			if (const int32* Found = Ids.Find(Key))
			{
				return *Found;
			}
			Positions.Add(FVector3f(float(InX), float(InY), 0.f));
			UVs.Add(FVector2f(0.4f * InX + (InX == 1 && InSide == 1 ? 0.1f : (InX > 1 ? 0.1f : 0.f)), 0.4f * InY));
			return Ids.Add(Key, Positions.Num() - 1);
		};
		TArray<int32> Indices;
		for (int32 Y = 0; Y < 2; ++Y)
		{
			for (int32 X = 0; X < 2; ++X)
			{
				const int32 Side = X;
				const int32 V00 = Vertex(X, Y, Side);
				const int32 V10 = Vertex(X + 1, Y, Side);
				const int32 V11 = Vertex(X + 1, Y + 1, Side);
				const int32 V01 = Vertex(X, Y + 1, Side);
				Indices.Append({ V00, V10, V11, V00, V11, V01 });
			}
		}
		UCharacterTattooBuilderSurfaceData* Grid = MakeRaw(Positions, Indices, UVs);
		if (TestTrue(*FString::Printf(TEXT("Grid finalizes (%s)"), *Error.ToString()), FinalizeSkinGeometry(Grid, TEXT("/Test/Grid.Grid"), Stats, Error)))
		{
			TestEqual(TEXT("Grid: the seam column has split vertices"), Grid->Positions.Num(), 12);
			TestEqual(TEXT("Grid: welded vertices"), Stats.WeldedVertices, 9);
			TestEqual(TEXT("Grid: interior welded edges (incl. across the UV seam)"), Stats.SharedEdges, 8);
			TestEqual(TEXT("Grid: open perimeter edges"), Grid->BoundaryEdges.Num(), 8);
			TestEqual(TEXT("Grid: one component across the UV seam"), Stats.Components, 1);
			TestEqual(TEXT("Grid: nothing ambiguous"), Stats.AmbiguousTriangles, 0);
			// Triangle 1 (cell 0,0 upper) edge 1 (V11 -> V01) has no neighbour; triangle 0 edge 2 (V11 -> V00) is shared with triangle 1 edge 0.
			TestEqual(TEXT("Grid: the cell diagonal joins its two triangles"), Grid->Adjacency[0 * 3 + 2], 1);
			TestEqual(TEXT("Grid: packed corners of the diagonal (neighbour corner 1 welds to corner 2, corner 0 to corner 0)"), int32(Grid->AdjacencyCorners[0 * 3 + 2]), 1 | (0 << 2));
			TestEqual(TEXT("Grid: triangle 0's right edge crosses the UV seam to cell (1, 0)"), Grid->Adjacency[0 * 3 + 1], 3);
			CheckInvariants(*this, TEXT("Grid"), Grid);
		}
	}

	// Degenerate welded edge: two corners .00004 cm apart round to the same weld key (a separate triangle stays usable).
	{
		UCharacterTattooBuilderSurfaceData* Data = MakeRaw({ FVector3f(0.f, 0.f, 0.f), FVector3f(0.00004f, 0.f, 0.f), FVector3f(0.f, 1.f, 0.f),
			FVector3f(3.f, 0.f, 0.f), FVector3f(4.f, 0.f, 0.f), FVector3f(3.f, 1.f, 0.f) }, { 0, 1, 2, 3, 4, 5 });
		if (TestTrue(TEXT("Degenerate edge finalizes"), FinalizeSkinGeometry(Data, TEXT("/Test/Degenerate.Degenerate"), Stats, Error)))
		{
			TestTrue(TEXT("A degenerate welded edge makes its triangle ambiguous"), IsAmbiguous(Data, 0));
			TestFalse(TEXT("A separate triangle stays usable"), IsAmbiguous(Data, 1));
			TestEqual(TEXT("Ambiguous count"), Stats.AmbiguousTriangles, 1);
		}
	}

	// A degenerate triangle contributes an edge only once, so its valid neighbour is not marked non-manifold.
	{
		UCharacterTattooBuilderSurfaceData* Data = MakeRaw({ FVector3f(0.f, 0.f, 0.f), FVector3f(0.f, 0.f, 0.f), FVector3f(1.f, 0.f, 0.f),
			FVector3f(0.f, 1.f, 0.f) }, { 0, 1, 2, 2, 0, 3 });
		if (TestTrue(TEXT("Degenerate neighbour finalizes"), FinalizeSkinGeometry(Data, TEXT("/Test/DegenerateNeighbour.DegenerateNeighbour"), Stats, Error)))
		{
			TestTrue(TEXT("The repeated-corner triangle is ambiguous"), IsAmbiguous(Data, 0));
			TestFalse(TEXT("Its valid neighbour is not ambiguous"), IsAmbiguous(Data, 1));
			TestEqual(TEXT("The repeated edge is not non-manifold"), Stats.NonManifoldEdges, 0);
			TestEqual(TEXT("The unique shared edge still links the triangles"), Data->Adjacency[1 * 3], 0);
		}
	}

	// CompareContent treats cyclic rotations with repeated vertex classes as the same winding.
	{
		UCharacterTattooBuilderSurfaceData* Existing = MakeRaw({ FVector3f(0.f, 0.f, 0.f), FVector3f(0.f, 0.f, 0.f), FVector3f(1.f, 0.f, 0.f) }, { 0, 1, 2 });
		UCharacterTattooBuilderSurfaceData* Built = MakeRaw({ FVector3f(0.f, 0.f, 0.f), FVector3f(0.f, 0.f, 0.f), FVector3f(1.f, 0.f, 0.f) }, { 0, 2, 1 });
		const FCharacterTattooBuilderSurfaceGeometryBuilder::FContentComparison Comparison =
			FCharacterTattooBuilderSurfaceGeometryBuilder::CompareContent(Existing, Built);
		TestTrue(TEXT("Repeated-class cyclic rotations compare as equivalent"), Comparison.bEquivalent);
	}

	// Zero area (collinear corners) is marked ambiguous by the builder.
	{
		UCharacterTattooBuilderSurfaceData* Data = MakeRaw({ FVector3f(0.f, 0.f, 0.f), FVector3f(1.f, 0.f, 0.f), FVector3f(2.f, 0.f, 0.f) }, { 0, 1, 2 });
		if (TestTrue(TEXT("Zero area finalizes"), FinalizeSkinGeometry(Data, TEXT("/Test/ZeroArea.ZeroArea"), Stats, Error)))
		{
			TestTrue(TEXT("A zero-area triangle is ambiguous"), IsAmbiguous(Data, 0));
			TestEqual(TEXT("Zero-area count"), Stats.ZeroAreaTriangles, 1);
		}
	}

	// Non-manifold: three triangles on one edge are all ambiguous and that edge joins nothing; a separate triangle is its own component.
	{
		UCharacterTattooBuilderSurfaceData* Data = MakeRaw({ FVector3f(0.f, 0.f, 0.f), FVector3f(1.f, 0.f, 0.f), FVector3f(0.f, 1.f, 0.f), FVector3f(0.f, -1.f, 0.f),
			FVector3f(0.f, 0.f, 1.f), FVector3f(5.f, 5.f, 5.f), FVector3f(6.f, 5.f, 5.f), FVector3f(5.f, 6.f, 5.f) }, { 0, 1, 2, 1, 0, 3, 0, 1, 4, 5, 6, 7 });
		if (TestTrue(TEXT("Non-manifold finalizes"), FinalizeSkinGeometry(Data, TEXT("/Test/NonManifold.NonManifold"), Stats, Error)))
		{
			TestTrue(TEXT("Every triangle on a non-manifold edge is ambiguous"), IsAmbiguous(Data, 0) && IsAmbiguous(Data, 1) && IsAmbiguous(Data, 2));
			TestFalse(TEXT("The separate triangle is not"), IsAmbiguous(Data, 3));
			TestEqual(TEXT("Non-manifold edges"), Stats.NonManifoldEdges, 1);
			TestEqual(TEXT("The non-manifold edge has no neighbour"), Data->Adjacency[0 * 3 + 0], INDEX_NONE);
			TestEqual(TEXT("Four components (nothing is adjacent)"), Stats.Components, 4);
			CheckInvariants(*this, TEXT("NonManifold"), Data);
		}
	}

	// The geometry digest matches Python's sha256(json.dumps([1, 'reference_cm', 0, mesh, ids, positions, normals, uv], sort_keys=True,
	// separators=(',', ':'))) over corner-expanded float32 values (Surface casts every component with float()).
	{
		const TArray<FVector3f> Positions = { FVector3f(0.f, 0.f, 0.f), FVector3f(10.1f, 0.f, 0.f), FVector3f(10.1f, 5.3f, 0.f), FVector3f(0.f, 5.3f, -0.7f) };
		const TArray<int32> Indices = { 0, 1, 2, 0, 2, 3 };
		const TArray<FVector2f> UVs = { FVector2f(0.f, 0.f), FVector2f(0.9f, 0.f), FVector2f(0.9f, 0.45f), FVector2f(0.f, 0.45f) };
		UCharacterTattooBuilderSurfaceData* Quad = MakeRaw(Positions, Indices, UVs);
		Quad->Normals[2] = FVector3f(0.6f, 0.f, 0.8f);
		Quad->TriangleIds = { 7, 11 };
		if (TestTrue(TEXT("Quad finalizes"), FinalizeSkinGeometry(Quad, TEXT("/Test/SKM_Quad.SKM_Quad"), Stats, Error)))
		{
			// python3 -I: positions (0,0,0) (f(10.1),0,0) (f(10.1),f(5.3),0) (0,f(5.3),f(-.7)), normals +Z except (f(.6),0,f(.8)) at vertex 2, ids [7, 11].
			TestEqual(TEXT("Offline revision equals the Python reference"), Quad->PrototypeRevision, FString(TEXT("0c7c266eff47ba00425543e6806cfc5b0faf296e66c8b55b21265fc37f97944f")));
			TestEqual(TEXT("Topology revision is a sha256"), Quad->TopologyRevision.Len(), 64);
			TestEqual(TEXT("Geometry revision is a sha256"), Quad->GeometryRevision.Len(), 64);

			UCharacterTattooBuilderSurfaceData* Moved = MakeRaw(Positions, Indices, UVs);
			Moved->Normals[2] = Quad->Normals[2];
			Moved->TriangleIds = Quad->TriangleIds;
			Moved->Positions[3].Z += 0.25f;
			UCharacterTattooBuilderSurfaceData* Remapped = MakeRaw(Positions, Indices, UVs);
			Remapped->Normals[2] = Quad->Normals[2];
			Remapped->TriangleIds = Quad->TriangleIds;
			Remapped->UV0s[3].X += 0.01f;
			if (TestTrue(TEXT("Variants finalize"), FinalizeSkinGeometry(Moved, TEXT("/Test/SKM_Quad.SKM_Quad"), Stats, Error)
				&& FinalizeSkinGeometry(Remapped, TEXT("/Test/SKM_Quad.SKM_Quad"), Stats, Error)))
			{
				TestEqual(TEXT("A sculpt keeps the topology revision (anchors survive, Q2-A)"), Moved->TopologyRevision, Quad->TopologyRevision);
				TestNotEqual(TEXT("A sculpt changes the geometry revision"), Moved->GeometryRevision, Quad->GeometryRevision);
				TestNotEqual(TEXT("A sculpt changes the offline revision (the offline revision is keyed on geometry)"), Moved->PrototypeRevision, Quad->PrototypeRevision);
				TestNotEqual(TEXT("A UV0 change changes the topology revision"), Remapped->TopologyRevision, Quad->TopologyRevision);
			}
		}
	}

	TestFalse(TEXT("Inconsistent arrays are refused"), FinalizeSkinGeometry(MakeRaw({ FVector3f::ZeroVector }, { 0, 0, 1 }), TEXT("/Test/Bad.Bad"), Stats, Error));
	return true;
}

/** Skin geometry checks on the 4 reference bodies + the face archetype, built in memory (the saved assets are built by the commandlet). */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderSurfaceGeometryTest, "CharacterCreationTools.TattooBuilder.SurfaceData.Geometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderSurfaceGeometryTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo;
	using namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceGeometryTests;

	// -TattooGeometryDumpDir=<dir>: also writes read_surface dumps for the offline reference capture.
	FString DumpDir;
	FParse::Value(FCommandLine::Get(), TEXT("TattooGeometryDumpDir="), DumpDir);

	TArray<FString> Csv = { TEXT("mesh,vertices,triangles,adjacent_pairs,boundary_edges,ambiguous,components,seconds,seconds_again,topology_revision,geometry_revision,prototype_revision") };
	for (const FReferenceMesh& Reference : ReferenceMeshes)
	{
		const USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, Reference.Path);
		if (!Mesh)
		{
			AddInfo(FString::Printf(TEXT("Skipping Fort geometry coverage because %s is not mounted."), Reference.Path));
			return true;
		}

		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage()));
		Data->Revision = TEXT("keep-me");
		FCharacterTattooBuilderSurfaceDataBuildReport Report;
		FText Error;
		const FString DumpPath = DumpDir.IsEmpty() ? FString() : DumpDir / FString::Printf(TEXT("%s.json"), Reference.Label);
		if (!TestTrue(*FString::Printf(TEXT("%s: the geometry builds (%s)"), Reference.Label, *Error.ToString()), BuildGeometry(Mesh, Data.Get(), Report, Error, DumpPath)))
		{
			continue;
		}
		AddInfo(FString::Printf(TEXT("%s: %s"), Reference.Label, *Report.ToString()));

		TestEqual(*FString::Printf(TEXT("%s: the transfer fields are kept"), Reference.Label), Data->Revision, FString(TEXT("keep-me")));
		TestTrue(*FString::Printf(TEXT("%s: the report is filled"), Reference.Label), Report.bGeometry && Report.GeometryTriangles == Data->GetNumTriangles()
			&& Report.GeometryVertices == Data->Positions.Num() && Report.BoundaryEdges == Data->BoundaryEdges.Num()
			&& Report.PrototypeRevision == Data->PrototypeRevision && Report.GeometrySeconds > 0.0);
		TestTrue(*FString::Printf(TEXT("%s: has triangles and components"), Reference.Label), Data->GetNumTriangles() > 100 && Report.Components >= 1);
		TestEqual(*FString::Printf(TEXT("%s: source mesh"), Reference.Label), Data->SourceMesh, FSoftObjectPath(Mesh));
		TestEqual(*FString::Printf(TEXT("%s: offline revision is a sha256"), Reference.Label), Data->PrototypeRevision.Len(), 64);
		CheckInvariants(*this, Reference.Label, Data.Get());

		const int32 AdjacentPairs = CountAdjacentPairs(Data.Get());
		const int32 Ambiguous = CountAmbiguous(Data.Get());
		const FString Revisions = FString::Printf(TEXT("topology %s, geometry %s, offline %s"), *Data->TopologyRevision, *Data->GeometryRevision, *Data->PrototypeRevision);
		AddInfo(FString::Printf(TEXT("%s revisions: %s"), Reference.Label, *Revisions));
		TestEqual(*FString::Printf(TEXT("%s: adjacent pairs equal the offline Surface.adjacency"), Reference.Label), AdjacentPairs, Reference.PrototypeAdjacentPairs);
		TestEqual(*FString::Printf(TEXT("%s: ambiguous triangles equal the offline Surface.ambiguous"), Reference.Label), Ambiguous, Reference.PrototypeAmbiguous);
		// The Fort config's saved data must carry the same skin geometry as this build of the mesh. Render order depends on the
		// DDC producer, so the in-editor build is compared by content; revision hashes are asserted only when the saved order matches.
		bool bSameOrder = false;
		const bool bFace = FCString::Strcmp(Reference.Label, TEXT("face")) == 0;
		const FString SavedName = bFace ? FString(TEXT("Face data")) : FString::Printf(TEXT("Body %s data"), Reference.Label);
		const UCharacterTattooBuilderSurfaceData* Saved = FindSavedSurfaceData(bFace ? FName(TEXT("Face")) : FName(TEXT("Body")), bFace ? NAME_None : FName(Reference.Label));
		if (Saved)
		{
			const FCharacterTattooBuilderSurfaceGeometryBuilder::FContentComparison Comparison = FCharacterTattooBuilderSurfaceGeometryBuilder::CompareContent(Saved, Data.Get());
			bSameOrder = Comparison.bSameOrder;
			AddInfo(FString::Printf(TEXT("%s render order vs %s: %s (%d of %d vertices remapped); saved topology %s, geometry %s, offline %s"), Reference.Label, *SavedName,
				!Comparison.bEquivalent ? TEXT("different content") : Comparison.bSameOrder ? TEXT("identity") : TEXT("reorder"), Comparison.RemappedVertices, Data->Positions.Num(),
				*Saved->TopologyRevision, *Saved->GeometryRevision, *Saved->PrototypeRevision));
			TestTrue(*FString::Printf(TEXT("%s: %s has this build's skin content (bijection with bit-equal position, normal and UV0, equal triangle sets) (%s)"), Reference.Label,
				*SavedName, *Comparison.Reason), Comparison.bEquivalent);
			// Stored revisions anchor recipes and skin data regardless of this agent's mesh build order.
			TestEqual(*FString::Printf(TEXT("%s: %s stores the recorded topology revision"), Reference.Label, *SavedName), Saved->TopologyRevision, FString(Reference.TopologyRevision));
			if (FCString::Strcmp(Reference.Label, TEXT("face")) == 0)
			{
				TestEqual(*FString::Printf(TEXT("%s: %s stores the offline Surface.revision"), Reference.Label, *SavedName), Saved->PrototypeRevision,
					FString(Reference.PrototypeRevision));
			}
		}
		else
		{
			AddInfo(FString::Printf(TEXT("Skipping Fort geometry coverage because the saved %s is not mounted."), *SavedName));
			return true;
		}
		if (bSameOrder || !Saved)
		{
			TestEqual(*FString::Printf(TEXT("%s: topology revision is the recorded one (%s)"), Reference.Label, *Revisions), Data->TopologyRevision, FString(Reference.TopologyRevision));
			if (Saved)
			{
				TestTrue(*FString::Printf(TEXT("%s: %s has this build's index list and vertex mapping"), Reference.Label, *SavedName),
					Saved->Indices == Data->Indices && Saved->RenderVertexIndices == Data->RenderVertexIndices && Saved->TriangleIds == Data->TriangleIds);
			}
			if (FCString::Strcmp(Reference.Label, TEXT("face")) == 0)
			{
				TestEqual(*FString::Printf(TEXT("%s: offline revision equals the offline Surface.revision"), Reference.Label), Data->PrototypeRevision, FString(Reference.PrototypeRevision));
			}
			else if (Data->PrototypeRevision != Reference.PrototypeRevision)
			{
				// Informational for the bodies: their offline runs predate the saved assets.
				AddWarning(FString::Printf(TEXT("%s: offline revision differs from the offline Surface.revision %s (informational): %s"), Reference.Label,
					Reference.PrototypeRevision, *Revisions));
			}
		}

		// Determinism.
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Again(NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage()));
		FCharacterTattooBuilderSurfaceDataBuildReport AgainReport;
		if (TestTrue(*FString::Printf(TEXT("%s: a second build succeeds"), Reference.Label), BuildGeometry(Mesh, Again.Get(), AgainReport, Error)))
		{
			TestTrue(*FString::Printf(TEXT("%s: the build is deterministic"), Reference.Label), Again->TopologyRevision == Data->TopologyRevision
				&& Again->GeometryRevision == Data->GeometryRevision && Again->PrototypeRevision == Data->PrototypeRevision && Again->Indices == Data->Indices
				&& Again->Adjacency == Data->Adjacency && Again->AdjacencyCorners == Data->AdjacencyCorners && Again->TriangleFlags == Data->TriangleFlags
				&& Again->ComponentIds == Data->ComponentIds && Again->BoundaryEdges.Num() == Data->BoundaryEdges.Num());
		}

		Csv.Add(FString::Printf(TEXT("%s,%d,%d,%d,%d,%d,%d,%.3f,%.3f,%s,%s,%s"), Reference.Label, Data->Positions.Num(), Data->GetNumTriangles(), AdjacentPairs,
			Data->BoundaryEdges.Num(), Ambiguous, Report.Components, Report.GeometrySeconds, AgainReport.GeometrySeconds,
			*Data->TopologyRevision, *Data->GeometryRevision, *Data->PrototypeRevision));
	}
	const FString CsvPath = GetOutputDir() / TEXT("surface_geometry.csv");
	FFileHelper::SaveStringArrayToFile(Csv, *CsvPath);
	AddInfo(FString::Printf(TEXT("Wrote %s"), *CsvPath));
	return true;
}

/**
 * Measurement: does each reference body's neck match the archetype face's (multi_surface.matching_boundary_seam: exact weld of
 * boundary edges, no nearest-vertex fallback)? Reported, not asserted; the live meshes are checked in MetaHuman.FortCharacter.TattooBuilder.LiveGeometry.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderSurfaceReferenceSeamTest, "CharacterCreationTools.TattooBuilder.SurfaceData.ReferenceSeam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderSurfaceReferenceSeamTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo;
	using namespace UE::CharacterEditToolsEditor::Tattoo::SurfaceGeometryTests;

	const FReferenceMesh& FaceReference = ReferenceMeshes[UE_ARRAY_COUNT(ReferenceMeshes) - 1];
	const USkeletalMesh* FaceMesh = LoadObject<USkeletalMesh>(nullptr, FaceReference.Path);
	if (!FaceMesh)
	{
		AddInfo(FString::Printf(TEXT("Skipping boundary-seam coverage because %s is not mounted."), FaceReference.Path));
		return true;
	}
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Face(NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage()));
	FCharacterTattooBuilderSurfaceDataBuildReport Report;
	FText Error;
	if (!TestTrue(*FString::Printf(TEXT("The face geometry builds (%s)"), *Error.ToString()), BuildGeometry(FaceMesh, Face.Get(), Report, Error)))
	{
		return true;
	}
	const TSet<TPair<FIntVector, FIntVector>> FaceKeys = BoundaryKeys(Face.Get());
	const TArray<FVector3f> FaceBoundary = BoundaryVertices(Face.Get());

	TArray<FString> Csv = { TEXT("body,body_boundary_edges,face_boundary_edges,matching_edges,face_boundary_vertices_within_0.001cm,within_0.01cm,within_0.1cm,max_nearest_cm_of_matched_band") };
	for (int32 Index = 0; Index + 1 < UE_ARRAY_COUNT(ReferenceMeshes); ++Index)
	{
		const FReferenceMesh& BodyReference = ReferenceMeshes[Index];
		const USkeletalMesh* BodyMesh = LoadObject<USkeletalMesh>(nullptr, BodyReference.Path);
		if (!BodyMesh)
		{
			AddInfo(FString::Printf(TEXT("Skipping boundary-seam coverage because %s is not mounted."), BodyReference.Path));
			return true;
		}
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Body(NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage()));
		if (!TestTrue(*FString::Printf(TEXT("%s: the geometry builds (%s)"), BodyReference.Label, *Error.ToString()), BuildGeometry(BodyMesh, Body.Get(), Report, Error)))
		{
			return true;
		}
		int32 Matching = 0;
		for (const TPair<FIntVector, FIntVector>& Key : BoundaryKeys(Body.Get()))
		{
			Matching += FaceKeys.Contains(Key) ? 1 : 0;
		}

		// How close the face's open vertices come to the body's (a gap the exact seam rule never bridges).
		const TArray<FVector3f> BodyBoundary = BoundaryVertices(Body.Get());
		int32 Within[3] = { 0, 0, 0 };
		const double Limits[3] = { 0.001, 0.01, 0.1 };
		double MaxNearestOfBand = 0.0;
		for (const FVector3f& FacePoint : FaceBoundary)
		{
			double Nearest = TNumericLimits<double>::Max();
			for (const FVector3f& BodyPoint : BodyBoundary)
			{
				Nearest = FMath::Min(Nearest, FVector3d::DistSquared(FVector3d(FacePoint), FVector3d(BodyPoint)));
			}
			Nearest = FMath::Sqrt(Nearest);
			for (int32 Limit = 0; Limit < 3; ++Limit)
			{
				Within[Limit] += Nearest <= Limits[Limit] ? 1 : 0;
			}
			if (Nearest <= 1.0)
			{
				MaxNearestOfBand = FMath::Max(MaxNearestOfBand, Nearest);
			}
		}
		AddInfo(FString::Printf(TEXT("Reference seam %s <-> archetype face: %d matching boundary edges (body %d, face %d boundary edges); face boundary vertices within .001/.01/.1 cm "
			"of the body's boundary: %d/%d/%d of %d (max %.4f cm within 1 cm)"), BodyReference.Label, Matching, Body->BoundaryEdges.Num(), Face->BoundaryEdges.Num(),
			Within[0], Within[1], Within[2], FaceBoundary.Num(), MaxNearestOfBand));
		Csv.Add(FString::Printf(TEXT("%s,%d,%d,%d,%d,%d,%d,%.5f"), BodyReference.Label, Body->BoundaryEdges.Num(), Face->BoundaryEdges.Num(), Matching, Within[0], Within[1], Within[2],
			MaxNearestOfBand));
	}
	const FString CsvPath = GetOutputDir() / TEXT("reference_seam.csv");
	FFileHelper::SaveStringArrayToFile(Csv, *CsvPath);
	AddInfo(FString::Printf(TEXT("Wrote %s"), *CsvPath));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
