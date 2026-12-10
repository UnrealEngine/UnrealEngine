// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableFleshTestFixture.h"
#include "Common/ChaosDeformableRecordingDebugDraw.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "Containers/Set.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetDynamicWeakConstraintCreator.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "HAL/IConsoleManager.h"
#include "Math/Quat.h"
#include "Misc/Guid.h"

namespace ChaosDeformableTests::Private
{
	using Chaos::Softs::FSolverVec3;

	constexpr float CrossAssetTestSpacing = 10.f;
	constexpr float CrossAssetTestStiffness = 1.e6f;
	constexpr int32 CrossAssetTestNumFrames = 10;
	// The corner of the pinned cloth A carrying the spring, and the free cloth B corner it holds
	constexpr int32 CrossAssetTestVertexA = 2;
	constexpr int32 CrossAssetTestVertexB = 0;
	const FString CrossAssetTestSetName(TEXT("CrossTest"));

	struct FCrossAssetTestCloths
	{
		Chaos::FDeformableSimulationCloth* Pinned = nullptr;
		Chaos::FDeformableSimulationCloth* Free = nullptr;
	};

	/** Kinematic 3x3 cloth A at the origin, dynamic 3x3 cloth B along +X whose corner 0 starts Gap cm past A's corner 2. */
	FCrossAssetTestCloths AddCrossAssetTestCloths(FDeformableSolverTestScene& Scene, float Gap)
	{
		const TSharedPtr<FManagedArrayCollection> PinnedProperties = MakeClothPropertyCollection();
		SetWeightedProperty(PinnedProperties, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f));
		FCrossAssetTestCloths Cloths;
		Cloths.Pinned = Scene.AddCloth(MakeGridLOD(3, 3, CrossAssetTestSpacing), PinnedProperties);
		Cloths.Free = Scene.AddCloth(MakeGridLOD(3, 3, CrossAssetTestSpacing, FVector3f(2.f * CrossAssetTestSpacing + Gap, 0.f, 0.f)), MakeClothPropertyCollection());
		return Cloths;
	}

	/** One vertex spring set between two collection guids, with its extension stiffness property, in the cross collection spring schema. */
	TSharedPtr<FManagedArrayCollection> MakeCrossAssetTestSprings(const FGuid& SourceGuid, const FGuid& TargetGuid, float RestLength)
	{
		using namespace Chaos::Softs;
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		FEmbeddedSpringCrossCollectionFacade Springs(*Collection, NAME_None);
		Springs.DefineSchema();
		FEmbeddedSpringCrossCollectionConstraintFacade SpringSet = Springs.AddGetSpringConstraint();
		const TArray<TArray<int32>> SourceIndices = { { CrossAssetTestVertexA } };
		const TArray<TArray<float>> SourceWeights = { { 1.f } };
		const TArray<TArray<int32>> TargetIndices = { { CrossAssetTestVertexB } };
		const TArray<TArray<float>> TargetWeights = { { 1.f } };
		const TArray<float> SpringLengths = { RestLength };
		SpringSet.Initialize(FUintVector2(1, 1), SourceIndices, SourceWeights, TargetIndices, TargetWeights, SpringLengths,
			FEmbeddedSpringBaseFacade::MakeConstraintSetName(FXPBDVertexConstraints::ConstraintNameBase, CrossAssetTestSetName));
		SpringSet.SetCollectionGuids(SourceGuid, TargetGuid);

		FCollectionPropertyMutableFacade Properties(Collection);
		Properties.DefineSchema();
		Properties.AddWeightedFloatValue(FName(FXPBDVertexConstraints::ExtensionStiffnessPropertyName + TEXT("_") + CrossAssetTestSetName), FVector2f(CrossAssetTestStiffness));
		return Collection;
	}

	void InitializeCrossAssetTestSprings(FDeformableSolverTestScene& Scene, const FCrossAssetTestCloths& Cloths, const TSharedPtr<const FManagedArrayCollection>& LODInvariantCollection, float RestLength)
	{
		const FGuid PinnedGuid = FGuid::NewGuid();
		const FGuid FreeGuid = FGuid::NewGuid();
		const TSharedPtr<FManagedArrayCollection> Springs = MakeCrossAssetTestSprings(PinnedGuid, FreeGuid, RestLength);

		TArray<Chaos::Softs::FDeformableCrossAssetSource> Sources;
		Chaos::Softs::FDeformableCrossAssetSource& Source = Sources.AddDefaulted_GetRef();
		Source.SpringCollections.AddDefaulted_GetRef().Add(Springs.ToSharedRef());
		Source.Pieces.Add(PinnedGuid, Cloths.Pinned);
		Source.Pieces.Add(FreeGuid, Cloths.Free);
		Scene.GetSolver().InitializeCrossAssetConstraints(LODInvariantCollection, MoveTemp(Sources));
	}

	float GetCrossAssetTestDistance(const FCrossAssetTestCloths& Cloths)
	{
		return (Cloths.Free->GetParticlePositions()[CrossAssetTestVertexB] - Cloths.Pinned->GetParticlePositions()[CrossAssetTestVertexA]).Size();
	}

	TArray<TSharedPtr<const FManagedArrayCollection>> MakeCrossAssetTestSolverCollections(const TSharedPtr<FManagedArrayCollection>& SolverCollection)
	{
		TArray<TSharedPtr<const FManagedArrayCollection>> Collections;
		Collections.Add(SolverCollection);
		return Collections;
	}

#if CHAOS_DEBUG_DRAW
	/** Free cloth particles above MinZ: those a cross asset constraint holds up while the rest of the unconstrained free cloth falls. */
	TSet<int32> GetCrossAssetTestHeldParticles(TConstArrayView<FSolverVec3> Positions, float MinZ)
	{
		TSet<int32> Held;
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			if (Positions[Index].Z > MinZ)
			{
				Held.Add(Index);
			}
		}
		return Held;
	}

	/** Particles of the second cloth at one end of a drawn line whose other end is on the first cloth. */
	TSet<int32> GetCrossAssetTestDrawnJoined(const FRecordingDebugDraw& Draw, const FDeformableDebugDrawParams& Params, TConstArrayView<FSolverVec3> FirstPositions, TConstArrayView<FSolverVec3> SecondPositions)
	{
		TSet<int32> Joined;
		for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
		{
			const int32 FirstStart = FindDrawnPosition(FirstPositions, Params, Line.Start, DebugDrawTolerance);
			const int32 SecondEnd = FindDrawnPosition(SecondPositions, Params, Line.End, DebugDrawTolerance);
			const int32 FirstEnd = FindDrawnPosition(FirstPositions, Params, Line.End, DebugDrawTolerance);
			const int32 SecondStart = FindDrawnPosition(SecondPositions, Params, Line.Start, DebugDrawTolerance);
			if (FirstStart != INDEX_NONE && SecondEnd != INDEX_NONE)
			{
				Joined.Add(SecondEnd);
			}
			else if (FirstEnd != INDEX_NONE && SecondStart != INDEX_NONE)
			{
				Joined.Add(SecondStart);
			}
		}
		return Joined;
	}

	/**
	 * The drawn static springs join pinned cloth particles to free cloth particles, and the free cloth particles they reach are exactly the ones
	 * the springs hold up, the free cloth having no internal constraint.
	 */
	void CheckCrossAssetStaticSpringDraw(FDeformableSolverTestScene& Scene, const FCrossAssetTestCloths& Cloths)
	{
		const TConstArrayView<FSolverVec3> PinnedPositions = Cloths.Pinned->GetParticlePositions();
		const TConstArrayView<FSolverVec3> FreePositions = Cloths.Free->GetParticlePositions();
		// 10 frames of free fall drop 60 cm
		const TSet<int32> Held = GetCrossAssetTestHeldParticles(FreePositions, -10.f);
		REQUIRE(Held.Num() > 0);
		REQUIRE(Held.Num() < FreePositions.Num());

		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::StaticSprings);
		const TSet<int32> DrawnFree = GetCrossAssetTestDrawnJoined(Draw, Params, PinnedPositions, FreePositions);
		INFO("Held free particles = " << Held.Num() << ", free particles joined by a drawn spring = " << DrawnFree.Num() << ", drawn lines = " << Draw.GetLines().Num());
		CHECK(DrawnFree.Num() == Held.Num());
		CHECK(DrawnFree.Includes(Held));
	}
