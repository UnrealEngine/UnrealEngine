// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/PBDLongRangeConstraints.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/VelocityField.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"

#if INTEL_ISPC

namespace ChaosDeformableTests::Private
{
	// Every ISPC kernel the deformable cloth path can reach, from skinning through the constraints
	const TCHAR* const ISPCParityCVarNames[] =
	{
		TEXT("p.Chaos.SkinPhysicsMesh.ISPC"),
		TEXT("p.Chaos.PreSimulationTransforms.ISPC"),
		TEXT("p.Chaos.PreSubstepInterpolation.ISPC"),
		TEXT("p.Chaos.PostIterationUpdates.ISPC"),
		TEXT("p.Chaos.CalculateBounds.ISPC"),
		TEXT("p.Chaos.DampVelocity.ISPC"),
		TEXT("p.Chaos.Spring.ISPC"),
		TEXT("p.Chaos.XPBDSpring.ISPC"),
		TEXT("p.Chaos.AxialSpring.ISPC"),
		TEXT("p.Chaos.Bending.ISPC"),
		TEXT("p.Chaos.XPBDBending.ISPC"),
		TEXT("p.Chaos.LongRange.ISPC"),
		TEXT("p.Chaos.Spherical.ISPC"),
		TEXT("p.Chaos.VelocityField.ISPC"),
		TEXT("p.Chaos.SoftBodyCollision.ISPC"),
		TEXT("p.Chaos.TriangleMesh.ISPC"),
	};

	constexpr int32 ISPCParityNumX = 6;
	constexpr int32 ISPCParityNumY = 6;
	constexpr float ISPCParitySpacing = 10.f;
	constexpr int32 ISPCParityNumFrames = 30;
	// ISPC and C++ reorder floating point operations, so only near equality is expected
	constexpr float ISPCParityTolerance = 1.e-2f;

	struct FISPCParityResult
	{
		TArray<Chaos::Softs::FSolverVec3> Positions;
		int32 NumCVarsFound = 0;
	};

	using FISPCParityConfigure = TFunctionRef<void(FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>&)>;
	using FISPCParityPerFrame = TFunctionRef<void(int32 Frame, FFakeSimulationMesh&, Chaos::Softs::FUnifiedDeformableSolver&)>;

	// Pin the first grid row through a max distance weight map, so the springs, bending and tethers have work to do
	void PinISPCParityFirstRow(FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
	{
		TArray<float> Weights;
		Weights.Init(1.f, LOD.Positions.Num());
		for (int32 X = 0; X < ISPCParityNumX; ++X)
		{
			Weights[X] = 0.f;
		}
		LOD.AddWeightMap(FName("MaxDistanceMap"), MoveTemp(Weights));
		SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f, SolverTestUnlimitedMaxDistance), TEXT("MaxDistanceMap"));
	}

	FISPCParityResult RunISPCParityScene(bool bEnableISPC, FISPCParityConfigure Configure, FISPCParityPerFrame PerFrame)
	{
		TArray<TUniquePtr<FScopedCVar>> CVars;
		FISPCParityResult Result;
		for (const TCHAR* const Name : ISPCParityCVarNames)
		{
			TUniquePtr<FScopedCVar>& CVar = CVars.Add_GetRef(MakeUnique<FScopedCVar>(Name, bEnableISPC ? TEXT("1") : TEXT("0")));
			Result.NumCVarsFound += CVar->IsValid() ? 1 : 0;
		}

		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(/*NumIterations =*/ 4, /*NumSubsteps =*/ 2) });
		FFakeMeshLOD LOD = MakeGridLOD(ISPCParityNumX, ISPCParityNumY, ISPCParitySpacing);
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		PinISPCParityFirstRow(LOD, Collection);
		Configure(LOD, Collection);

		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		for (int32 Frame = 0; Frame < ISPCParityNumFrames; ++Frame)
		{
			PerFrame(Frame, Scene.GetMesh(Cloth), Scene.GetSolver());
			Scene.Simulate(1);
		}
		Result.Positions = CopyPositions(Cloth->GetParticlePositions());
		return Result;
	}

	void CheckISPCParity(FISPCParityConfigure Configure, FISPCParityPerFrame PerFrame)
	{
		const FISPCParityResult Scalar = RunISPCParityScene(/*bEnableISPC =*/ false, Configure, PerFrame);
		const FISPCParityResult Vectorized = RunISPCParityScene(/*bEnableISPC =*/ true, Configure, PerFrame);
		INFO("ISPC cvars found: " << Vectorized.NumCVarsFound << " of " << UE_ARRAY_COUNT(ISPCParityCVarNames));
		REQUIRE(Vectorized.NumCVarsFound > 0);
		REQUIRE(Scalar.Positions.Num() == Vectorized.Positions.Num());
		CHECK(AreAllFinite(Vectorized.Positions));
		const float MaxDifference = GetMaxDistanceBetween(Scalar.Positions, Vectorized.Positions);
		INFO("Max ISPC vs C++ position difference = " << MaxDifference);
		CHECK(MaxDifference < ISPCParityTolerance);
	}

	void NoISPCParityPerFrame(int32, FFakeSimulationMesh&, Chaos::Softs::FUnifiedDeformableSolver&) {}
}

