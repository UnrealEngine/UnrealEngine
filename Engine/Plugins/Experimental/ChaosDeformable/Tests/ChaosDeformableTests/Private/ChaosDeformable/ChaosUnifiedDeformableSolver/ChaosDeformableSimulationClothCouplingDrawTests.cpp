// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableRecordingDebugDraw.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/Declares.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "Chaos/PBDCollisionSpringConstraints.h"
#include "Chaos/PBDExtremeDeformationConstraints.h"
#include "Chaos/PBDTriangleMeshCollisions.h"
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableClothConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "Algo/AnyOf.h"
#include "Containers/Set.h"
#include "Math/Color.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Math/IntVector.h"

#if CHAOS_DEBUG_DRAW
namespace ChaosDeformableTests::Private
{
	constexpr float CouplingDrawSpacing = 10.f;

	void AddCouplingDrawVertexSet(FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection, const FString& SetName, const FName& Property, const TArray<int32>& Vertices)
	{
		TSet<int32>& Set = LOD.VertexSets.Add(SetName);
		for (const int32 Vertex : Vertices)
		{
			Set.Add(Vertex);
		}
		Chaos::Softs::FCollectionPropertyMutableFacade(Collection).AddStringValue(Property, SetName);
	}

	/** Appends a grid to the LOD as a separate piece; returns the index of its first vertex. */
	int32 AppendCouplingDrawPiece(FFakeMeshLOD& LOD, const FFakeMeshLOD& Piece)
	{
		const int32 FirstVertex = LOD.Positions.Num();
		LOD.Positions.Append(Piece.Positions);
		LOD.Normals.Append(Piece.Normals);
		for (const uint32 Index : Piece.Indices)
		{
			LOD.Indices.Add(Index + (uint32)FirstVertex);
		}
		return FirstVertex;
	}

	TArray<int32> GetCouplingDrawRange(int32 Begin, int32 End)
	{
		TArray<int32> Range;
		for (int32 Index = Begin; Index < End; ++Index)
		{
			Range.Add(Index);
		}
		return Range;
	}
}