#endif

	constexpr float SlidingTestOffset = 5.f;
	constexpr float SlidingTestCubeSize = 10.f;
	constexpr float SlidingTestCubeStiffness = 1.e5f;
	constexpr int32 SlidingTestNumIterations = 10;
	constexpr int32 SlidingTestRestFrames = 30;
	constexpr int32 SlidingTestSlideFrames = 60;
	constexpr float SlidingTestTiltDegrees = 30.f;
	// Sheet triangles (V, V + 1, V + 4) of the 3x3 sheet, one per anchor vertex V; their normal convention (FTriangleMesh::GetFaceNormals) is -Z
	const FVector3f SlidingTestSheetNormal(0.f, 0.f, -1.f);

	/** One cube corner held to one sheet vertex, the sheet vertex being the anchor of the spring. */
	struct FSlidingTestSpring
	{
		int32 Corner = INDEX_NONE;
		int32 Anchor = INDEX_NONE;
		float RestLength = 0.f;
		float RestNormalOffset = 0.f;
	};

	struct FSlidingTestSetup
	{
		/** On the +normal side the cube hangs under the sheet (sheet normal -Z), on the -normal side it rests on top of it. */
		bool bPositiveNormalSide = true;
		/** Cube shift along X from above its anchors, making the springs oblique to the normal. */
		float TangentialOffset = 0.f;
		float TiltDegrees = 0.f;
		bool bGravity = false;
		/** Braced isotropic vertex springs (each corner to its anchor and the two neighboring anchors) instead of sliding springs. */
		bool bIsotropic = false;
		int32 NumFrames = SlidingTestRestFrames;
	};

	struct FSlidingTestResult
	{
		float MaxDrift = 0.f;
		float MaxNormalOffsetError = 0.f;
		float MaxLengthError = 0.f;
		float SlopeDisplacement = 0.f;
		bool bIsFinite = true;
	};

	int32 GetSlidingTestSheetVertex(int32 X, int32 Y)
	{
		return Y * 3 + X;
	}

	/**
	 * Pinned 3x3 cloth sheet (spacing = cube size) and a free 1-cell flesh cube SlidingTestOffset away from it along the sheet normal,
	 * each corner of the cube face on the sheet side held to the sheet vertex below it. Authored rest lengths are the full corner to
	 * anchor distances, as the spring authoring node writes them. The whole scene is tilted about X by TiltDegrees.
	 */
	FSlidingTestResult RunSlidingTest(const FSlidingTestSetup& Setup)
	{
		using namespace Chaos::Softs;

		const FQuat4f Tilt(FVector3f::XAxisVector, FMath::DegreesToRadians(Setup.TiltDegrees));
		const FVector3f Normal = Tilt.RotateVector(SlidingTestSheetNormal);

		FFakeMeshLOD SheetLOD = MakeGridLOD(3, 3, SlidingTestCubeSize);
		for (int32 Index = 0; Index < SheetLOD.Positions.Num(); ++Index)
		{
			SheetLOD.Positions[Index] = Tilt.RotateVector(SheetLOD.Positions[Index]);
			SheetLOD.Normals[Index] = Tilt.RotateVector(SheetLOD.Normals[Index]);
		}
		const TArray<FVector3f> SheetPositions = SheetLOD.Positions;

		// The cube's face on the sheet side is its bottom layer when it rests on the sheet, its top layer when it hangs under it
		const float CubeBottomZ = Setup.bPositiveNormalSide ? -SlidingTestOffset - SlidingTestCubeSize : SlidingTestOffset;
		const int32 AttachedLayer = Setup.bPositiveNormalSide ? 1 : 0;
		const TSharedPtr<FManagedArrayCollection> CubeCollection = MakeFleshCubeRestCollection(/*NumCells =*/ 1, SlidingTestCubeSize,
			FVector3f(Setup.TangentialOffset, 0.f, CubeBottomZ), /*VertexMass =*/ 1.f, SlidingTestCubeStiffness);
		TManagedArray<FVector3f>& CubeVertex = CubeCollection->ModifyAttribute<FVector3f>(FName("Vertex"), FGeometryCollection::VerticesGroup);
		for (int32 Index = 0; Index < CubeVertex.Num(); ++Index)
		{
			CubeVertex[Index] = Tilt.RotateVector(CubeVertex[Index]);
		}

		TArray<FSlidingTestSpring> Springs;
		for (int32 Y = 0; Y < 2; ++Y)
		{
			for (int32 X = 0; X < 2; ++X)
			{
				const int32 Corner = FleshCubeVertexIndex(X, Y, AttachedLayer, 1);
				TArray<int32, TInlineAllocator<3>> Anchors = { GetSlidingTestSheetVertex(X, Y) };
				if (Setup.bIsotropic)
				{
					Anchors.Add(GetSlidingTestSheetVertex(1 - X, Y));
					Anchors.Add(GetSlidingTestSheetVertex(X, 1 - Y));
				}
				for (const int32 Anchor : Anchors)
				{
					const FVector3f Edge = CubeVertex[Corner] - SheetPositions[Anchor];
					Springs.Add({ Corner, Anchor, Edge.Size(), FVector3f::DotProduct(Edge, Normal) });
				}
			}
		}

		// Vertex-face springs go from the corner (source) to the sheet triangle (target), whose weights put the target point on the anchor
		const FString& ConstraintNameBase = Setup.bIsotropic ? FXPBDVertexConstraints::ConstraintNameBase : FXPBDVertexFaceConstraints::ConstraintNameBase;
		const FString& ExtensionStiffnessName = Setup.bIsotropic ? FXPBDVertexConstraints::ExtensionStiffnessPropertyName : FXPBDVertexFaceConstraints::ExtensionStiffnessPropertyName;
		TArray<TArray<int32>> SourceIndices, TargetIndices;
		TArray<TArray<float>> SourceWeights, TargetWeights;
		TArray<float> SpringLengths;
		for (const FSlidingTestSpring& Spring : Springs)
		{
			SourceIndices.Add({ Spring.Corner });
			SourceWeights.Add({ 1.f });
			if (Setup.bIsotropic)
			{
				TargetIndices.Add({ Spring.Anchor });
				TargetWeights.Add({ 1.f });
			}
			else
			{
				TargetIndices.Add({ Spring.Anchor, Spring.Anchor + 1, Spring.Anchor + 4 });
				TargetWeights.Add({ 1.f, 0.f, 0.f });
			}
			SpringLengths.Add(Spring.RestLength);
		}

		const FGuid CubeGuid = FGuid::NewGuid();
		const FGuid SheetGuid = FGuid::NewGuid();
		const TSharedPtr<FManagedArrayCollection> SpringCollection = MakeShared<FManagedArrayCollection>();
		{
			FEmbeddedSpringCrossCollectionFacade SpringFacade(*SpringCollection, NAME_None);
			SpringFacade.DefineSchema();
			FEmbeddedSpringCrossCollectionConstraintFacade SpringSet = SpringFacade.AddGetSpringConstraint();
			SpringSet.Initialize(FUintVector2(1, Setup.bIsotropic ? 1 : 3), SourceIndices, SourceWeights, TargetIndices, TargetWeights, SpringLengths,
				FEmbeddedSpringBaseFacade::MakeConstraintSetName(ConstraintNameBase, CrossAssetTestSetName));
			SpringSet.SetCollectionGuids(CubeGuid, SheetGuid);

			FCollectionPropertyMutableFacade Properties(SpringCollection);
			Properties.DefineSchema();
			const FString SetNameSuffix = TEXT("_") + CrossAssetTestSetName;
			Properties.AddWeightedFloatValue(FName(ExtensionStiffnessName + SetNameSuffix), FVector2f(CrossAssetTestStiffness));
			Properties.AddValue(FName(Chaos::FDeformableCrossAssetConstraints::IsAnisotropicPropertyName + SetNameSuffix), !Setup.bIsotropic);
		}

		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeSolverPropertyCollection(SlidingTestNumIterations);
		SetProperty(SolverCollection, FGaussSeidelMainConstraints::UseGaussSeidelConstraintsName, true);

		FFleshCubeTestDeformable Cube(CubeCollection, MakeFleshCubePropertyCollection());
		FDeformableSolverTestScene Scene(MakeCrossAssetTestSolverCollections(SolverCollection));
		Scene.GetSolver().SetLODInvariantCollection(SolverCollection);
		if (!Setup.bGravity)
		{
			Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		}
		const TSharedPtr<FManagedArrayCollection> SheetProperties = MakeClothPropertyCollection();
		SetWeightedProperty(SheetProperties, FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f));
		Chaos::FDeformableSimulationCloth* const Sheet = Scene.AddCloth(MoveTemp(SheetLOD), SheetProperties);
		Scene.GetSolver().AddDeformable(&Cube.Flesh);

		TArray<FDeformableCrossAssetSource> Sources;
		FDeformableCrossAssetSource& Source = Sources.AddDefaulted_GetRef();
		Source.SpringCollections.AddDefaulted_GetRef().Add(SpringCollection.ToSharedRef());
		Source.Pieces.Add(CubeGuid, &Cube.Flesh);
		Source.Pieces.Add(SheetGuid, Sheet);
		Scene.GetSolver().InitializeCrossAssetConstraints(SolverCollection, MoveTemp(Sources));

		const TArray<FSolverVec3> RestPositions = CopyPositions(Cube.Flesh.GetParticlePositions());
		FSlidingTestResult Result;
		for (int32 Frame = 0; Frame < Setup.NumFrames; ++Frame)
		{
			Scene.Simulate(1);
			const TConstArrayView<FSolverVec3> Positions = Cube.Flesh.GetParticlePositions();
			Result.bIsFinite &= AreAllFinite(Positions);
			for (int32 Index = 0; Index < Positions.Num(); ++Index)
			{
				Result.MaxDrift = FMath::Max(Result.MaxDrift, (Positions[Index] - RestPositions[Index]).Size());
			}
			for (const FSlidingTestSpring& Spring : Springs)
			{
				const FVector3f Edge = Positions[Spring.Corner] - Sheet->GetParticlePositions()[Spring.Anchor];
				Result.MaxNormalOffsetError = FMath::Max(Result.MaxNormalOffsetError, FMath::Abs(FVector3f::DotProduct(Edge, Normal) - Spring.RestNormalOffset));
				Result.MaxLengthError = FMath::Max(Result.MaxLengthError, FMath::Abs(Edge.Size() - Spring.RestLength));
			}
		}

		// Down the slope: gravity's component in the sheet plane
		const FVector3f Down(0.f, 0.f, -1.f);
		const FVector3f DownSlope = (Down - FVector3f::DotProduct(Down, Normal) * Normal).GetSafeNormal();
		FVector3f RestCentroid(0.f), Centroid(0.f);
		const TConstArrayView<FSolverVec3> Positions = Cube.Flesh.GetParticlePositions();
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			RestCentroid += RestPositions[Index];
			Centroid += Positions[Index];
		}
		Result.SlopeDisplacement = FVector3f::DotProduct(Centroid - RestCentroid, DownSlope) / (float)FMath::Max(1, Positions.Num());
		return Result;
	}
}

