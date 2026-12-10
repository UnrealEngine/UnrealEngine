// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableFleshTestFixture.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "Chaos/Deformable/MuscleActivationConstraints.h"
#include "Chaos/Matrix.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/Vector.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationFlesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableInputBuffer.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Guid.h"

namespace ChaosDeformableTests::Private
{
	using Chaos::Softs::FSolverVec3;

	constexpr int32 FleshModelNumCells = 2;
	constexpr float FleshModelCellSize = 10.f;
	constexpr float FleshModelSize = FleshModelNumCells * FleshModelCellSize;
	constexpr float FleshModelVertexMass = 1.f;
	constexpr float FleshModelStiffness = 1.e5f;
	constexpr int32 FleshModelNumIterations = 10;
	constexpr int32 FleshModelNumFrames = 10;
	const FVector3f FleshModelOrigin(-FleshModelSize * 0.5f, -FleshModelSize * 0.5f, 0.f);

	enum class EFleshModelSolver : uint8
	{
		XPBD,
		GaussSeidel,
	};

	TSharedPtr<FManagedArrayCollection> MakeFleshModelSolverCollection(EFleshModelSolver SolverType)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeSolverPropertyCollection(FleshModelNumIterations);
		if (SolverType == EFleshModelSolver::GaussSeidel)
		{
			SetProperty(Collection, Chaos::Softs::FGaussSeidelMainConstraints::UseGaussSeidelConstraintsName, true);
		}
		return Collection;
	}

	TArray<TSharedPtr<const FManagedArrayCollection>> MakeFleshModelSolverCollections(const TSharedPtr<FManagedArrayCollection>& SolverCollection)
	{
		TArray<TSharedPtr<const FManagedArrayCollection>> Collections;
		Collections.Add(SolverCollection);
		return Collections;
	}

	// The flesh constraints read the solver mode from the LOD invariant collection, the evolution from the solver config;
	// the Gauss-Seidel static coloring only happens in InitializeCrossAssetConstraints
	void AddFleshModelDeformable(FDeformableSolverTestScene& Scene, FFleshCubeTestDeformable& Deformable, const TSharedPtr<FManagedArrayCollection>& SolverCollection, EFleshModelSolver SolverType)
	{
		Scene.GetSolver().SetLODInvariantCollection(SolverCollection);
		Scene.GetSolver().AddDeformable(&Deformable.Flesh);
		if (SolverType == EFleshModelSolver::GaussSeidel)
		{
			Scene.GetSolver().InitializeCrossAssetConstraints(SolverCollection, TArray<Chaos::Softs::FDeformableCrossAssetSource>());
		}
	}

	bool HasFleshModelGSMaxDxRatioCVar()
	{
		return IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Deformable.GSMaxDxRatio")) != nullptr;
	}

	struct FFleshModelResult
	{
		TArray<FSolverVec3> RestPositions;
		TArray<FSolverVec3> FinalPositions;
		float RestVolume = 0.f;
		float FinalVolume = 0.f;
		bool bHasCorotated = false;
		bool bHasGSCorotated = false;
		bool bHasGSMain = false;
	};

	/** Hang a flesh cube from its kinematic top layer, or let it fall when bPinTop is false, and record the result. */
	FFleshModelResult RunFleshModelCube(EFleshModelSolver SolverType, const TSharedPtr<FManagedArrayCollection>& Properties, bool bWithTetrahedra, bool bPinTop = true, float Stiffness = FleshModelStiffness)
	{
		const TSharedPtr<FManagedArrayCollection> RestCollection = MakeFleshCubeRestCollection(FleshModelNumCells, FleshModelCellSize, FleshModelOrigin, FleshModelVertexMass, Stiffness, bWithTetrahedra);
		if (bPinTop)
		{
			SetFleshKinematicVertices(*RestCollection, GetFleshCubeLayer(FleshModelNumCells, FleshModelNumCells));
		}
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFleshModelSolverCollection(SolverType);

		FFleshCubeTestDeformable Deformable(RestCollection, Properties);
		FDeformableSolverTestScene Scene(MakeFleshModelSolverCollections(SolverCollection));
		AddFleshModelDeformable(Scene, Deformable, SolverCollection, SolverType);

		FFleshModelResult Result;
		Chaos::FDeformableFleshConstraints* const FleshConstraints =
			Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableFleshConstraints>(GetCurrentParticleRangeId(Deformable.Flesh));
		if (FleshConstraints)
		{
			Result.bHasCorotated = FleshConstraints->GetCorotatedConstraints().IsValid();
			Result.bHasGSCorotated = FleshConstraints->GetGSCorotatedConstraints().IsValid();
			Result.bHasGSMain = FleshConstraints->GetGSMainConstraint().IsValid();
		}
		Result.RestPositions = CopyPositions(Deformable.Flesh.GetParticlePositions());
		Result.RestVolume = ComputeFleshTetVolume(*RestCollection, Result.RestPositions);

		Scene.Simulate(FleshModelNumFrames);
		Result.FinalPositions = CopyPositions(Deformable.Flesh.GetParticlePositions());
		Result.FinalVolume = ComputeFleshTetVolume(*RestCollection, Result.FinalPositions);
		return Result;
	}

	/** Muscle covering every tetrahedron of a flesh cube, fibers along Z, origin and insertion at the bottom and top centers. */
	int32 AddFleshModelMuscleAlongZ(FManagedArrayCollection& Collection)
	{
		const int32 NumTets = Collection.NumElements(FName("Tetrahedral"));
		GeometryCollection::Facades::FMuscleActivationFacade Facade(Collection);
		GeometryCollection::Facades::FMuscleActivationData Data;
		Data.GeometryGroupIndex = 0;
		for (int32 TetIndex = 0; TetIndex < NumTets; ++TetIndex)
		{
			Data.MuscleActivationElement.Add(TetIndex);
		}
		const int32 Center = FleshModelNumCells / 2;
		Data.OriginInsertionPair = FIntVector2(FleshCubeVertexIndex(Center, Center, 0, FleshModelNumCells), FleshCubeVertexIndex(Center, Center, FleshModelNumCells, FleshModelNumCells));
		Data.OriginInsertionRestLength = FleshModelSize;
		// Columns are [fiber, w1, w2], as the facade's own fiber setup builds them
		Data.FiberDirectionMatrix.Init(Chaos::PMatrix33d(Chaos::FVec3(0., 0., 1.), Chaos::FVec3(1., 0., 0.), Chaos::FVec3(0., 1., 0.)), NumTets);
		Data.ContractionVolumeScale.Init(1.f, NumTets);
		Data.FiberLengthRatioAtMaxActivation = 0.5f;
		Data.MuscleLengthRatioThresholdForMaxActivation = 0.75f;
		Data.InflationVolumeScale = 1.f;
		return Facade.AddMuscleActivationData(Data);
	}

	void PushFleshModelMuscleOverride(Chaos::FDeformableSimulationFlesh& Flesh, float Activation)
	{
		Chaos::Softs::FUnifiedDeformableInputBuffer Buffer;
		Chaos::Softs::FUnifiedDeformableInputBuffer::FMuscleActivationOverride& Override = Buffer.MuscleActivationPerGroup.AddDefaulted_GetRef();
		Override.MuscleIndices = { 0 };
		Override.MuscleActivation = { Activation };
		Flesh.PushFrameInputs(Buffer);
	}

	/** Scale the particle positions about their centroid, per axis, as a non rest start pose. */
	void ScaleFleshModelParticles(Chaos::Softs::FUnifiedDeformableSolver& Solver, int32 ParticleRangeId, const FSolverVec3& Scale)
	{
		const TArrayView<FSolverVec3> Xs = Solver.GetParticleXsView(ParticleRangeId);
		const TArrayView<Chaos::Softs::FPAndInvM> PAndInvMs = Solver.GetParticlePandInvMsView(ParticleRangeId);
		const FSolverVec3 Centroid = GetAveragePosition(Xs);
		for (int32 Index = 0; Index < Xs.Num(); ++Index)
		{
			Xs[Index] = Centroid + (Xs[Index] - Centroid) * Scale;
			PAndInvMs[Index].P = Xs[Index];
		}
	}
}