// Test: ExtremeDeformation debug draw against the monitored edges stretched past the extreme deformation threshold
// Setup: 3x3 grid, every particle kinematic but the center, which falls 85 cm in 12 frames; SimulationResolveExtremeDeformationConfigNode default
//        threshold 5 over a selection of all vertices. The constraint monitors the cross edges (opposite vertices of adjacent triangles), and the
//        center's cross edges stretch 6.1x by construction, its mesh edges 6.1x to 8.6x
// Verify: The drawn edges are exactly the monitored edges stretched past the threshold, measured against the mesh rest pose
TEST_CASE("DeformableSimulationClothExtremeDeformationDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	constexpr int32 Center = 4;
	constexpr float Threshold = 5.f;
	FFakeMeshLOD LOD = MakeGridLOD(3, 3, CouplingDrawSpacing);
	const TArray<FVector3f> RestPositions = LOD.Positions;
	const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
	TArray<int32> Kinematic = GetCouplingDrawRange(0, 9);
	Kinematic.Remove(Center);
	AddCouplingDrawVertexSet(LOD, Collection, TEXT("Pinned"), Chaos::FDeformableSimulationCloth::KinematicVertices3DName, Kinematic);
	// The property keys are private to FPBDExtremeDeformationConstraints, so they stay literal
	AddCouplingDrawVertexSet(LOD, Collection, TEXT("All"), FName("ExtremeDeformationVertexSelection"), GetCouplingDrawRange(0, 9));
	SetProperty(Collection, FName("ExtremeDeformationEdgeRatioThreshold"), Threshold);

	FDeformableSolverTestScene Scene;
	Scene.GetSolver().SetLocalSpaceLocation(FVector(100., -50., 30.), /*bReset =*/ true);
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
	const Chaos::FDeformableClothConstraints* const Constraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableClothConstraints>(GetCurrentParticleRangeId(*Cloth));
	REQUIRE(Constraints);
	const TSharedPtr<Chaos::Softs::FPBDExtremeDeformationConstraints>& ExtremeDeformation = Constraints->GetExtremeDeformationConstraints();
	REQUIRE(ExtremeDeformation.IsValid());
	INFO("Extreme deformation threshold = " << ExtremeDeformation->GetThreshold() << ", edges = " << ExtremeDeformation->GetConstraints().Num());
	Scene.Simulate(12);

	const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
	auto GetRatio = [&Positions, &RestPositions](int32 A, int32 B) { return (Positions[A] - Positions[B]).Size() / (RestPositions[A] - RestPositions[B]).Size(); };
	auto MakeEdge = [](int32 A, int32 B) { return A < B ? FIntPoint(A, B) : FIntPoint(B, A); };
	TSet<FIntPoint> Expected;
	for (const Chaos::TVec2<int32>& Edge : ExtremeDeformation->GetConstraints())
	{
		const float Ratio = GetRatio(Edge[0], Edge[1]);
		INFO("Monitored edge " << Edge[0] << "-" << Edge[1] << " length ratio = " << Ratio);
		// Away from the threshold, so the expected set does not depend on rounding
		REQUIRE(FMath::Abs(Ratio - Threshold) > 0.5f);
		if (Ratio > Threshold)
		{
			Expected.Add(MakeEdge(Edge[0], Edge[1]));
		}
	}
	REQUIRE(Expected.Num() > 0);
	// The center's mesh edges are stretched past the threshold too, so a draw of the mesh edges would show more lines
	REQUIRE(GetRatio(Center, 1) > Threshold);

	const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
	const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::ExtremeDeformation);
	TSet<FIntPoint> Drawn;
	for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
	{
		const int32 Start = FindDrawnPosition(Positions, Params, Line.Start, DebugDrawTolerance);
		const int32 End = FindDrawnPosition(Positions, Params, Line.End, DebugDrawTolerance);
		INFO("Drawn edge " << Start << "-" << End);
		REQUIRE(Start != INDEX_NONE);
		REQUIRE(End != INDEX_NONE);
		Drawn.Add(MakeEdge(Start, End));
	}
	CHECK(Draw.GetLines().Num() == Expected.Num());
	CHECK(Drawn.Num() == Expected.Num());
	CHECK(Drawn.Includes(Expected));
}