// Test: Static cross asset springs created by FUnifiedDeformableSolver::InitializeCrossAssetConstraints (FDeformableCrossAssetConstraints)
// Setup: Two 3x3 cloths in one solver, A kinematic, B free falling; one vertex spring set from A's corner 2 to B's corner 0, authored in the
// cross collection embedded spring schema and keyed by per asset piece guids; baseline without the springs
// Verify: The spring set becomes one XPBD weighted spring that holds B's corner on A's (zero rest length) while the baseline separates;
// the Gauss-Seidel path keeps the authored rest length; spring sets with an unknown guid are skipped
TEST_CASE("DeformableCrossAssetConstraintsSprings", "[ChaosDeformable][CrossAsset][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	SECTION("XPBDSpringHoldsFreeCloth")
	{
		float Distance[2] = { 0.f, 0.f };
		for (int32 WithSprings = 0; WithSprings < 2; ++WithSprings)
		{
			FDeformableSolverTestScene Scene;
			const FCrossAssetTestCloths Cloths = AddCrossAssetTestCloths(Scene, /*Gap =*/ 0.f);
			REQUIRE(Cloths.Pinned->GetNumActiveKinematicParticles() == 9);
			REQUIRE(Cloths.Free->GetNumActiveDynamicParticles() == 9);
			if (WithSprings)
			{
				InitializeCrossAssetTestSprings(Scene, Cloths, TSharedPtr<const FManagedArrayCollection>(), /*RestLength =*/ 0.f);
				CHECK(Scene.GetSolver().GetDeformableCrossAssetConstraints()->GetWeakConstraints().Num() == 1);
			}
			Scene.Simulate(CrossAssetTestNumFrames);
			CHECK(AreAllFinite(Cloths.Free->GetParticlePositions()));
			Distance[WithSprings] = GetCrossAssetTestDistance(Cloths);
#if CHAOS_DEBUG_DRAW
			if (WithSprings)
			{
				CheckCrossAssetStaticSpringDraw(Scene, Cloths);
			}
#endif
		}
		INFO("Corner distance: without springs " << Distance[0] << ", with springs " << Distance[1]);
		CHECK(Distance[0] > 30.f);
		CHECK(Distance[1] < 1.f);
	}

	SECTION("XPBDIgnoresAuthoredRestLength")
	{
		// The XPBD weighted springs only support zero rest lengths, so a 5 cm spring closes the gap
		FDeformableSolverTestScene Scene;
		const FCrossAssetTestCloths Cloths = AddCrossAssetTestCloths(Scene, /*Gap =*/ 5.f);
		InitializeCrossAssetTestSprings(Scene, Cloths, TSharedPtr<const FManagedArrayCollection>(), /*RestLength =*/ 5.f);
		Scene.Simulate(CrossAssetTestNumFrames);
		const float Distance = GetCrossAssetTestDistance(Cloths);
		INFO("Corner distance = " << Distance);
		CHECK(Distance < 1.f);
	}

	SECTION("GaussSeidelSpringKeepsRestLength")
	{
		REQUIRE(IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Deformable.GSMaxDxRatio")) != nullptr);
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeSolverPropertyCollection(/*NumIterations =*/ 4);
		SetProperty(SolverCollection, Chaos::Softs::FGaussSeidelMainConstraints::UseGaussSeidelConstraintsName, true);
		FDeformableSolverTestScene Scene(MakeCrossAssetTestSolverCollections(SolverCollection));
		Scene.GetSolver().SetLODInvariantCollection(SolverCollection);
		const FCrossAssetTestCloths Cloths = AddCrossAssetTestCloths(Scene, /*Gap =*/ 5.f);
		InitializeCrossAssetTestSprings(Scene, Cloths, SolverCollection, /*RestLength =*/ 5.f);
		// The GS springs are kept apart from the XPBD list
		CHECK(Scene.GetSolver().GetDeformableCrossAssetConstraints()->GetWeakConstraints().IsEmpty());

		Scene.Simulate(CrossAssetTestNumFrames);
		const float Distance = GetCrossAssetTestDistance(Cloths);
		INFO("Corner distance = " << Distance);
		CHECK(AreAllFinite(Cloths.Free->GetParticlePositions()));
		CHECK_THAT(Distance, Catch::Matchers::WithinAbs(5.f, 1.5f));
#if CHAOS_DEBUG_DRAW
		CheckCrossAssetStaticSpringDraw(Scene, Cloths);
#endif
	}

	SECTION("UnknownGuidIsSkipped")
	{
		FDeformableSolverTestScene Scene;
		const FCrossAssetTestCloths Cloths = AddCrossAssetTestCloths(Scene, /*Gap =*/ 0.f);
		const TSharedPtr<FManagedArrayCollection> Springs = MakeCrossAssetTestSprings(FGuid::NewGuid(), FGuid::NewGuid(), 0.f);
		TArray<Chaos::Softs::FDeformableCrossAssetSource> Sources;
		Chaos::Softs::FDeformableCrossAssetSource& Source = Sources.AddDefaulted_GetRef();
		Source.SpringCollections.AddDefaulted_GetRef().Add(Springs.ToSharedRef());
		Source.Pieces.Add(FGuid::NewGuid(), Cloths.Pinned);
		Scene.GetSolver().InitializeCrossAssetConstraints(TSharedPtr<const FManagedArrayCollection>(), MoveTemp(Sources));
		CHECK(Scene.GetSolver().GetDeformableCrossAssetConstraints()->GetWeakConstraints().IsEmpty());
		Scene.Simulate(2);
		CHECK(AreAllFinite(Cloths.Free->GetParticlePositions()));
	}
}

// Test: Gauss-Seidel cross asset sliding (anisotropic vertex-face) springs authored as spring rows (FDeformableCrossAssetConstraints)
// Setup: A pinned 3x3 cloth sheet and a free 1-cell flesh cube, each corner of the cube face on the sheet side held by an authored
// spring to a sheet triangle anchored on the vertex below it; the authored rest length is the full corner to anchor distance
// Verify: The rest pose holds on either side of the triangle normal and with oblique springs; on a 30 degree sheet the cube slides
// down while keeping its normal offset; braced isotropic springs keep their full lengths and hold the cube in place
TEST_CASE("DeformableCrossAssetConstraintsSlidingSprings", "[ChaosDeformable][CrossAsset][GaussSeidel]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	REQUIRE(IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Deformable.GSMaxDxRatio")) != nullptr);

	SECTION("RestPoseHolds")
	{
		struct FCase
		{
			const TCHAR* Name;
			bool bPositiveNormalSide;
			float TangentialOffset;
		};
		const FCase Cases[] =
		{
			{ TEXT("PositiveNormalSide"), true, 0.f },
			{ TEXT("NegativeNormalSide"), false, 0.f },
			{ TEXT("Oblique"), true, 2.f * SlidingTestOffset },
		};
		for (const FCase& Case : Cases)
		{
			FSlidingTestSetup Setup;
			Setup.bPositiveNormalSide = Case.bPositiveNormalSide;
			Setup.TangentialOffset = Case.TangentialOffset;
			const FSlidingTestResult Result = RunSlidingTest(Setup);
			INFO(TCHAR_TO_UTF8(Case.Name) << ": max drift " << Result.MaxDrift << " cm, normal offset error " << Result.MaxNormalOffsetError << " cm");
			CHECK(Result.bIsFinite);
			CHECK(Result.MaxDrift < 1.e-3f);
		}
	}

	SECTION("SlidesTangentially")
	{
		for (int32 PositiveSide = 0; PositiveSide < 2; ++PositiveSide)
		{
			FSlidingTestSetup Setup;
			Setup.bPositiveNormalSide = PositiveSide != 0;
			Setup.TiltDegrees = SlidingTestTiltDegrees;
			Setup.bGravity = true;
			Setup.NumFrames = SlidingTestSlideFrames;
			const FSlidingTestResult Result = RunSlidingTest(Setup);
			INFO((Setup.bPositiveNormalSide ? "Hanging under (+normal side)" : "Resting on (-normal side)") << ": slope displacement " << Result.SlopeDisplacement
				<< " cm, normal offset error " << Result.MaxNormalOffsetError << " cm");
			CHECK(Result.bIsFinite);
			CHECK(Result.SlopeDisplacement > 5.f);
			CHECK(Result.MaxNormalOffsetError < 0.1f);
		}
	}

	SECTION("IsotropicControl")
	{
		FSlidingTestSetup Setup;
		Setup.bPositiveNormalSide = false;
		Setup.TiltDegrees = SlidingTestTiltDegrees;
		Setup.bGravity = true;
		Setup.bIsotropic = true;
		Setup.NumFrames = SlidingTestSlideFrames;
		const FSlidingTestResult Result = RunSlidingTest(Setup);
		INFO("Braced isotropic springs: max length error " << Result.MaxLengthError << " cm, slope displacement " << Result.SlopeDisplacement << " cm");
		CHECK(Result.bIsFinite);
		CHECK(Result.MaxLengthError < 0.1f);
		CHECK(FMath::Abs(Result.SlopeDisplacement) < 0.5f);
	}
}