// Test: FDeformableFleshConstraints elastic models through the unified solver
// Setup: 2x2x2 cell tetrahedral cube (48 Kuhn tets, 20 cm), top layer kinematic, 10 iterations, 10 frames; baseline is the same cube without tetrahedra
// Verify: The authored model is created; corotated, blended, GS corotated and GS Neo-Hookean all stay finite and keep the hanging shape and volume
TEST_CASE("DeformableFleshConstraintsModels", "[ChaosDeformable][Flesh][Constraints][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const FFleshModelResult Baseline = RunFleshModelCube(EFleshModelSolver::XPBD, MakeFleshCubePropertyCollection(), /*bWithTetrahedra =*/ false);
	const float BaselineSag = GetMaxDistanceBetween(Baseline.FinalPositions, Baseline.RestPositions);
	INFO("Baseline sag without tetrahedra = " << BaselineSag);
	REQUIRE(BaselineSag > 20.f);

	SECTION("XPBDCorotatedHoldsHangingShape")
	{
		const FFleshModelResult Result = RunFleshModelCube(EFleshModelSolver::XPBD, MakeFleshCubePropertyCollection(), /*bWithTetrahedra =*/ true);
		CHECK(Result.bHasCorotated);
		CHECK_FALSE(Result.bHasGSCorotated);
		CHECK_FALSE(Result.bHasGSMain);
		const float Sag = GetMaxDistanceBetween(Result.FinalPositions, Result.RestPositions);
		INFO("Corotated sag = " << Sag << ", volume " << Result.FinalVolume << " / " << Result.RestVolume);
		CHECK(AreAllFinite(Result.FinalPositions));
		CHECK(Sag < 0.25f * BaselineSag);
		CHECK_THAT(Result.FinalVolume, Catch::Matchers::WithinRel(Result.RestVolume, 0.15f));
	}

	SECTION("BlendedCorotatedZeroZetaMatchesCorotated")
	{
		const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
		SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::DoBlendedName, true);
		SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::BlendedZetaName, 0.f);
		const FFleshModelResult Blended = RunFleshModelCube(EFleshModelSolver::XPBD, Properties, /*bWithTetrahedra =*/ true);
		const FFleshModelResult Corotated = RunFleshModelCube(EFleshModelSolver::XPBD, MakeFleshCubePropertyCollection(), /*bWithTetrahedra =*/ true);
		CHECK(Blended.bHasCorotated);
		const float Difference = GetMaxDistanceBetween(Blended.FinalPositions, Corotated.FinalPositions);
		INFO("Max distance between blended (zeta 0) and corotated = " << Difference);
		CHECK(Difference < 1.e-3f);
	}

	// Blended corotated is B-PXPBD (Chen et al., MIG 2023), shown stable only for soft materials; its fixed point step diverges once
	// Zeta * k * dt^2 / m is large, so this uses the paper's E = 1000 and default zeta 0.5 and compares against plain corotated
	SECTION("BlendedCorotatedSoftMaterialStaysCloseToCorotated")
	{
		constexpr float SoftStiffness = 1.e3f;
		const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
		SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::DoBlendedName, true);
		SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::BlendedZetaName, 0.5f);
		const FFleshModelResult Blended = RunFleshModelCube(EFleshModelSolver::XPBD, Properties, /*bWithTetrahedra =*/ true, /*bPinTop =*/ true, SoftStiffness);
		const FFleshModelResult Corotated = RunFleshModelCube(EFleshModelSolver::XPBD, MakeFleshCubePropertyCollection(), /*bWithTetrahedra =*/ true, /*bPinTop =*/ true, SoftStiffness);
		const float BlendedSag = GetMaxDistanceBetween(Blended.FinalPositions, Blended.RestPositions);
		const float CorotatedSag = GetMaxDistanceBetween(Corotated.FinalPositions, Corotated.RestPositions);
		INFO("Soft blended sag = " << BlendedSag << ", corotated sag = " << CorotatedSag << ", blended volume " << Blended.FinalVolume << " / " << Blended.RestVolume);
		CHECK(Blended.bHasCorotated);
		CHECK(AreAllFinite(Blended.FinalPositions));
		CHECK(BlendedSag < BaselineSag);
		CHECK_THAT(BlendedSag, Catch::Matchers::WithinRel(CorotatedSag, 0.25f));
	}

	SECTION("NeohookeanIsIgnoredByXPBD")
	{
		const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
		SetProperty(Properties, Chaos::Softs::FGaussSeidelMainConstraints::UseGSNeohookeanName, true);
		const FFleshModelResult Result = RunFleshModelCube(EFleshModelSolver::XPBD, Properties, /*bWithTetrahedra =*/ true);
		// Falls back to corotated with a warning
		CHECK(Result.bHasCorotated);
		CHECK_FALSE(Result.bHasGSCorotated);
		CHECK(AreAllFinite(Result.FinalPositions));
	}

	SECTION("GaussSeidelCorotatedHoldsHangingShape")
	{
		// Guard: FDeformableFleshConstraints::CreateGSRules dereferences this cvar unchecked (the cloth path checks), so a missing cvar would crash
		REQUIRE(HasFleshModelGSMaxDxRatioCVar());
		const FFleshModelResult Result = RunFleshModelCube(EFleshModelSolver::GaussSeidel, MakeFleshCubePropertyCollection(), /*bWithTetrahedra =*/ true);
		CHECK(Result.bHasGSCorotated);
		CHECK(Result.bHasGSMain);
		CHECK_FALSE(Result.bHasCorotated);
		const float Sag = GetMaxDistanceBetween(Result.FinalPositions, Result.RestPositions);
		INFO("GS corotated sag = " << Sag << ", volume " << Result.FinalVolume << " / " << Result.RestVolume);
		CHECK(AreAllFinite(Result.FinalPositions));
		CHECK(Sag < 0.25f * BaselineSag);
		CHECK_THAT(Result.FinalVolume, Catch::Matchers::WithinRel(Result.RestVolume, 0.15f));
	}

	SECTION("GaussSeidelNeohookeanHoldsHangingShape")
	{
		REQUIRE(HasFleshModelGSMaxDxRatioCVar());
		const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
		SetProperty(Properties, Chaos::Softs::FGaussSeidelMainConstraints::UseGSNeohookeanName, true);
		const FFleshModelResult Result = RunFleshModelCube(EFleshModelSolver::GaussSeidel, Properties, /*bWithTetrahedra =*/ true);
		CHECK(Result.bHasGSCorotated);
		const float Sag = GetMaxDistanceBetween(Result.FinalPositions, Result.RestPositions);
		INFO("GS Neo-Hookean sag = " << Sag << ", volume " << Result.FinalVolume << " / " << Result.RestVolume);
		CHECK(AreAllFinite(Result.FinalPositions));
		CHECK(Sag < 0.25f * BaselineSag);
		CHECK_THAT(Result.FinalVolume, Catch::Matchers::WithinRel(Result.RestVolume, 0.15f));
	}

	SECTION("BlendedIsIgnoredByGaussSeidel")
	{
		REQUIRE(HasFleshModelGSMaxDxRatioCVar());
		const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
		SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::DoBlendedName, true);
		const FFleshModelResult Result = RunFleshModelCube(EFleshModelSolver::GaussSeidel, Properties, /*bWithTetrahedra =*/ true);
		CHECK(Result.bHasGSCorotated);
		CHECK_FALSE(Result.bHasCorotated);
		CHECK(AreAllFinite(Result.FinalPositions));
	}

	SECTION("GaussSeidelAndXPBDConvergeToSimilarPoses")
	{
		REQUIRE(HasFleshModelGSMaxDxRatioCVar());
		const FFleshModelResult XPBD = RunFleshModelCube(EFleshModelSolver::XPBD, MakeFleshCubePropertyCollection(), /*bWithTetrahedra =*/ true);
		const FFleshModelResult GaussSeidel = RunFleshModelCube(EFleshModelSolver::GaussSeidel, MakeFleshCubePropertyCollection(), /*bWithTetrahedra =*/ true);
		const float Difference = GetMaxDistanceBetween(XPBD.FinalPositions, GaussSeidel.FinalPositions);
		INFO("XPBD vs GS max difference = " << Difference);
		CHECK(AreAllFinite(XPBD.FinalPositions));
		CHECK(AreAllFinite(GaussSeidel.FinalPositions));
		CHECK(Difference < 0.25f * BaselineSag);
	}
}