// Test: SelfCollisionThickness and SelfCollision debug draws against the self collision gap the solver keeps
// Setup: Two stacked 4x4 sheets of one cloth, 2 cm apart, vertex above vertex, no gravity; the top sheet is launched down at 30 cm/s into the bottom one;
//        self collision on with the cloth asset defaults (thickness 0.5 from FDefaultFabric, stiffness 0.5 from SimulationSelfCollisionConfigNode)
// Verify: No two drawn thickness spheres of facing particles overlap, and the facing pairs touch; each drawn contact's particle is at least the drawn
//         thickness away from its surface point, and some are at it
TEST_CASE("DeformableSimulationClothSelfCollisionDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	constexpr int32 NumX = 4;
	constexpr int32 NumSheetVertices = NumX * NumX;
	constexpr float ContactTolerance = 0.02f;  // Stiffness 0.5 over 8 iterations leaves 0.5^8 of the step's penetration
	FFakeMeshLOD LOD = MakeGridLOD(NumX, NumX, CouplingDrawSpacing);
	const int32 TopFirstVertex = AppendCouplingDrawPiece(LOD, MakeGridLOD(NumX, NumX, CouplingDrawSpacing, FVector3f(0.f, 0.f, 2.f)));
	const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
	SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::UseSelfCollisionsName, true);
	SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::SelfCollisionThicknessName, 0.5f);
	SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::SelfCollisionStiffnessName, 0.5f);

	FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(/*NumIterations =*/ 8) });
	Scene.GetSolver().SetGravity(FSolverVec3(0.f));
	Scene.GetSolver().SetLocalSpaceLocation(FVector(100., -50., 30.), /*bReset =*/ true);
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
	// Consume the first frame start pose reset, which would zero the launch velocities
	Scene.Update(0.f);
	TArrayView<FSolverVec3> Velocities = Scene.GetSolver().GetParticleVsView(GetCurrentParticleRangeId(*Cloth));
	for (int32 Index = TopFirstVertex; Index < TopFirstVertex + NumSheetVertices; ++Index)
	{
		Velocities[Index] = FSolverVec3(0.f, 0.f, -30.f);
	}
	Scene.Simulate(5);

	const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
	const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());

	SECTION("SelfCollisionThickness")
	{
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::SelfCollisionThickness);
		TArray<double> Radii;
		Radii.Init(-1., Positions.Num());
		for (const FRecordingDebugDraw::FSphere& Sphere : Draw.GetSpheres())
		{
			const int32 Index = FindDrawnPosition(Positions, Params, Sphere.Center, DebugDrawTolerance);
			REQUIRE(Index != INDEX_NONE);
			Radii[Index] = Sphere.Radius;
		}
		int32 NumTouching = 0;
		for (int32 Index = 0; Index < NumSheetVertices; ++Index)
		{
			const int32 Top = TopFirstVertex + Index;
			INFO("Facing particles " << Index << " and " << Top);
			REQUIRE(Radii[Index] > 0.);
			REQUIRE(Radii[Top] > 0.);
			const double Distance = (Positions[Top] - Positions[Index]).Size() * Params.LocalSpaceScale;
			INFO("Distance = " << Distance << ", drawn radii " << Radii[Index] << " + " << Radii[Top]);
			CHECK(Distance >= Radii[Index] + Radii[Top] - ContactTolerance);
			NumTouching += Distance < Radii[Index] + Radii[Top] + ContactTolerance ? 1 : 0;
		}
		CHECK(NumTouching > 0);
	}

	SECTION("SelfCollision")
	{
		// Each contact is a line from the surface point up the normal by the contact thickness, then a line from there to the particle
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::SelfCollision);
		const TArray<FRecordingDebugDraw::FLine>& Lines = Draw.GetLines();
		REQUIRE(Lines.Num() > 0);
		REQUIRE(Lines.Num() % 2 == 0);
		int32 NumAtThickness = 0;
		for (int32 Contact = 0; Contact < Lines.Num() / 2; ++Contact)
		{
			const FVector SurfacePoint = Lines[2 * Contact].Start;
			const FVector NormalEnd = Lines[2 * Contact].End;
			const FVector ParticlePosition = Lines[2 * Contact + 1].End;
			const int32 Particle = FindDrawnPosition(Positions, Params, ParticlePosition, DebugDrawTolerance);
			INFO("Contact " << Contact << " particle " << Particle);
			REQUIRE(Particle != INDEX_NONE);
			CHECK((Lines[2 * Contact + 1].Start - NormalEnd).Size() < DebugDrawTolerance);
			const double Gap = (ParticlePosition - SurfacePoint).Size();
			const double DrawnThickness = (NormalEnd - SurfacePoint).Size();
			INFO("Gap = " << Gap << ", drawn thickness = " << DrawnThickness);
			CHECK(Gap >= DrawnThickness - ContactTolerance);
			NumAtThickness += FMath::Abs(Gap - DrawnThickness) < ContactTolerance ? 1 : 0;
		}
		CHECK(NumAtThickness > 0);
	}
}

namespace ChaosDeformableTests::Private
{
	constexpr float SelfIntersectionDrawCrossingX = 15.f;
	constexpr double SelfIntersectionDrawTolerance = 0.05;  // The sheets are dynamic and the contours come from the start of the step