namespace ChaosDeformableTests::Private
{
	/** One pinned cloth holding two free cloths at the same place by one spring set each, and one unrelated free cloth far away, in a XPBD or Gauss-Seidel solver. */
	struct FCrossAssetRebuildTestScene
	{
		explicit FCrossAssetRebuildTestScene(bool bInGaussSeidel)
			: bGaussSeidel(bInGaussSeidel)
		{
			// The XPBD springs pull to zero length, the Gauss-Seidel ones keep the 5 cm gap they're authored with
			const float Gap = bGaussSeidel ? 5.f : 0.f;
			TSharedPtr<FManagedArrayCollection> SolverCollection;
			if (bGaussSeidel)
			{
				SolverCollection = MakeSolverPropertyCollection(/*NumIterations =*/ 4);
				SetProperty(SolverCollection, Chaos::Softs::FGaussSeidelMainConstraints::UseGaussSeidelConstraintsName, true);
				Scene = MakeUnique<FDeformableSolverTestScene>(MakeCrossAssetTestSolverCollections(SolverCollection));
				Scene->GetSolver().SetLODInvariantCollection(SolverCollection);
			}
			else
			{
				Scene = MakeUnique<FDeformableSolverTestScene>();
			}
			const FCrossAssetTestCloths Cloths = AddCrossAssetTestCloths(*Scene, Gap);
			Pinned = Cloths.Pinned;
			FreeA = Cloths.Free;
			FreeB = Scene->AddCloth(MakeGridLOD(3, 3, CrossAssetTestSpacing, FVector3f(2.f * CrossAssetTestSpacing + Gap, 0.f, 0.f)), MakeClothPropertyCollection());
			Unrelated = Scene->AddCloth(MakeGridLOD(3, 3, CrossAssetTestSpacing, FVector3f(0.f, 1000.f, 0.f)), MakeClothPropertyCollection());

			const FGuid PinnedGuid = FGuid::NewGuid();
			const FGuid FreeAGuid = FGuid::NewGuid();
			const FGuid FreeBGuid = FGuid::NewGuid();
			TArray<Chaos::Softs::FDeformableCrossAssetSource> Sources;
			Chaos::Softs::FDeformableCrossAssetSource& Source = Sources.AddDefaulted_GetRef();
			Source.SpringCollections.AddDefaulted_GetRef().Add(MakeCrossAssetTestSprings(PinnedGuid, FreeAGuid, Gap).ToSharedRef());
			Source.SpringCollections.AddDefaulted_GetRef().Add(MakeCrossAssetTestSprings(PinnedGuid, FreeBGuid, Gap).ToSharedRef());
			Source.Pieces.Add(PinnedGuid, Pinned);
			Source.Pieces.Add(FreeAGuid, FreeA);
			Source.Pieces.Add(FreeBGuid, FreeB);
			Source.Pieces.Add(FGuid::NewGuid(), Unrelated);
			Scene->GetSolver().InitializeCrossAssetConstraints(SolverCollection, MoveTemp(Sources));
		}