// Test: FDeformableFleshConstraints rest shape recovery and kinematic pinning
// Setup: Same 2x2x2 cube, either all dynamic and stretched 1.5x along Z after being added, or with the top layer kinematic
// Verify: The corotated model pulls the stretched shape back toward rest while a cube without tetrahedra keeps it; kinematic particles stay put
TEST_CASE("DeformableFleshConstraintsRestShape", "[ChaosDeformable][Flesh][Constraints][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	SECTION("StretchedStartReturnsTowardRest")
	{
		float InitialError[2] = { 0.f, 0.f };
		float MinError[2] = { 0.f, 0.f };
		for (int32 WithTets = 0; WithTets < 2; ++WithTets)
		{
			const TSharedPtr<FManagedArrayCollection> RestCollection = MakeFleshCubeRestCollection(FleshModelNumCells, FleshModelCellSize, FleshModelOrigin, FleshModelVertexMass, FleshModelStiffness, WithTets != 0);
			const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFleshModelSolverCollection(EFleshModelSolver::XPBD);
			FFleshCubeTestDeformable Deformable(RestCollection, MakeFleshCubePropertyCollection());
			FDeformableSolverTestScene Scene(MakeFleshModelSolverCollections(SolverCollection));
			AddFleshModelDeformable(Scene, Deformable, SolverCollection, EFleshModelSolver::XPBD);

			const TArray<FSolverVec3> RestPositions = CopyPositions(Deformable.Flesh.GetParticlePositions());
			ScaleFleshModelParticles(Scene.GetSolver(), GetCurrentParticleRangeId(Deformable.Flesh), FSolverVec3(1.f, 1.f, 1.5f));
			InitialError[WithTets] = GetMaxCentroidRelativeDistance(Deformable.Flesh.GetParticlePositions(), RestPositions);
			MinError[WithTets] = InitialError[WithTets];
			for (int32 Frame = 0; Frame < FleshModelNumFrames; ++Frame)
			{
				Scene.Simulate(1);
				MinError[WithTets] = FMath::Min(MinError[WithTets], GetMaxCentroidRelativeDistance(Deformable.Flesh.GetParticlePositions(), RestPositions));
			}
			CHECK(AreAllFinite(Deformable.Flesh.GetParticlePositions()));
		}
		INFO("Shape error without tets: " << InitialError[0] << " -> min " << MinError[0] << ", with tets: " << InitialError[1] << " -> min " << MinError[1]);
		CHECK(InitialError[1] > 4.f);
		CHECK(MinError[1] < 0.5f * InitialError[1]);
		// Gravity is uniform, so a cube without an elastic model keeps its stretched shape
		CHECK(MinError[0] > 0.9f * InitialError[0]);
	}

	SECTION("KinematicTopLayerPinsBody")
	{
		const TSharedPtr<FManagedArrayCollection> RestCollection = MakeFleshCubeRestCollection(FleshModelNumCells, FleshModelCellSize, FleshModelOrigin, FleshModelVertexMass, FleshModelStiffness);
		const TArray<int32> TopLayer = GetFleshCubeLayer(FleshModelNumCells, FleshModelNumCells);
		SetFleshKinematicVertices(*RestCollection, TopLayer);
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFleshModelSolverCollection(EFleshModelSolver::XPBD);
		FFleshCubeTestDeformable Deformable(RestCollection, MakeFleshCubePropertyCollection());
		FDeformableSolverTestScene Scene(MakeFleshModelSolverCollections(SolverCollection));
		AddFleshModelDeformable(Scene, Deformable, SolverCollection, EFleshModelSolver::XPBD);

		CHECK(Deformable.Flesh.GetNumActiveKinematicParticles() == TopLayer.Num());
		CHECK(Deformable.Flesh.GetNumActiveDynamicParticles() == GetCurrentNumParticles(Deformable.Flesh) - TopLayer.Num());
		const TArray<FSolverVec3> RestPositions = CopyPositions(Deformable.Flesh.GetParticlePositions());
		Scene.Simulate(FleshModelNumFrames);

		const TConstArrayView<FSolverVec3> Positions = Deformable.Flesh.GetParticlePositions();
		const TConstArrayView<Chaos::Softs::FSolverReal> InvMasses = Deformable.Flesh.GetParticleInvMasses();
		for (const int32 VertexIndex : TopLayer)
		{
			INFO("Kinematic vertex " << VertexIndex << " moved " << (Positions[VertexIndex] - RestPositions[VertexIndex]).Size());
			CHECK(InvMasses[VertexIndex] == 0.f);
			CHECK((Positions[VertexIndex] - RestPositions[VertexIndex]).Size() < 1.e-3f);
		}
		// The hanging body stays attached instead of falling the ~60 cm of a free fall
		const float AverageDrop = GetAveragePosition(RestPositions).Z - GetAveragePosition(Positions).Z;
		INFO("Average drop = " << AverageDrop);
		CHECK(AverageDrop < 5.f);
	}
}