	/**
	 * Two 5x5 sheets of one cloth at right angles, without gravity: a horizontal one at Z = 0 spanning X = 0 to 40 (vertex columns X = 0, 10, ..) and a
	 * vertical one in the plane X = VerticalX (vertex rows Z = -25, -15, ..), so no vertex lies on the other sheet; self collision and self intersection
	 * analysis on (SimulationSelfCollisionConfigNode); one frame. Returns the SelfIntersection draw; the cloth stays on its unmoved component, so the
	 * sheets are at their mesh positions in world space.
	 */
	FRecordingDebugDraw RecordClothSelfIntersectionDraw(float VerticalX)
	{
		using Chaos::Softs::FSolverVec3;

		FFakeMeshLOD LOD = MakeGridLOD(5, 5, CouplingDrawSpacing);
		FFakeMeshLOD Vertical = MakeGridLOD(5, 5, CouplingDrawSpacing);
		for (int32 Index = 0; Index < Vertical.Positions.Num(); ++Index)
		{
			const FVector3f Position = Vertical.Positions[Index];
			Vertical.Positions[Index] = FVector3f(VerticalX, Position.X, Position.Y - 2.5f * CouplingDrawSpacing);
			Vertical.Normals[Index] = FVector3f::XAxisVector;
		}
		AppendCouplingDrawPiece(LOD, Vertical);
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::UseSelfCollisionsName, true);
		SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::SelfCollisionThicknessName, 0.5f);
		SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::SelfCollisionStiffnessName, 0.5f);
		SetProperty(Collection, Chaos::Softs::FPBDTriangleMeshCollisions::UseSelfIntersectionsName, true);
		SetProperty(Collection, FName("UseGlobalIntersectionAnalysis"), true);  // Private key of FPBDTriangleMeshCollisions

		FDeformableSolverTestScene Scene;
		Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		Scene.GetSolver().SetLocalSpaceLocation(FVector(100., -50., 30.), /*bReset =*/ true);
		Scene.AddCloth(MoveTemp(LOD), Collection);
		Scene.Simulate(1);
		return RecordDebugDraw(Scene, EDeformableDebugDraw::SelfIntersection);
	}
}

// Test: SelfIntersection debug draw against sheet intersections known by construction
// Setup: Two sheets of one cloth at right angles (RecordClothSelfIntersectionDraw), the vertical one at X = 15 crossing the horizontal one, or at X = 55 past its edge
// Verify: Intersection contours are drawn when the sheets cross, and nothing when they don't
TEST_CASE("DeformableSimulationClothSelfIntersectionDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests::Private;
	CHECK(RecordClothSelfIntersectionDraw(SelfIntersectionDrawCrossingX).GetLines().Num() > 0);
	CHECK(RecordClothSelfIntersectionDraw(55.f).GetLines().Num() == 0);
}

// Test: SelfIntersection debug draw of the intersection contours
// Setup: Two sheets of one cloth crossing at right angles along X = 15, Z = 0 (RecordClothSelfIntersectionDraw)
// Verify: Every drawn contour point lies on both sheets, along their crossing line; the contour minimization gradients (green) are not contours
TEST_CASE("DeformableSimulationClothSelfIntersectionContoursDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	// Contour colors of FPBDTriangleMeshCollisions::DebugDrawSelfIntersection: per contour type, then orange for the post step contours
	const FLinearColor ContourColors[] = { FLinearColor(0.f, 0.5f, 0.5f), FLinearColor(1.f, 0.f, 0.f), FLinearColor(0.f, 0.f, 1.f),
		FLinearColor(1.f, 1.f, 0.f), FLinearColor(1.f, 1.f, 1.f), FLinearColor(0.f, 0.f, 0.f), FLinearColor(1.f, 0.5f, 0.f) };
	const FRecordingDebugDraw Draw = RecordClothSelfIntersectionDraw(SelfIntersectionDrawCrossingX);
	int32 NumContourLines = 0;
	for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
	{
		const bool bIsContour = Algo::AnyOf(ContourColors, [&Line](const FLinearColor& Color) { return Line.Color.Equals(Color); });
		if (!bIsContour)
		{
			continue;
		}
		++NumContourLines;
		for (const FVector& Point : { Line.Start, Line.End })
		{
			INFO("Contour point (" << Point.X << ", " << Point.Y << ", " << Point.Z << ")");
			CHECK(FMath::Abs(Point.Z) < SelfIntersectionDrawTolerance);
			CHECK(FMath::Abs(Point.X - SelfIntersectionDrawCrossingX) < SelfIntersectionDrawTolerance);
		}
	}
	CHECK(NumContourLines > 0);
}