		float GetDistance(Chaos::FDeformableSimulationCloth* Free) const
		{
			return GetCrossAssetTestDistance(FCrossAssetTestCloths{ Pinned, Free });
		}

		/** Whether the free cloth is held by its spring: on the pinned corner for XPBD, at the authored 5 cm for Gauss-Seidel. */
		bool IsHeld(Chaos::FDeformableSimulationCloth* Free) const
		{
			const float Distance = GetDistance(Free);
			return bGaussSeidel ? FMath::Abs(Distance - 5.f) < 1.5f : Distance < 1.f;
		}

		int32 GetNumXPBDSprings()
		{
			return Scene->GetSolver().GetDeformableCrossAssetConstraints()->GetWeakConstraints().Num();
		}

		bool bGaussSeidel = false;
		TUniquePtr<FDeformableSolverTestScene> Scene;
		Chaos::FDeformableSimulationCloth* Pinned = nullptr;
		Chaos::FDeformableSimulationCloth* FreeA = nullptr;
		Chaos::FDeformableSimulationCloth* FreeB = nullptr;
		Chaos::FDeformableSimulationCloth* Unrelated = nullptr;
	};
}

// Test: Cross asset springs across FUnifiedDeformableSolver::RefreshDeformables and RemoveDeformable
// Setup: A pinned cloth holding two free cloths by one spring set each, plus an unrelated free cloth, in a XPBD and a Gauss-Seidel solver
// Verify: A refresh rebuilds the springs for the new soft body ids; removing a piece drops only its springs, the others keep holding;
// the XPBD removal keeps the other pieces' soft body ids (the Gauss-Seidel one rebuilds everything)
TEST_CASE("DeformableCrossAssetConstraintsRebuild", "[ChaosDeformable][CrossAsset][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	for (const bool bGaussSeidel : { false, true })
	{
		DYNAMIC_SECTION((bGaussSeidel ? "GaussSeidel" : "XPBD"))
		{
			SECTION("RefreshKeepsSprings")
			{
				FCrossAssetRebuildTestScene Test(bGaussSeidel);
				Test.Scene->Simulate(2);
				Test.Scene->GetSolver().RefreshDeformables();
				CHECK(Test.GetNumXPBDSprings() == (bGaussSeidel ? 0 : 2));
				Test.Scene->Simulate(CrossAssetTestNumFrames);
				INFO("Distances: A " << Test.GetDistance(Test.FreeA) << ", B " << Test.GetDistance(Test.FreeB));
				CHECK(AreAllFinite(Test.FreeA->GetParticlePositions()));
				CHECK(Test.IsHeld(Test.FreeA));
				CHECK(Test.IsHeld(Test.FreeB));
			}

			SECTION("RemoveUnrelatedKeepsSprings")
			{
				FCrossAssetRebuildTestScene Test(bGaussSeidel);
				const TArray<int32> PinnedParticleRangeIds = Test.Pinned->GetParticleRangeIds();
				const TArray<int32> FreeAParticleRangeIds = Test.FreeA->GetParticleRangeIds();
				Test.Scene->GetSolver().RemoveDeformable(Test.Unrelated);
				if (!bGaussSeidel)
				{
					CHECK(Test.Pinned->GetParticleRangeIds() == PinnedParticleRangeIds);
					CHECK(Test.FreeA->GetParticleRangeIds() == FreeAParticleRangeIds);
					CHECK(Test.GetNumXPBDSprings() == 2);
				}
				Test.Scene->Simulate(CrossAssetTestNumFrames);
				INFO("Distances: A " << Test.GetDistance(Test.FreeA) << ", B " << Test.GetDistance(Test.FreeB));
				CHECK(Test.Unrelated->GetSolver() == nullptr);
				CHECK(Test.IsHeld(Test.FreeA));
				CHECK(Test.IsHeld(Test.FreeB));
			}

			SECTION("RemoveHeldPieceDropsOnlyItsSprings")
			{
				FCrossAssetRebuildTestScene Test(bGaussSeidel);
				Test.Scene->Simulate(2);
				Test.Scene->GetSolver().RemoveDeformable(Test.FreeA);
				if (!bGaussSeidel)
				{
					CHECK(Test.GetNumXPBDSprings() == 1);
				}
				Test.Scene->Simulate(CrossAssetTestNumFrames);
				INFO("Distance B " << Test.GetDistance(Test.FreeB));
				CHECK(AreAllFinite(Test.FreeB->GetParticlePositions()));
				CHECK(Test.IsHeld(Test.FreeB));
				// The unrelated cloth keeps falling freely
				CHECK(GetAveragePosition(Test.Unrelated->GetParticlePositions()).Z < -5.f);
			}

			SECTION("RemovePinnedDropsAllItsSprings")
			{
				FCrossAssetRebuildTestScene Test(bGaussSeidel);
				Test.Scene->GetSolver().RemoveDeformable(Test.Pinned);
				CHECK(Test.GetNumXPBDSprings() == 0);
				Test.Scene->Simulate(CrossAssetTestNumFrames);
				// Without the springs the free cloths fall like the unrelated one
				const float FallA = GetAveragePosition(Test.FreeA->GetParticlePositions()).Z;
				const float FallUnrelated = GetAveragePosition(Test.Unrelated->GetParticlePositions()).Z;
				INFO("Average Z: A " << FallA << ", unrelated " << FallUnrelated);
				CHECK(AreAllFinite(Test.FreeA->GetParticlePositions()));
				CHECK_THAT(FallA, Catch::Matchers::WithinAbs(FallUnrelated, 1.e-2f));
			}

			SECTION("RemoveThenAddAgainRecyclesSoftBodies")
			{
				FCrossAssetRebuildTestScene Test(bGaussSeidel);
				const int32 NumSoftBodies = Test.Scene->GetEvolution().GetNumSoftBody();
				Test.Scene->GetSolver().RemoveDeformable(Test.Unrelated);
				Test.Scene->GetSolver().AddDeformable(Test.Unrelated);
				CHECK(Test.Scene->GetEvolution().GetNumSoftBody() == NumSoftBodies);
				Test.Scene->Simulate(CrossAssetTestNumFrames);
				CHECK(AreAllFinite(Test.Unrelated->GetParticlePositions()));
				CHECK(GetAveragePosition(Test.Unrelated->GetParticlePositions()).Z < -5.f);
				CHECK(Test.IsHeld(Test.FreeA));
			}
		}
	}
}