// Test: Muscle activation in FDeformableFleshConstraints through the unified solver
// Setup: Free 2x2x2 tetrahedral cube with one muscle over every tet, fibers along Z, 50% fiber length at full activation
// Verify: Muscle constraints exist only when a muscle mode is on; a curve override contracts the cube along the fibers and bulges it across;
// length based activation responds to a compressed origin-insertion distance; the per-particle activation is scattered
TEST_CASE("DeformableFleshConstraintsMuscleActivation", "[ChaosDeformable][Flesh][Muscle][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	const TSharedPtr<FManagedArrayCollection> RestCollection = MakeFleshCubeRestCollection(FleshModelNumCells, FleshModelCellSize, FleshModelOrigin, FleshModelVertexMass, FleshModelStiffness);
	REQUIRE(AddFleshModelMuscleAlongZ(*RestCollection) == 0);

	SECTION("MuscleConstraintsOnlyWhenEnabled")
	{
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFleshModelSolverCollection(EFleshModelSolver::XPBD);
		FFleshCubeTestDeformable Disabled(RestCollection, MakeFleshCubePropertyCollection());
		const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
		SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::OverrideMuscleActivationWithAnimatedCurvesName, true);
		FFleshCubeTestDeformable Enabled(RestCollection, Properties, /*GroupId =*/ 1);
		FDeformableSolverTestScene Scene(MakeFleshModelSolverCollections(SolverCollection));
		AddFleshModelDeformable(Scene, Disabled, SolverCollection, EFleshModelSolver::XPBD);
		AddFleshModelDeformable(Scene, Enabled, SolverCollection, EFleshModelSolver::XPBD);

		const Chaos::FDeformableFleshConstraints* const DisabledConstraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableFleshConstraints>(GetCurrentParticleRangeId(Disabled.Flesh));
		const Chaos::FDeformableFleshConstraints* const EnabledConstraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableFleshConstraints>(GetCurrentParticleRangeId(Enabled.Flesh));
		REQUIRE(DisabledConstraints != nullptr);
		REQUIRE(EnabledConstraints != nullptr);
		CHECK_FALSE(DisabledConstraints->GetMuscleActivationConstraints().IsValid());
		REQUIRE(EnabledConstraints->GetMuscleActivationConstraints().IsValid());
		CHECK(EnabledConstraints->GetMuscleActivationConstraints()->NumMuscles() == 1);

		TArray<FString> Names;
		TArray<float> Activations;
		EnabledConstraints->GetMuscleActivationStatistics(Names, Activations);
		REQUIRE(Names.Num() == 1);
		REQUIRE(Activations.Num() == 1);
		// No bone names in the rest collection, so the label falls back to the index
		CHECK(Names[0].Equals(TEXT("Muscle 0")));
		CHECK(Activations[0] == 0.f);
	}

	SECTION("CurveOverrideContractsAlongFibers")
	{
		const float Activations[2] = { 0.f, 1.f };
		// Material lengths between face centers, since the free cube may rotate and world extents would then mix axes
		constexpr int32 Center = FleshModelNumCells / 2;
		float LengthZ[2] = { 0.f, 0.f };
		float LengthX[2] = { 0.f, 0.f };
		for (int32 RunIndex = 0; RunIndex < 2; ++RunIndex)
		{
			const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFleshModelSolverCollection(EFleshModelSolver::XPBD);
			const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
			SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::OverrideMuscleActivationWithAnimatedCurvesName, true);
			FFleshCubeTestDeformable Deformable(RestCollection, Properties);
			FDeformableSolverTestScene Scene(MakeFleshModelSolverCollections(SolverCollection));
			AddFleshModelDeformable(Scene, Deformable, SolverCollection, EFleshModelSolver::XPBD);

			PushFleshModelMuscleOverride(Deformable.Flesh, Activations[RunIndex]);
			Scene.Simulate(FleshModelNumFrames);

			const TConstArrayView<FSolverVec3> Positions = Deformable.Flesh.GetParticlePositions();
			CHECK(AreAllFinite(Positions));
			LengthZ[RunIndex] = (Positions[FleshCubeVertexIndex(Center, Center, FleshModelNumCells, FleshModelNumCells)] - Positions[FleshCubeVertexIndex(Center, Center, 0, FleshModelNumCells)]).Size();
			LengthX[RunIndex] = (Positions[FleshCubeVertexIndex(FleshModelNumCells, Center, Center, FleshModelNumCells)] - Positions[FleshCubeVertexIndex(0, Center, Center, FleshModelNumCells)]).Size();

			const Chaos::FDeformableFleshConstraints* const FleshConstraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableFleshConstraints>(GetCurrentParticleRangeId(Deformable.Flesh));
			REQUIRE(FleshConstraints != nullptr);
			REQUIRE(FleshConstraints->GetMuscleActivationConstraints().IsValid());
			CHECK_THAT(FleshConstraints->GetMuscleActivationConstraints()->GetMuscleActivation(0), Catch::Matchers::WithinAbs(Activations[RunIndex], 1.e-5f));
			// Every vertex belongs to the muscle's geometry, so each carries the muscle activation
			const TArray<float>& ParticleActivation = FleshConstraints->GetParticleActivation();
			REQUIRE(ParticleActivation.Num() == GetCurrentNumParticles(Deformable.Flesh));
			for (const float Value : ParticleActivation)
			{
				CHECK_THAT(Value, Catch::Matchers::WithinAbs(Activations[RunIndex], 1.e-5f));
			}
		}
		INFO("Length Z: rest " << FleshModelSize << ", inactive " << LengthZ[0] << ", active " << LengthZ[1] << "; length X: inactive " << LengthX[0] << ", active " << LengthX[1]);
		CHECK_THAT(LengthZ[0], Catch::Matchers::WithinRel(FleshModelSize, 0.02f));
		CHECK_THAT(LengthX[0], Catch::Matchers::WithinRel(FleshModelSize, 0.02f));
		// Full activation halves the fiber length; volume preserving contraction (ContractionVolumeScale = 1) scales the cross section by 1 / sqrt(0.5)
		CHECK_THAT(LengthZ[1], Catch::Matchers::WithinRel(0.5f * FleshModelSize, 0.05f));
		CHECK_THAT(LengthX[1], Catch::Matchers::WithinRel(UE_SQRT_2 * FleshModelSize, 0.05f));
	}

	SECTION("LengthBasedActivationFollowsCompression")
	{
		float MuscleActivation[2] = { -1.f, -1.f };
		for (int32 RunIndex = 0; RunIndex < 2; ++RunIndex)
		{
			const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFleshModelSolverCollection(EFleshModelSolver::XPBD);
			const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
			SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::DoLengthBasedMuscleActivationName, true);
			FFleshCubeTestDeformable Deformable(RestCollection, Properties);
			FDeformableSolverTestScene Scene(MakeFleshModelSolverCollections(SolverCollection));
			AddFleshModelDeformable(Scene, Deformable, SolverCollection, EFleshModelSolver::XPBD);

			// Origin-insertion ratio 0.7 is past the 0.75 threshold, so the muscle is fully active on the first substep
			if (RunIndex == 1)
			{
				ScaleFleshModelParticles(Scene.GetSolver(), GetCurrentParticleRangeId(Deformable.Flesh), FSolverVec3(1.f, 1.f, 0.7f));
			}
			Scene.Simulate(1);

			const Chaos::FDeformableFleshConstraints* const FleshConstraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableFleshConstraints>(GetCurrentParticleRangeId(Deformable.Flesh));
			REQUIRE(FleshConstraints != nullptr);
			REQUIRE(FleshConstraints->GetMuscleActivationConstraints().IsValid());
			MuscleActivation[RunIndex] = (float)FleshConstraints->GetMuscleActivationConstraints()->GetMuscleActivation(0);
			CHECK(AreAllFinite(Deformable.Flesh.GetParticlePositions()));
		}
		INFO("Length based activation: rest " << MuscleActivation[0] << ", compressed " << MuscleActivation[1]);
		CHECK(MuscleActivation[0] < 0.05f);
		CHECK(MuscleActivation[1] > 0.5f);
	}

	SECTION("CurveOverrideOutOfRangeMuscleIsIgnored")
	{
		const TSharedPtr<FManagedArrayCollection> SolverCollection = MakeFleshModelSolverCollection(EFleshModelSolver::XPBD);
		const TSharedPtr<FManagedArrayCollection> Properties = MakeFleshCubePropertyCollection();
		SetProperty(Properties, Chaos::Softs::FUnifiedDeformableSolver::OverrideMuscleActivationWithAnimatedCurvesName, true);
		FFleshCubeTestDeformable Deformable(RestCollection, Properties);
		FDeformableSolverTestScene Scene(MakeFleshModelSolverCollections(SolverCollection));
		AddFleshModelDeformable(Scene, Deformable, SolverCollection, EFleshModelSolver::XPBD);

		Chaos::Softs::FUnifiedDeformableInputBuffer Buffer;
		Chaos::Softs::FUnifiedDeformableInputBuffer::FMuscleActivationOverride& Override = Buffer.MuscleActivationPerGroup.AddDefaulted_GetRef();
		Override.MuscleIndices = { 3, -1 };
		Override.MuscleActivation = { 1.f, 1.f };
		Deformable.Flesh.PushFrameInputs(Buffer);
		Scene.Simulate(2);

		const Chaos::FDeformableFleshConstraints* const FleshConstraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableFleshConstraints>(GetCurrentParticleRangeId(Deformable.Flesh));
		REQUIRE(FleshConstraints != nullptr);
		REQUIRE(FleshConstraints->GetMuscleActivationConstraints().IsValid());
		CHECK(FleshConstraints->GetMuscleActivationConstraints()->GetMuscleActivation(0) == 0.f);
		CHECK(AreAllFinite(Deformable.Flesh.GetParticlePositions()));
	}
}