// Test: ISPC vs C++ parity of the deformable cloth path through the unified solver
// Setup: 6x6 fake grid cloth pinned along its first row, each section enabling one feature; same scene run with all ISPC cvars off then on
// Verify: Final particle positions agree within a small tolerance and stay finite
TEST_CASE("DeformableClothISPCParity", "[ChaosDeformable][Cloth][ISPC][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	SECTION("GravityAndDamping")
	{
		CheckISPCParity(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::DampingCoefficientName, FVector2f(0.2f));
			},
			NoISPCParityPerFrame);
	}

	SECTION("EdgeSprings")
	{
		CheckISPCParity(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
			},
			NoISPCParityPerFrame);
	}

	SECTION("XPBDEdgeSprings")
	{
		CheckISPCParity(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, FName("XPBDEdgeSpringStiffness"), FVector2f(100.f));
			},
			NoISPCParityPerFrame);
	}

	SECTION("BendingSprings")
	{
		CheckISPCParity(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
				SetWeightedProperty(Collection, Chaos::Softs::FPBDBendingSpringConstraints::BendingSpringStiffnessName, FVector2f(1.f));
			},
			NoISPCParityPerFrame);
	}

	SECTION("LongRangeTethers")
	{
		CheckISPCParity(
			[](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				// Tether each dynamic point to the pinned point above it in its column
				TArray<TTuple<int32, int32, float>>& Batch = LOD.Tethers.Emplace_GetRef();
				for (int32 Index = ISPCParityNumX; Index < LOD.Positions.Num(); ++Index)
				{
					const int32 AnchorIndex = Index % ISPCParityNumX;
					Batch.Emplace(AnchorIndex, Index, (LOD.Positions[Index] - LOD.Positions[AnchorIndex]).Size());
				}
				SetWeightedProperty(Collection, Chaos::Softs::FPBDLongRangeConstraints::TetherStiffnessName, FVector2f(1.f));
				SetWeightedProperty(Collection, Chaos::Softs::FPBDLongRangeConstraints::TetherScaleName, FVector2f(1.f));
			},
			NoISPCParityPerFrame);
	}

	SECTION("MaxDistanceLimit")
	{
		CheckISPCParity(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f, 5.f), TEXT("MaxDistanceMap"));
			},
			NoISPCParityPerFrame);
	}

	SECTION("WindDrag")
	{
		CheckISPCParity(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
				SetProperty(Collection, Chaos::Softs::FVelocityAndPressureField::FluidDensityName, 1.225f);
				SetWeightedProperty(Collection, Chaos::Softs::FVelocityAndPressureField::DragName, FVector2f(0.1f));
			},
			[](int32 Frame, FFakeSimulationMesh&, Chaos::Softs::FUnifiedDeformableSolver& Solver)
			{
				if (Frame == 0)
				{
					Solver.SetWindVelocity(Chaos::Softs::FSolverVec3(3.f, 0.f, 0.f));  // m/s
				}
			});
	}

	SECTION("MovingComponentSkinning")
	{
		// Moving the component exercises skinning, the pre-simulation transforms and the substep interpolation
		CheckISPCParity(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
			},
			[](int32 Frame, FFakeSimulationMesh& Mesh, Chaos::Softs::FUnifiedDeformableSolver&)
			{
				const FTransform Transform(FQuat(FVector::ZAxisVector, 0.05 * Frame), FVector(5. * Frame, 0., 0.));
				Mesh.SetComponentToWorldTransform(Transform);
				Mesh.SetReferenceBoneTransform(Transform);
			});
	}
}

#endif // INTEL_ISPC