namespace ChaosDeformableTests::Private
{
	// Asset collision and solver config node values of the ClothTest slide collision test deformable asset
	constexpr float AssetCollisionTestStiffness = 10000.f;
	constexpr float AssetCollisionTestSearchRadius = 5.f;
	constexpr float AssetCollisionTestRepulsionRadius = 3.f;
	constexpr int32 AssetCollisionTestNumIterations = 5;
	constexpr int32 AssetCollisionTestMaxNumIterations = 10;
	constexpr int32 AssetCollisionTestNumSubsteps = 5;
	constexpr float AssetCollisionTestOmegaSOR = 1.6f;
	// Starting gap of the cube above the cloth in DeformableOffsetGeometricContact
	constexpr float AssetCollisionTestGap = 5.f;
	constexpr int32 AssetCollisionTestPlateNumVertices = 13;
	const FVector3f AssetCollisionTestPlateOrigin(-60.f, -60.f, 0.f);
	// Off the plate vertices and cell diagonals, so every sheet particle lands inside a plate triangle
	const FVector3f AssetCollisionTestInCellOffset(2.5f, 7.5f, 0.f);
	// Float precision at these coordinates is ~1e-5 cm, the rest is room for the barrier's unconverged residual
	constexpr float AssetCollisionTestPenetrationTolerance = 1.e-2f;

	/**
	 * Kinematic plate (13x13 grid, CrossAssetTestSpacing) through the origin and a free 3x3 sheet AssetCollisionTestGap above it, in a Gauss-Seidel
	 * solver with asset collisions; the whole scene tilted about X by TiltDegrees.
	 */
	struct FAssetCollisionTestScene
	{
		FAssetCollisionTestScene(bool bUseAssetCollisions, float TiltDegrees, const FVector3f& SheetCellCorner)
		{
			using namespace Chaos::Softs;

			const FQuat4f Tilt(FVector3f::XAxisVector, FMath::DegreesToRadians(TiltDegrees));
			Normal = Tilt.RotateVector(FVector3f::ZAxisVector);
			const FVector3f Down(0.f, 0.f, -1.f);
			DownSlope = (Down - FVector3f::DotProduct(Down, Normal) * Normal).GetSafeNormal();

			const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeSolverPropertyCollection(AssetCollisionTestNumIterations, AssetCollisionTestNumSubsteps);
			SetProperty(SolverCollection, FName("MaxNumIterations"), AssetCollisionTestMaxNumIterations);
			SetProperty(SolverCollection, FGaussSeidelMainConstraints::UseGaussSeidelConstraintsName, true);
			SetProperty(SolverCollection, FName("AccelerateSolverUsingSOR"), true);
			SetProperty(SolverCollection, FName("OmegaSOR"), AssetCollisionTestOmegaSOR);
			SetProperty(SolverCollection, FCrossAssetDynamicSpringConstraintCreator::UseAssetCollisionsName, bUseAssetCollisions);
			SetProperty(SolverCollection, FCrossAssetDynamicSpringConstraintCreator::AssetCollisionStiffnessName, AssetCollisionTestStiffness);
			SetProperty(SolverCollection, FCrossAssetDynamicSpringConstraintCreator::AssetCollisionSearchRadiusName, AssetCollisionTestSearchRadius);
			SetProperty(SolverCollection, FCrossAssetDynamicSpringConstraintCreator::AssetCollisionRepulsionRadiusName, AssetCollisionTestRepulsionRadius);
			Scene = MakeUnique<FDeformableSolverTestScene>(MakeCrossAssetTestSolverCollections(SolverCollection));
			Scene->GetSolver().SetLODInvariantCollection(SolverCollection);

			auto MakeTiltedGridLOD = [&Tilt](int32 NumVertices, const FVector3f& Origin)
			{
				FFakeMeshLOD LOD = MakeGridLOD(NumVertices, NumVertices, CrossAssetTestSpacing, Origin);
				for (int32 Index = 0; Index < LOD.Positions.Num(); ++Index)
				{
					LOD.Positions[Index] = Tilt.RotateVector(LOD.Positions[Index]);
					LOD.Normals[Index] = Tilt.RotateVector(LOD.Normals[Index]);
				}
				return LOD;
			};

			const TSharedPtr<FManagedArrayCollection> PlateProperties = MakeClothPropertyCollection();
			SetWeightedProperty(PlateProperties, FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f));
			Plate = Scene->AddCloth(MakeTiltedGridLOD(AssetCollisionTestPlateNumVertices, AssetCollisionTestPlateOrigin), PlateProperties);
			const FVector3f SheetOrigin = SheetCellCorner + AssetCollisionTestInCellOffset + FVector3f(0.f, 0.f, AssetCollisionTestGap);
			Sheet = Scene->AddCloth(MakeTiltedGridLOD(3, SheetOrigin), MakeClothPropertyCollection());