// Test: ClothClothConstraints debug draw against the in-asset vertex springs joining two pieces of one cloth
// Setup: One cloth of two 3x3 pieces side by side, 5 cm apart: piece A kinematic, piece B free falling and without internal constraints; one vertex spring set
//        (cloth asset embedded spring facade on SimVertices3D) from A's corner 2 to B's corner 0, cloth vertex spring config node default stiffness 100
// Verify: The drawn springs join piece A to piece B, and the piece B particles they reach are exactly the ones the springs hold up
TEST_CASE("DeformableSimulationClothClothConstraintsDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	const FString SetName(TEXT("PieceSprings"));
	FFakeMeshLOD LOD = MakeGridLOD(3, 3, CouplingDrawSpacing);
	const int32 PieceB = AppendCouplingDrawPiece(LOD, MakeGridLOD(3, 3, CouplingDrawSpacing, FVector3f(2.f * CouplingDrawSpacing + 5.f, 0.f, 0.f)));
	const int32 NumVertices = LOD.Positions.Num();

	TSharedPtr<FManagedArrayCollection> AssetCollection = MakeShared<FManagedArrayCollection>();
	AssetCollection->AddElements(NumVertices, FName("SimVertices3D"));
	Chaos::Softs::FEmbeddedSpringFacade Springs(*AssetCollection, FName("SimVertices3D"));
	Springs.DefineSchema();
	Chaos::Softs::FEmbeddedSpringConstraintFacade SpringSet = Springs.AddGetSpringConstraint();
	const TArray<FIntVector2> EndPoints = { FIntVector2(2, PieceB) };
	const TArray<float> SpringLengths = { 5.f };
	SpringSet.Initialize(EndPoints, SpringLengths, Chaos::Softs::FEmbeddedSpringBaseFacade::MakeConstraintSetName(Chaos::Softs::FXPBDVertexConstraints::ConstraintNameBase, SetName));
	LOD.ManagedArrayCollection = AssetCollection;

	const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
	AddCouplingDrawVertexSet(LOD, Collection, TEXT("Pinned"), Chaos::FDeformableSimulationCloth::KinematicVertices3DName, GetCouplingDrawRange(0, PieceB));
	SetWeightedProperty(Collection, FName(Chaos::Softs::FXPBDVertexConstraints::ExtensionStiffnessPropertyName + TEXT("_") + SetName), FVector2f(100.f));
	SetWeightedProperty(Collection, FName(Chaos::Softs::FXPBDVertexConstraints::CompressionStiffnessPropertyName + TEXT("_") + SetName), FVector2f(100.f));
	// UChaosClothConfig default fabric density, 0.35 kg/m2
	SetProperty(Collection, Chaos::FDeformableSimulationCloth::MassModeName, (int32)Chaos::FDeformableSimulationBase::EMassMode::Density);
	SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(0.35f));

	FDeformableSolverTestScene Scene;
	Scene.GetSolver().SetLocalSpaceLocation(FVector(100., -50., 30.), /*bReset =*/ true);
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
	const Chaos::FDeformableClothConstraints* const Constraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableClothConstraints>(GetCurrentParticleRangeId(*Cloth));
	REQUIRE(Constraints);
	REQUIRE(Constraints->GetClothVertexSpringConstraints().Num() == 1);
	Scene.Simulate(10);

	const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
	// 10 frames of free fall drop 60 cm below the pinned piece
	TSet<int32> Held;
	for (int32 Index = PieceB; Index < NumVertices; ++Index)
	{
		if (Positions[Index].Z > Positions[2].Z - 30.f)
		{
			Held.Add(Index);
		}
	}
	REQUIRE(Held.Num() > 0);
	REQUIRE(Held.Num() < NumVertices - PieceB);

	const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
	const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::ClothClothConstraints);
	TSet<int32> Drawn;
	for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
	{
		const int32 Start = FindDrawnPosition(Positions, Params, Line.Start, DebugDrawTolerance);
		const int32 End = FindDrawnPosition(Positions, Params, Line.End, DebugDrawTolerance);
		INFO("Drawn spring " << Start << "-" << End);
		REQUIRE(Start != INDEX_NONE);
		REQUIRE(End != INDEX_NONE);
		CHECK((Start < PieceB) != (End < PieceB));
		Drawn.Add(FMath::Max(Start, End));
	}
	INFO("Piece B particles held = " << Held.Num() << ", joined by a drawn spring = " << Drawn.Num());
	CHECK(Drawn.Num() == Held.Num());
	CHECK(Drawn.Includes(Held));
}
#endif // CHAOS_DEBUG_DRAW