			TArray<FDeformableCrossAssetSource> NoSources;
			Scene->GetSolver().InitializeCrossAssetConstraints(SolverCollection, MoveTemp(NoSources));
			// Consume the first frame start pose reset, which would zero the velocities set by Launch
			Scene->Update(0.f);
		}

		void Launch(const FVector3f& Velocity)
		{
			for (Chaos::Softs::FSolverVec3& V : Scene->GetSolver().GetParticleVsView(GetCurrentParticleRangeId(*Sheet)))
			{
				V = Velocity;
			}
		}

		/** Lowest sheet particle height above the plate plane, negative once it is past the plate. */
		float GetMinSignedDistance() const
		{
			float MinDistance = TNumericLimits<float>::Max();
			for (const Chaos::Softs::FSolverVec3& Position : Sheet->GetParticlePositions())
			{
				MinDistance = FMath::Min(MinDistance, FVector3f::DotProduct(Position, Normal));
			}
			return MinDistance;
		}

		FVector3f GetCentroid() const
		{
			return GetAveragePosition(Sheet->GetParticlePositions());
		}

		float GetAverageNormalVelocity() const
		{
			return FVector3f::DotProduct(GetAveragePosition(Sheet->GetParticleVelocities()), Normal);
		}

		TUniquePtr<FDeformableSolverTestScene> Scene;
		Chaos::FDeformableSimulationCloth* Plate = nullptr;
		Chaos::FDeformableSimulationCloth* Sheet = nullptr;
		FVector3f Normal = FVector3f::ZAxisVector;
		FVector3f DownSlope = FVector3f::ZeroVector;
	};
}

// Test: Asset collision resting contact between two soft bodies (FCrossAssetDynamicSpringConstraintCreator, Gauss-Seidel repulsion springs)
// Setup: A free 3x3 cloth sheet dropped from 5 cm above a kinematic plate cloth, asset collision and solver config node defaults
// Verify: No sheet particle goes below the plate; the sheet comes to rest in contact (within the repulsion radius) and stops moving
TEST_CASE("DeformableAssetCollisionRestingContact", "[ChaosDeformable][CrossAsset][GaussSeidel][AssetCollision]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
	const FScopedCVar EdgeEdge(TEXT("p.Chaos.Deformable.UseOffsetGeometricContactEdgeEdge"), TEXT("0"));
	REQUIRE(OffsetContact.IsValid());

	// 2 s at the fixture's 30 fps, of which the last 1/3 s must be still
	constexpr int32 NumFrames = 60;
	constexpr int32 NumSettledFrames = 10;

	FAssetCollisionTestScene Test(/*bUseAssetCollisions =*/ true, /*TiltDegrees =*/ 0.f, FVector3f(-10.f, -10.f, 0.f));
	REQUIRE(Test.Plate->GetNumActiveKinematicParticles() == AssetCollisionTestPlateNumVertices * AssetCollisionTestPlateNumVertices);

	float MinSignedDistance = TNumericLimits<float>::Max();
	TArray<float> CentroidHeights;
	bool bIsFinite = true;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		Test.Scene->Simulate(1);
		bIsFinite &= AreAllFinite(Test.Sheet->GetParticlePositions());
		MinSignedDistance = FMath::Min(MinSignedDistance, Test.GetMinSignedDistance());
		CentroidHeights.Add(FVector3f::DotProduct(Test.GetCentroid(), Test.Normal));
	}

	float SettledHeightChange = 0.f;
	for (int32 Frame = NumFrames - NumSettledFrames; Frame < NumFrames; ++Frame)
	{
		SettledHeightChange = FMath::Max(SettledHeightChange, FMath::Abs(CentroidHeights[Frame] - CentroidHeights.Last()));
	}
	const float NormalVelocity = Test.GetAverageNormalVelocity();
	INFO("Min signed distance " << MinSignedDistance << " cm, final centroid height " << CentroidHeights.Last() << " cm, height change over the last "
		<< NumSettledFrames << " frames " << SettledHeightChange << " cm, normal velocity " << NormalVelocity << " cm/s");
	CHECK(bIsFinite);
	CHECK(MinSignedDistance >= -AssetCollisionTestPenetrationTolerance);
	CHECK(CentroidHeights.Last() <= AssetCollisionTestRepulsionRadius);
	// One frame of gravity adds g * dt = 33 cm/s and drops 1.1 cm, settled is two orders of magnitude below either
	CHECK(SettledHeightChange < 0.05f);
	CHECK(FMath::Abs(NormalVelocity) < 0.5f);
}

#if CHAOS_DEBUG_DRAW
// Test: CollisionSprings debug draw against the asset collision contacts the solver resolves
// Setup: The resting contact scene with the sheet straddling the plate edge: its first column lands on the plate, the other two miss it and fall
// Verify: The sheet particles at the end of a drawn collision spring are exactly the ones the plate holds up, and the other end lies on the plate
TEST_CASE("DeformableAssetCollisionDebugDraw", "[ChaosDeformable][CrossAsset][GaussSeidel][AssetCollision][DebugDraw]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
	const FScopedCVar EdgeEdge(TEXT("p.Chaos.Deformable.UseOffsetGeometricContactEdgeEdge"), TEXT("0"));
	REQUIRE(OffsetContact.IsValid());

	// Plate edge at X = 60: sheet columns at X = 52.5 (over the plate), 62.5 and 72.5 (off it)
	FAssetCollisionTestScene Test(/*bUseAssetCollisions =*/ true, /*TiltDegrees =*/ 0.f, FVector3f(50.f, -10.f, 0.f));
	Test.Scene->Simulate(30);

	const TConstArrayView<FSolverVec3> SheetPositions = Test.Sheet->GetParticlePositions();
	const TConstArrayView<FSolverVec3> PlatePositions = Test.Plate->GetParticlePositions();
	const TSet<int32> Held = GetCrossAssetTestHeldParticles(SheetPositions, -AssetCollisionTestRepulsionRadius);
	REQUIRE(Held.Num() > 0);
	REQUIRE(Held.Num() < SheetPositions.Num());

	const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Test.Scene->GetSolver());
	const FRecordingDebugDraw Draw = RecordDebugDraw(*Test.Scene, EDeformableDebugDraw::CollisionSprings);
	TSet<int32> DrawnSheet;
	for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
	{
		// Contact triangle outlines join particles of one body; a sheet vertex contact spring joins a sheet particle to a point inside a plate triangle
		for (const bool bSheetAtStart : { true, false })
		{
			const FVector SheetEnd = bSheetAtStart ? Line.Start : Line.End;
			const FVector PlateEnd = bSheetAtStart ? Line.End : Line.Start;
			const int32 SheetIndex = FindDrawnPosition(SheetPositions, Params, SheetEnd, DebugDrawTolerance);
			if (SheetIndex != INDEX_NONE
				&& FindDrawnPosition(PlatePositions, Params, PlateEnd, DebugDrawTolerance) == INDEX_NONE
				&& FindDrawnPosition(SheetPositions, Params, PlateEnd, DebugDrawTolerance) == INDEX_NONE)
			{
				DrawnSheet.Add(SheetIndex);
				INFO("Sheet particle " << SheetIndex << " spring end on the plate at (" << PlateEnd.X << ", " << PlateEnd.Y << ", " << PlateEnd.Z << ")");
				// The plate sits on its unmoved component, at world Z = 0 up to X = 60
				CHECK(FMath::Abs(PlateEnd.Z) < DebugDrawTolerance);
				CHECK(PlateEnd.X <= 60. + DebugDrawTolerance);
			}
		}
	}
	INFO("Sheet particles held by the plate = " << Held.Num() << ", joined by a drawn collision spring = " << DrawnSheet.Num());
	CHECK(DrawnSheet.Num() == Held.Num());
	CHECK(DrawnSheet.Includes(Held));
}
#endif // CHAOS_DEBUG_DRAW

// Test: Asset collision sliding on a frictionless incline
// Setup: The resting contact scene tilted by 30 degrees, the sheet starting 5 cm above the up-slope side of the plate
// Verify: The sheet slides down with an acceleration close to g * sin(30), never goes below the plate, and keeps moving (does not stick)
TEST_CASE("DeformableAssetCollisionIncline", "[ChaosDeformable][CrossAsset][GaussSeidel][AssetCollision]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
	const FScopedCVar EdgeEdge(TEXT("p.Chaos.Deformable.UseOffsetGeometricContactEdgeEdge"), TEXT("0"));
	REQUIRE(OffsetContact.IsValid());

	// 0.5 s: about 65 cm down the slope, the sheet stays on the 120 cm plate
	constexpr int32 NumFrames = 15;
	constexpr float TiltDegrees = 30.f;

	FAssetCollisionTestScene Test(/*bUseAssetCollisions =*/ true, TiltDegrees, FVector3f(-10.f, 20.f, 0.f));
	const FVector3f StartCentroid = Test.GetCentroid();

	float MinSignedDistance = TNumericLimits<float>::Max();
	TArray<float> SlopeDisplacements;
	bool bIsFinite = true;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		Test.Scene->Simulate(1);
		bIsFinite &= AreAllFinite(Test.Sheet->GetParticlePositions());
		MinSignedDistance = FMath::Min(MinSignedDistance, Test.GetMinSignedDistance());
		SlopeDisplacements.Add(FVector3f::DotProduct(Test.GetCentroid() - StartCentroid, Test.DownSlope));
	}

	bool bKeepsSliding = true;
	for (int32 Frame = NumFrames / 2; Frame < NumFrames; ++Frame)
	{
		bKeepsSliding &= SlopeDisplacements[Frame] > SlopeDisplacements[Frame - 1];
	}

	// The tangential gravity acts from the first step, contact or not; the solver's implicit Euler moves g * dt^2 * n * (n + 1) / 2 in n steps
	const float ExpectedAcceleration = FMath::Abs(SolverTestDefaultGravityZ) * FMath::Sin(FMath::DegreesToRadians(TiltDegrees));
	const float Acceleration = 2.f * SlopeDisplacements.Last() / (SolverTestDeltaTime * SolverTestDeltaTime * (float)(NumFrames * (NumFrames + 1)));
	INFO("Down-slope acceleration " << Acceleration << " cm/s^2 (frictionless " << ExpectedAcceleration << "), displacement " << SlopeDisplacements.Last()
		<< " cm, min signed distance " << MinSignedDistance << " cm");
	CHECK(bIsFinite);
	CHECK(MinSignedDistance >= -AssetCollisionTestPenetrationTolerance);
	CHECK(bKeepsSliding);
	// The barrier only pushes along the contact normal; 15% allows for the per iteration conservative bound clamp and the unconverged barrier
	CHECK_THAT(Acceleration, Catch::Matchers::WithinRel(ExpectedAcceleration, 0.15f));
}

// Test: Asset collision tunnelling prevention for a fast approach
// Setup: The sheet 5 cm above the flat plate launched at it at 80% of the fastest approach per substep detection catches; baseline without asset collisions
// Verify: With asset collisions no sheet particle reaches the far side of the plate; without them the sheet passes through
// Detection is per substep within half the search radius and there is no continuous collision, so faster approaches are expected to tunnel
TEST_CASE("DeformableAssetCollisionFastApproach", "[ChaosDeformable][CrossAsset][GaussSeidel][AssetCollision]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const FScopedCVar OffsetContact(TEXT("p.Chaos.Deformable.UseOffsetGeometricContact"), TEXT("1"));
	const FScopedCVar EdgeEdge(TEXT("p.Chaos.Deformable.UseOffsetGeometricContactEdgeEdge"), TEXT("0"));
	REQUIRE(OffsetContact.IsValid());

	constexpr int32 NumFrames = 30;
	// Half the search radius per substep, about 375 cm/s with the asset's settings
	constexpr float MaxDetectedSpeed = 0.5f * AssetCollisionTestSearchRadius * (float)AssetCollisionTestNumSubsteps / SolverTestDeltaTime;
	constexpr float LaunchSpeed = 0.8f * MaxDetectedSpeed;

	for (const bool bUseAssetCollisions : { false, true })
	{
		DYNAMIC_SECTION((bUseAssetCollisions ? "AssetCollisions" : "NoAssetCollisions"))
		{
			FAssetCollisionTestScene Test(bUseAssetCollisions, /*TiltDegrees =*/ 0.f, FVector3f(-10.f, -10.f, 0.f));
			Test.Launch(-LaunchSpeed * Test.Normal);

			float MinSignedDistance = TNumericLimits<float>::Max();
			bool bIsFinite = true;
			for (int32 Frame = 0; Frame < NumFrames; ++Frame)
			{
				Test.Scene->Simulate(1);
				bIsFinite &= AreAllFinite(Test.Sheet->GetParticlePositions());
				MinSignedDistance = FMath::Min(MinSignedDistance, Test.GetMinSignedDistance());
			}
			INFO("Min signed distance " << MinSignedDistance << " cm");
			CHECK(bIsFinite);
			if (bUseAssetCollisions)
			{
				CHECK(MinSignedDistance >= -AssetCollisionTestPenetrationTolerance);
			}
			else
			{
				CHECK(MinSignedDistance < -AssetCollisionTestSearchRadius);
			}
		}
	}
}
