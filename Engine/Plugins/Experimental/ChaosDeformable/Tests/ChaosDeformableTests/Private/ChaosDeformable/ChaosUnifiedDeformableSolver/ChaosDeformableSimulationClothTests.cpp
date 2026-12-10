// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Common/ChaosDeformableRecordingDebugDraw.h"
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "Chaos/PBDAnimDriveConstraint.h"
#include "Chaos/PBDAxialSpringConstraints.h"
#include "Chaos/PBDCollisionSpringConstraints.h"
#include "Chaos/PBDLongRangeConstraints.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/VelocityField.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableClothConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Transform.h"
#include "Misc/CString.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"

namespace ChaosDeformableTests::Private
{
	constexpr float ClothTestSpacing = 10.f;
	constexpr int32 ClothFeatureNumX = 4;
	constexpr int32 ClothFeatureNumY = 5;
	constexpr int32 ClothFeatureNumFrames = 10;
	constexpr int32 ClothFeatureNumIterations = 8;
	constexpr int32 ClothGravityNumFrames = 10;
	constexpr float ClothFeatureMaxDistance = 5.f;
	constexpr float ClothFeatureBackstopDistance = 2.f;

	TArray<Chaos::Softs::FSolverVec3> MakeClothTestSolverPositions(TConstArrayView<FVector3f> Positions, const FVector3f& Offset = FVector3f::ZeroVector)
	{
		TArray<Chaos::Softs::FSolverVec3> Result;
		Result.Reserve(Positions.Num());
		for (const FVector3f& Position : Positions)
		{
			Result.Emplace(Position + Offset);
		}
		return Result;
	}

	// Semi-implicit Euler (V += g * dt, then X += V * dt) from rest: g * dt^2 * N * (N + 1) / 2
	Chaos::Softs::FSolverVec3 GetClothTestFreeFallDisplacement(int32 NumFrames, const Chaos::Softs::FSolverVec3& Gravity, float DeltaTime = SolverTestDeltaTime)
	{
		return Gravity * (DeltaTime * DeltaTime * (float)(NumFrames * (NumFrames + 1)) * 0.5f);
	}

	TSharedPtr<FManagedArrayCollection> MakeClothTestKinematicCollection()
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f));
		return Collection;
	}

	void AddClothTestKinematicSet(FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection, const TArray<int32>& Vertices)
	{
		TSet<int32>& Set = LOD.VertexSets.Add(TEXT("Pinned"));
		for (const int32 Vertex : Vertices)
		{
			Set.Add(Vertex);
		}
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.AddStringValue(Chaos::FDeformableSimulationCloth::KinematicVertices3DName, TEXT("Pinned"));
	}

	TArray<int32> GetClothTestRow(int32 NumX, int32 Row)
	{
		TArray<int32> Vertices;
		for (int32 X = 0; X < NumX; ++X)
		{
			Vertices.Add(Row * NumX + X);
		}
		return Vertices;
	}

	void SetClothTestMorphTarget(const TSharedPtr<FManagedArrayCollection>& Collection, const FString& MorphTargetName, float Weight)
	{
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		const int32 KeyIndex = Properties.AddValue(FName("ActiveMorphTarget"), Weight);
		Properties.SetStringValue(KeyIndex, MorphTargetName);
	}

	TArray<FFakeMeshLOD> MakeClothTestLODChain(int32 NumLODs, bool bWithTransitionData)
	{
		TArray<FFakeMeshLOD> LODs;
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			FFakeMeshLOD& LOD = LODs.Add_GetRef(MakeGridLOD(3, 3, ClothTestSpacing));
			if (bWithTransitionData)
			{
				if (LODIndex > 0)
				{
					LOD.TransitionUpSkinData = MakeIdentityTransitionSkinData(LOD.Positions.Num());
				}
				if (LODIndex < NumLODs - 1)
				{
					LOD.TransitionDownSkinData = MakeIdentityTransitionSkinData(LOD.Positions.Num());
				}
			}
		}
		return LODs;
	}

	TArray<TSharedPtr<FManagedArrayCollection>> MakeClothTestCollections(int32 NumLODs)
	{
		TArray<TSharedPtr<FManagedArrayCollection>> Collections;
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			Collections.Add(MakeClothPropertyCollection());
		}
		return Collections;
	}

	TArray<Chaos::Softs::FSolverVec3> RunClothTestSingleLODReference(int32 NumFrames)
	{
		FDeformableSolverTestScene Scene;
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), MakeClothPropertyCollection());
		Scene.Simulate(NumFrames);
		return CopyPositions(Cloth->GetParticlePositions());
	}

	struct FClothFeatureResult
	{
		TArray<Chaos::Softs::FSolverVec3> RestPositions;
		TArray<Chaos::Softs::FSolverVec3> Positions;
		TArray<Chaos::Softs::FSolverVec3> AnimationPositions;
		TArray<Chaos::Softs::FSolverVec3> Velocities;
		TArray<uint32> Indices;
		bool bHasConstraint = false;
		int32 NumKinematicParticles = 0;
	};

	const auto ClothFeatureNoConstraintCheck = [](const Chaos::FDeformableClothConstraints&) { return true; };
	const auto ClothFeatureNoSolverSetup = [](Chaos::Softs::FUnifiedDeformableSolver&) {};

	FClothFeatureResult RunClothFeature(
		TFunctionRef<void(FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>&)> Configure,
		TFunctionRef<bool(const Chaos::FDeformableClothConstraints&)> HasConstraint,
		TFunctionRef<void(Chaos::Softs::FUnifiedDeformableSolver&)> ConfigureSolver,
		float UniformMass = 1.f,
		int32 NumFrames = ClothFeatureNumFrames)
	{
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
		ConfigureSolver(Scene.GetSolver());

		FFakeMeshLOD LOD = MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing);
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection(UniformMass);
		Configure(LOD, Collection);

		FClothFeatureResult Result;
		Result.RestPositions = MakeClothTestSolverPositions(LOD.Positions);
		Result.Indices = LOD.Indices;

		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		const Chaos::FDeformableClothConstraints* const Constraints =
			Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableClothConstraints>(GetCurrentParticleRangeId(*Cloth));
		Result.bHasConstraint = Constraints && HasConstraint(*Constraints);
		Result.NumKinematicParticles = Cloth->GetNumActiveKinematicParticles();

		Scene.Simulate(NumFrames);
		Result.Positions = CopyPositions(Cloth->GetParticlePositions());
		Result.AnimationPositions = CopyPositions(Cloth->GetAnimationPositions());
		Result.Velocities = CopyPositions(Cloth->GetParticleVelocities());
		return Result;
	}

	float GetClothFeatureMaxEdgeRatio(const FClothFeatureResult& Result)
	{
		float MaxRatio = 0.f;
		for (int32 Index = 0; Index + 2 < Result.Indices.Num(); Index += 3)
		{
			for (int32 Edge = 0; Edge < 3; ++Edge)
			{
				const int32 A = (int32)Result.Indices[Index + Edge];
				const int32 B = (int32)Result.Indices[Index + (Edge + 1) % 3];
				const float RestLength = (Result.RestPositions[A] - Result.RestPositions[B]).Size();
				MaxRatio = FMath::Max(MaxRatio, (Result.Positions[A] - Result.Positions[B]).Size() / RestLength);
			}
		}
		return MaxRatio;
	}

	float GetClothFeatureEdgeLengthSum(TConstArrayView<Chaos::Softs::FSolverVec3> Positions, TConstArrayView<uint32> Indices)
	{
		float Sum = 0.f;
		for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
		{
			for (int32 Edge = 0; Edge < 3; ++Edge)
			{
				Sum += (Positions[(int32)Indices[Index + Edge]] - Positions[(int32)Indices[Index + (Edge + 1) % 3]]).Size();
			}
		}
		return Sum;
	}

	float GetClothFeatureRowAverageZ(const FClothFeatureResult& Result, int32 Row)
	{
		float Sum = 0.f;
		for (const int32 Vertex : GetClothTestRow(ClothFeatureNumX, Row))
		{
			Sum += Result.Positions[Vertex].Z;
		}
		return Sum / (float)ClothFeatureNumX;
	}

	float GetClothFeatureMinRelativeZ(const FClothFeatureResult& Result)
	{
		float MinZ = TNumericLimits<float>::Max();
		for (int32 Index = 0; Index < Result.Positions.Num(); ++Index)
		{
			MinZ = FMath::Min(MinZ, Result.Positions[Index].Z - Result.AnimationPositions[Index].Z);
		}
		return MinZ;
	}

	float GetClothFeatureMaxSpeed(const FClothFeatureResult& Result)
	{
		float MaxSpeed = 0.f;
		for (const Chaos::Softs::FSolverVec3& Velocity : Result.Velocities)
		{
			MaxSpeed = FMath::Max(MaxSpeed, Velocity.Size());
		}
		return MaxSpeed;
	}

	void PinClothFeatureFirstRow(FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
	{
		AddClothTestKinematicSet(LOD, Collection, GetClothTestRow(ClothFeatureNumX, 0));
	}
}

#if CHAOS_DEBUG_DRAW
namespace ChaosDeformableTests::Private
{
	// Puts the solver origin away from the world origin, so a draw missing the local space transform lands elsewhere
	const Chaos::FVec3 ClothDrawLocalSpaceLocation(100., -50., 30.);

	using FClothDrawEdge = TPair<int32, int32>;

	FClothDrawEdge MakeClothDrawEdge(int32 A, int32 B)
	{
		return A < B ? FClothDrawEdge(A, B) : FClothDrawEdge(B, A);
	}

	/** Triangle edges of the mesh, or only the open (single triangle) ones. */
	TSet<FClothDrawEdge> GetClothDrawEdges(TConstArrayView<uint32> Indices, bool bOpenOnly)
	{
		TMap<FClothDrawEdge, int32> NumTriangles;
		for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
		{
			for (int32 Edge = 0; Edge < 3; ++Edge)
			{
				++NumTriangles.FindOrAdd(MakeClothDrawEdge((int32)Indices[Index + Edge], (int32)Indices[Index + (Edge + 1) % 3]));
			}
		}
		TSet<FClothDrawEdge> Edges;
		for (const TPair<FClothDrawEdge, int32>& Edge : NumTriangles)
		{
			if (!bOpenOnly || Edge.Value == 1)
			{
				Edges.Add(Edge.Key);
			}
		}
		return Edges;
	}

	/** Number of drawn lines joining the world locations of both ends of one of the given edges. */
	int32 CountClothDrawLinesOnEdges(const FRecordingDebugDraw& Draw, TConstArrayView<Chaos::Softs::FSolverVec3> Positions, const FDeformableDebugDrawParams& Params, const TSet<FClothDrawEdge>& Edges)
	{
		int32 NumOnEdges = 0;
		for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
		{
			const int32 Start = FindDrawnPosition(Positions, Params, Line.Start, DebugDrawTolerance);
			const int32 End = FindDrawnPosition(Positions, Params, Line.End, DebugDrawTolerance);
			NumOnEdges += Start != INDEX_NONE && End != INDEX_NONE && Edges.Contains(MakeClothDrawEdge(Start, End)) ? 1 : 0;
		}
		return NumOnEdges;
	}

	/** Number of drawn lines starting at the world location of a position and pointing along its vector. */
	int32 CountClothDrawLinesAlongVectors(const FRecordingDebugDraw& Draw, TConstArrayView<Chaos::Softs::FSolverVec3> Positions, TConstArrayView<Chaos::Softs::FSolverVec3> Vectors, const FDeformableDebugDrawParams& Params)
	{
		int32 NumAlong = 0;
		for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
		{
			const int32 Index = FindDrawnPosition(Positions, Params, Line.Start, DebugDrawTolerance);
			NumAlong += Index != INDEX_NONE && GetAngleBetween(Line.End - Line.Start, FVector(Vectors[Index])) < DebugDrawAngleTolerance ? 1 : 0;
		}
		return NumAlong;
	}

	Chaos::Softs::FSolverReal GetClothDrawMinDistance(TConstArrayView<Chaos::Softs::FSolverVec3> A, TConstArrayView<Chaos::Softs::FSolverVec3> B)
	{
		check(A.Num() == B.Num());
		Chaos::Softs::FSolverReal MinDistance = TNumericLimits<Chaos::Softs::FSolverReal>::Max();
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			MinDistance = FMath::Min(MinDistance, (A[Index] - B[Index]).Size());
		}
		return MinDistance;
	}

	/**
	 * The Gravity arrows drawn before a step point along each dynamic particle's velocity change over that step, with one length ratio for all.
	 * Returns the measured velocity changes.
	 */
	TArray<FVector> CheckClothGravityDraw(const TSharedPtr<FManagedArrayCollection>& Collection, const Chaos::Softs::FSolverVec3& SolverGravity, FFakeMeshLOD&& LOD)
	{
		FDeformableSolverTestScene Scene;
		Scene.GetSolver().SetGravity(SolverGravity);
		Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		Scene.Simulate(1);
		const FDebugDrawStepRecord Record = RecordDebugDrawBeforeStep(Scene, *Cloth, EDeformableDebugDraw::Gravity);
		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const TConstArrayView<float> InvMasses = Cloth->GetParticleInvMasses();

		TArray<FVector> Drawn;
		TArray<FVector> Measured;
		for (int32 Index = 0; Index < InvMasses.Num(); ++Index)
		{
			if (InvMasses[Index] == 0.f)
			{
				continue;
			}
			const int32 LineIndex = FindDrawnLineStartingAt(Record.Draw, DeformableDebugDraw::GetWorldPosition(Params, Record.PositionsBeforeStep[Index]), DebugDrawTolerance);
			INFO("Particle " << Index);
			REQUIRE(LineIndex != INDEX_NONE);
			Drawn.Add(Record.Draw.GetLines()[LineIndex].End - Record.Draw.GetLines()[LineIndex].Start);
			Measured.Add(FVector(Record.VelocitiesAfterStep[Index] - Record.VelocitiesBeforeStep[Index]));
		}
		REQUIRE_FALSE(Drawn.IsEmpty());
		CHECK(Record.Draw.GetLines().Num() == Drawn.Num());
		const FDrawnVectorComparison Comparison = CompareDrawnVectors(Drawn, Measured);
		INFO("Max angle between the drawn gravity and the velocity change = " << Comparison.MaxAngle << ", drawn to measured length ratio spread = " << Comparison.GetRatioSpread());
		CHECK(Comparison.MaxAngle < DebugDrawAngleTolerance);
		CHECK(Comparison.GetRatioSpread() < DebugDrawRatioTolerance);
		return Measured;
	}

	struct FClothCouplingDrawResult
	{
		bool bReacted = false;
		bool bDrawnJoined = false;
	};

	/**
	 * The center and the candidate are the only dynamic particles of a 3x3 sheet at rest without gravity; the center is launched up at 60 cm/s.
	 * The candidate can only react through a constraint joining it to the center. Returns whether it reacted and whether a drawn line joins the two.
	 */
	FClothCouplingDrawResult RunClothCouplingDraw(EDeformableDebugDraw Mode, int32 Candidate, TFunctionRef<void(const TSharedPtr<FManagedArrayCollection>&)> AddConstraint)
	{
		using Chaos::Softs::FSolverVec3;
		constexpr int32 Center = 4;
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
		Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
		FFakeMeshLOD LOD = MakeGridLOD(3, 3, ClothTestSpacing);
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		TArray<int32> KinematicVertices;
		for (int32 Index = 0; Index < LOD.Positions.Num(); ++Index)
		{
			if (Index != Candidate && Index != Center)
			{
				KinematicVertices.Add(Index);
			}
		}
		AddClothTestKinematicSet(LOD, Collection, KinematicVertices);
		AddConstraint(Collection);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		// Consume the first frame start pose reset, which would zero the launch velocity
		Scene.Update(0.f);
		const TArray<FSolverVec3> RestPositions = CopyPositions(Cloth->GetParticlePositions());
		Scene.GetSolver().GetParticleVsView(GetCurrentParticleRangeId(*Cloth))[Center] = FSolverVec3(0.f, 0.f, 60.f);
		Scene.Simulate(1);
		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		REQUIRE((Positions[Center] - RestPositions[Center]).Size() > 10. * DebugDrawTolerance);

		FClothCouplingDrawResult Result;
		Result.bReacted = (Positions[Candidate] - RestPositions[Candidate]).Size() > DebugDrawTolerance;
		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, Mode);
		for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
		{
			const int32 Start = FindDrawnPosition(Positions, Params, Line.Start, DebugDrawTolerance);
			const int32 End = FindDrawnPosition(Positions, Params, Line.End, DebugDrawTolerance);
			Result.bDrawnJoined |= (Start == Center && End == Candidate) || (Start == Candidate && End == Center);
		}
		return Result;
	}

	/** Every non-center particle of the 3x3 sheet reacts to the lifted center exactly when a drawn line joins them; some react and some don't. */
	void CheckClothCouplingDraw(EDeformableDebugDraw Mode, TFunctionRef<void(const TSharedPtr<FManagedArrayCollection>&)> AddConstraint)
	{
		int32 NumReacted = 0;
		for (int32 Candidate = 0; Candidate < 9; ++Candidate)
		{
			if (Candidate == 4)
			{
				continue;
			}
			const FClothCouplingDrawResult Result = RunClothCouplingDraw(Mode, Candidate, AddConstraint);
			INFO("Candidate " << Candidate << " reacted = " << Result.bReacted << ", drawn joined to the center = " << Result.bDrawnJoined);
			CHECK(Result.bReacted == Result.bDrawnJoined);
			NumReacted += Result.bReacted ? 1 : 0;
		}
		// A draw of every pair, or of none, could only pass if all candidates or none reacted
		CHECK(NumReacted > 0);
		CHECK(NumReacted < 8);
	}

	// SimulationAerodynamicsConfigNode defaults: drag and lift 0.035, fluid density 1.225 kg/m3, on a 0.35 kg/m2 fabric (UChaosClothConfig density)
	void SetClothDrawProductionAerodynamics(const TSharedPtr<FManagedArrayCollection>& Collection)
	{
		SetProperty(Collection, Chaos::FDeformableSimulationCloth::MassModeName, (int32)Chaos::FDeformableSimulationBase::EMassMode::Density);
		SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(0.35f));
		SetProperty(Collection, Chaos::Softs::FVelocityAndPressureField::FluidDensityName, 1.225f);
		SetWeightedProperty(Collection, Chaos::Softs::FVelocityAndPressureField::DragName, FVector2f(0.035f));
		SetWeightedProperty(Collection, Chaos::Softs::FVelocityAndPressureField::LiftName, FVector2f(0.035f));
	}

	/** Dynamic 4x5 cloth with a full "MaxDistance" map, on a component of the given scale, reset to its start pose. */
	Chaos::FDeformableSimulationCloth* AddClothMaxDistanceDrawCloth(FDeformableSolverTestScene& Scene, double ComponentScale)
	{
		Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
		FFakeMeshLOD LOD = MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing);
		TArray<float> Weights;
		Weights.Init(1.f, LOD.Positions.Num());
		LOD.AddWeightMap(FName("MaxDistance"), MoveTemp(Weights));
		// SimulationMaxDistanceConfigNode: weighted {0, 100} cm on a "MaxDistance" map, here {0, 5} so gravity reaches the limit within a few frames
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f, ClothFeatureMaxDistance), TEXT("MaxDistance"));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		Scene.GetMesh(Cloth).SetComponentToWorldTransform(FTransform(FQuat::Identity, FVector::ZeroVector, FVector(ComponentScale)));
		Cloth->RequestReset();
		Scene.Update(0.f);
		return Cloth;
	}

	/** The component rises 3 cm per frame, so the animation pose changes every frame while gravity pushes the particles to their limit. */
	void SimulateClothMaxDistanceDrawFrames(FDeformableSolverTestScene& Scene, const Chaos::FDeformableSimulationCloth& Cloth, double ComponentScale, TArray<Chaos::Softs::FSolverVec3>& OutPreviousAnimationPositions)
	{
		for (int32 Frame = 1; Frame <= ClothFeatureNumFrames; ++Frame)
		{
			Scene.GetMesh(&Cloth).SetComponentToWorldTransform(FTransform(FQuat::Identity, FVector(0., 0., 3. * Frame), FVector(ComponentScale)));
			OutPreviousAnimationPositions = CopyPositions(Cloth.GetAnimationPositions());
			Scene.Simulate(1);
		}
	}
}
#endif // CHAOS_DEBUG_DRAW

// Test: FDeformableSimulationCloth gravity through the full solver update
// Setup: Dynamic 3x3 grid cloth with no internal constraints and zero damping, single iteration and substep
// Verify: Free fall matches the semi-implicit Euler sum; solver gravity, GravityScale and the gravity override opt-in are honored
TEST_CASE("DeformableSimulationClothGravity", "[ChaosDeformable][Cloth][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	const FScopedCVar GravityMultiplier(TEXT("p.ChaosCloth.GravityMultiplier"), TEXT("1"));
	FDeformableSolverTestScene Scene;
	TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();

	auto CheckFall = [&Scene, &Collection](const FSolverVec3& ExpectedGravity)
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), Collection);
		const TArray<FSolverVec3> RestPositions = MakeClothTestSolverPositions(Scene.GetMesh(Cloth).GetLOD(0).Positions);
		Scene.Simulate(ClothGravityNumFrames);

		const FSolverVec3 Expected = GetClothTestFreeFallDisplacement(ClothGravityNumFrames, ExpectedGravity);
		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		REQUIRE(Positions.Num() == RestPositions.Num());
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			const FSolverVec3 Displacement = Positions[Index] - RestPositions[Index];
			INFO("Particle " << Index << " displacement = (" << Displacement.X << ", " << Displacement.Y << ", " << Displacement.Z << "), expected Z = " << Expected.Z);
			CHECK((Displacement - Expected).Size() <= 1.e-3f * FMath::Max(Expected.Size(), 1.f));
		}
	};

	SECTION("FreeFallMatchesSemiImplicitEuler")
	{
		CheckFall(FSolverVec3(0.f, 0.f, SolverTestDefaultGravityZ));
	}

	SECTION("SolverGravitySetter")
	{
		Scene.GetSolver().SetGravity(FSolverVec3(0.f, 0.f, -100.f));
		CheckFall(FSolverVec3(0.f, 0.f, -100.f));
	}

	SECTION("SideGravity")
	{
		Scene.GetSolver().SetGravity(FSolverVec3(300.f, 0.f, 0.f));
		CheckFall(FSolverVec3(300.f, 0.f, 0.f));
#if CHAOS_DEBUG_DRAW
		CheckClothGravityDraw(Collection, FSolverVec3(300.f, 0.f, 0.f), MakeGridLOD(3, 3, ClothTestSpacing));
#endif
	}

	SECTION("GravityScale")
	{
		SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::GravityScaleName, FVector2f(0.5f));
		CheckFall(FSolverVec3(0.f, 0.f, 0.5f * SolverTestDefaultGravityZ));
#if CHAOS_DEBUG_DRAW
		CheckClothGravityDraw(Collection, FSolverVec3(0.f, 0.f, SolverTestDefaultGravityZ), MakeGridLOD(3, 3, ClothTestSpacing));
#endif
	}

	SECTION("GravityOverrideIgnoredWithoutSolverOptIn")
	{
		SetProperty(Collection, Chaos::FDeformableSimulationCloth::UseGravityOverrideName, true);
		SetProperty(Collection, Chaos::FDeformableSimulationCloth::GravityOverrideName, FVector3f(0.f, 0.f, -200.f));
		CheckFall(FSolverVec3(0.f, 0.f, SolverTestDefaultGravityZ));
	}

	SECTION("GravityOverrideWithSolverOptIn")
	{
		SetProperty(Collection, Chaos::FDeformableSimulationCloth::UseGravityOverrideName, true);
		SetProperty(Collection, Chaos::FDeformableSimulationCloth::GravityOverrideName, FVector3f(0.f, 0.f, -200.f));
		// The override replaces the scaled solver gravity, so the scale must not apply
		SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::GravityScaleName, FVector2f(0.5f));
		Scene.GetSolver().EnableClothGravityOverride(true);
		CheckFall(FSolverVec3(0.f, 0.f, -200.f));
	}

	SECTION("ZeroGravityStaysAtRest")
	{
		Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		CheckFall(FSolverVec3(0.f));
	}

	SECTION("SubstepsKeepFreeFallBounded")
	{
		FDeformableSolverTestScene SubstepScene({ MakeSolverPropertyCollection(/*NumIterations =*/ 1, /*NumSubsteps =*/ 4) });
		Chaos::FDeformableSimulationCloth* const Cloth = SubstepScene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), MakeClothPropertyCollection());
		SubstepScene.Simulate(ClothGravityNumFrames);
		// Four substeps per frame integrate 4 * NumFrames steps of dt / 4
		const FSolverVec3 Expected = GetClothTestFreeFallDisplacement(4 * ClothGravityNumFrames, FSolverVec3(0.f, 0.f, SolverTestDefaultGravityZ), SolverTestDeltaTime / 4.f);
		const float FallZ = GetAveragePosition(Cloth->GetParticlePositions()).Z;
		INFO("Substepped fall = " << FallZ << ", expected = " << Expected.Z);
		CHECK_THAT(FallZ, Catch::Matchers::WithinRel(Expected.Z, 1.e-3f));
	}
}

#if CHAOS_DEBUG_DRAW
// Test: Gravity debug draw with a painted gravity scale
// Setup: 3x3 grid, GravityScale {0, 1} on a "GravityScale" map painted as a gradient (SimulationGravityConfigNode map name), solver origin away from the world origin
// Verify: The arrows drawn before a step point along each particle's velocity change over it, with one length ratio for all particles
TEST_CASE("DeformableSimulationClothGravityScaleMapDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	FFakeMeshLOD LOD = MakeGridLOD(3, 3, ClothTestSpacing);
	TArray<float> Weights;
	for (int32 Index = 0; Index < LOD.Positions.Num(); ++Index)
	{
		Weights.Add((float)(Index + 1) / (float)LOD.Positions.Num());
	}
	LOD.AddWeightMap(FName("GravityScale"), MoveTemp(Weights));
	const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
	SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::GravityScaleName, FVector2f(0.f, 1.f), TEXT("GravityScale"));
	const TArray<FVector> Measured = CheckClothGravityDraw(Collection, Chaos::Softs::FSolverVec3(0.f, 0.f, SolverTestDefaultGravityZ), MoveTemp(LOD));
	// A draw of the unscaled gravity could only pass if the particles fell alike
	REQUIRE(Measured.Num() == 9);
	CHECK(Measured[8].Size() > 2. * Measured[0].Size());
}
#endif // CHAOS_DEBUG_DRAW

// Test: FDeformableSimulationCloth kinematic particles
// Setup: 3x3 grid cloths made kinematic by a zero MaxDistance, a KinematicVertices3D set or a zero weighted MaxDistance
// Verify: Kinematic particles have zero inverse mass and follow the animation; dynamic ones fall; active particle stats match
TEST_CASE("DeformableSimulationClothKinematics", "[ChaosDeformable][Cloth][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	FDeformableSolverTestScene Scene;

	SECTION("ZeroMaxDistanceIsKinematic")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), MakeClothTestKinematicCollection());
		CHECK(Cloth->GetNumActiveKinematicParticles() == 9);
		CHECK(Cloth->GetNumActiveDynamicParticles() == 0);
		for (const float InvMass : Cloth->GetParticleInvMasses())
		{
			CHECK(InvMass == 0.f);
		}
	}

	SECTION("KinematicFollowsComponent")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), MakeClothTestKinematicCollection());
		Scene.Simulate(2);
		Scene.GetMesh(Cloth).SetComponentToWorldTransform(FTransform(FVector(0., 0., 50.)));
		Scene.Simulate(1);

		const TArray<FSolverVec3> Expected = MakeClothTestSolverPositions(Scene.GetMesh(Cloth).GetLOD(0).Positions, FVector3f(0.f, 0.f, 50.f));
		CHECK(GetMaxDistanceBetween(Cloth->GetParticlePositions(), Expected) < 1.e-3f);
		CHECK(GetMaxDistanceBetween(Cloth->GetAnimationPositions(), Expected) < 1.e-3f);
		// Kinematic particles take the animation velocity, 50 cm over one frame
		for (const FSolverVec3& Velocity : Cloth->GetParticleVelocities())
		{
			CHECK_THAT(Velocity.Z, Catch::Matchers::WithinRel(50.f / SolverTestDeltaTime, 1.e-2f));
		}
	}

	SECTION("KinematicVertexSetPins")
	{
		FFakeMeshLOD LOD = MakeGridLOD(3, 3, ClothTestSpacing);
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		const TArray<int32> PinnedVertices = GetClothTestRow(3, 0);
		AddClothTestKinematicSet(LOD, Collection, PinnedVertices);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		CHECK(Cloth->GetNumActiveKinematicParticles() == 3);
		CHECK(Cloth->GetNumActiveDynamicParticles() == 6);

		Scene.Simulate(10);
		const TArray<FSolverVec3> RestPositions = MakeClothTestSolverPositions(Scene.GetMesh(Cloth).GetLOD(0).Positions);
		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		const TConstArrayView<float> InvMasses = Cloth->GetParticleInvMasses();
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			INFO("Particle " << Index << " Z = " << Positions[Index].Z);
			if (PinnedVertices.Contains(Index))
			{
				CHECK(InvMasses[Index] == 0.f);
				CHECK((Positions[Index] - RestPositions[Index]).Size() < 1.e-4f);
			}
			else
			{
				CHECK(InvMasses[Index] > 0.f);
				CHECK(Positions[Index].Z < -10.f);
			}
		}
	}

	SECTION("WeightedMaxDistancePinsZeroWeights")
	{
		FFakeMeshLOD LOD = MakeGridLOD(3, 3, ClothTestSpacing);
		TArray<float> Weights;
		Weights.Init(1.f, 9);
		for (const int32 Vertex : GetClothTestRow(3, 0))
		{
			Weights[Vertex] = 0.f;
		}
		LOD.AddWeightMap(FName("MaxDistanceMap"), MoveTemp(Weights));
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f, 100.f), TEXT("MaxDistanceMap"));

		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		CHECK(Cloth->GetNumActiveKinematicParticles() == 3);
		CHECK(Cloth->GetNumActiveDynamicParticles() == 6);
		CHECK(Cloth->GetWeightMapByName(TEXT("MaxDistanceMap")).Num() == 9);
		CHECK(Cloth->GetWeightMapByProperty(Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName).Num() == 9);
		CHECK(Cloth->GetAllWeightMapNames().Contains(TEXT("MaxDistanceMap")));
	}
}

// Test: FDeformableSimulationCloth mass modes
// Setup: Dynamic 3x3 grid, 10 cm spacing (400 cm^2), MassMode/MassValue/MinPerParticleMass set through the cloth config
// Verify: Inverse masses reported by GetParticleInvMasses match uniform, total and density (kg/m^2) modes and the min mass clamp
TEST_CASE("DeformableSimulationClothMass", "[ChaosDeformable][Cloth][Mass][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using EMassMode = Chaos::FDeformableSimulationBase::EMassMode;

	FDeformableSolverTestScene Scene;
	TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();

	auto SumMasses = [](TConstArrayView<float> InvMasses)
	{
		float Sum = 0.f;
		for (const float InvMass : InvMasses)
		{
			Sum += InvMass > 0.f ? 1.f / InvMass : 0.f;
		}
		return Sum;
	};

	SECTION("UniformMass")
	{
		SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(2.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), Collection);
		for (const float InvMass : Cloth->GetParticleInvMasses())
		{
			CHECK_THAT(InvMass, Catch::Matchers::WithinRel(0.5f, 1.e-5f));
		}
	}

	SECTION("UniformMassWeightMap")
	{
		FFakeMeshLOD LOD = MakeGridLOD(3, 3, ClothTestSpacing);
		TArray<float> Weights;
		Weights.Init(0.f, 9);
		Weights[4] = 1.f;
		LOD.AddWeightMap(FName("MassMap"), MoveTemp(Weights));
		SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(1.f, 3.f), TEXT("MassMap"));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		const TConstArrayView<float> InvMasses = Cloth->GetParticleInvMasses();
		CHECK_THAT(InvMasses[0], Catch::Matchers::WithinRel(1.f, 1.e-5f));
		CHECK_THAT(InvMasses[4], Catch::Matchers::WithinRel(1.f / 3.f, 1.e-5f));
	}

	SECTION("TotalMass")
	{
		SetProperty(Collection, Chaos::FDeformableSimulationCloth::MassModeName, (int32)EMassMode::TotalMass);
		SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(3.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), Collection);
		CHECK_THAT(SumMasses(Cloth->GetParticleInvMasses()), Catch::Matchers::WithinRel(3.f, 1.e-4f));
	}

	SECTION("DensityInKilogramsPerSquareMeter")
	{
		SetProperty(Collection, Chaos::FDeformableSimulationCloth::MassModeName, (int32)EMassMode::Density);
		SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(1.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), Collection);
		// 20 x 20 cm = 0.04 m^2
		CHECK_THAT(SumMasses(Cloth->GetParticleInvMasses()), Catch::Matchers::WithinRel(0.04f, 1.e-4f));
	}

	SECTION("MinPerParticleMassClamp")
	{
		SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(1.e-5f));
		SetProperty(Collection, Chaos::FDeformableSimulationCloth::MinPerParticleMassName, 0.001f);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), Collection);
		for (const float InvMass : Cloth->GetParticleInvMasses())
		{
			CHECK_THAT(InvMass, Catch::Matchers::WithinRel(1000.f, 1.e-4f));
		}
	}

	SECTION("KinematicKeepsMass")
	{
		SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), Collection);
		CHECK(SumMasses(Cloth->GetParticleInvMasses()) == 0.f);
	}
}

// Test: FDeformableSimulationCloth LOD switching
// Setup: 3x3 grid LOD chains with identical LODs, with or without identity transition skin data
// Verify: Only the current LOD range is active; wrapping carries the dynamic state over; missing data or skipped levels reset to the animation pose
TEST_CASE("DeformableSimulationClothLOD", "[ChaosDeformable][Cloth][LOD][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	FDeformableSolverTestScene Scene;

	SECTION("RangeIdsPerLOD")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeClothTestLODChain(3, true), MakeClothTestCollections(3));
		const TArray<int32> ParticleRangeIds = Cloth->GetParticleRangeIds();
		REQUIRE(ParticleRangeIds.Num() == 3);
		CHECK(Cloth->GetNumLODData() == 3);
		for (int32 LODIndex = 0; LODIndex < 3; ++LODIndex)
		{
			CHECK(ParticleRangeIds[LODIndex] != INDEX_NONE);
			CHECK(Scene.GetEvolution().IsSoftBodyActive(ParticleRangeIds[LODIndex]) == (LODIndex == 0));
		}
		CHECK(ParticleRangeIds[0] != ParticleRangeIds[1]);
		CHECK(ParticleRangeIds[1] != ParticleRangeIds[2]);
		CHECK(GetCurrentParticleRangeId(*Cloth) == ParticleRangeIds[0]);
	}

	SECTION("SwitchEnablesNewLOD")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeClothTestLODChain(2, true), MakeClothTestCollections(2));
		const TArray<int32> ParticleRangeIds = Cloth->GetParticleRangeIds();
		Scene.Simulate(5);
		Scene.GetMesh(Cloth).SetLODIndex(1);
		Scene.Simulate(1);

		CHECK(Cloth->GetLODIndex() == 1);
		CHECK(GetCurrentParticleRangeId(*Cloth) == ParticleRangeIds[1]);
		CHECK_FALSE(Scene.GetEvolution().IsSoftBodyActive(ParticleRangeIds[0]));
		CHECK(Scene.GetEvolution().IsSoftBodyActive(ParticleRangeIds[1]));
		CHECK(AreAllFinite(Cloth->GetParticlePositions()));
	}

	SECTION("SwitchUpWrapsDynamicState")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeClothTestLODChain(2, true), MakeClothTestCollections(2));
		Scene.Simulate(5);
		Scene.GetMesh(Cloth).SetLODIndex(1);
		Scene.Simulate(1);

		const TArray<FSolverVec3> Reference = RunClothTestSingleLODReference(6);
		const float Error = GetMaxDistanceBetween(Cloth->GetParticlePositions(), Reference);
		INFO("Max distance to the single LOD run = " << Error);
		CHECK(Error < 1.e-2f);
	}

	SECTION("SwitchDownWrapsDynamicState")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeClothTestLODChain(2, true), MakeClothTestCollections(2));
		Scene.Simulate(5);
		Scene.GetMesh(Cloth).SetLODIndex(1);
		Scene.Simulate(1);
		Scene.GetMesh(Cloth).SetLODIndex(0);
		Scene.Simulate(1);

		CHECK(Cloth->GetLODIndex() == 0);
		const TArray<FSolverVec3> Reference = RunClothTestSingleLODReference(7);
		const float Error = GetMaxDistanceBetween(Cloth->GetParticlePositions(), Reference);
		INFO("Max distance to the single LOD run = " << Error);
		CHECK(Error < 1.e-2f);
	}

	SECTION("MissingTransitionDataResets")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeClothTestLODChain(2, false), MakeClothTestCollections(2));
		Scene.Simulate(5);
		Scene.GetMesh(Cloth).SetLODIndex(1);
		Scene.Simulate(1);

		// A reset leaves a single step of fall, g * dt^2 ~= 1.1 cm, instead of the six frame fall
		const TArray<FSolverVec3> RestPositions = MakeClothTestSolverPositions(Scene.GetMesh(Cloth).GetLOD(1).Positions);
		const float Fall = GetMaxDistanceBetween(Cloth->GetParticlePositions(), RestPositions);
		INFO("Fall after the LOD switch = " << Fall);
		CHECK(Fall < 2.f);
	}

	SECTION("SkippingALODResets")
	{
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeClothTestLODChain(3, true), MakeClothTestCollections(3));
		Scene.Simulate(5);
		Scene.GetMesh(Cloth).SetLODIndex(2);
		Scene.Simulate(1);

		CHECK(Cloth->GetLODIndex() == 2);
		const TArray<FSolverVec3> RestPositions = MakeClothTestSolverPositions(Scene.GetMesh(Cloth).GetLOD(2).Positions);
		CHECK(GetMaxDistanceBetween(Cloth->GetParticlePositions(), RestPositions) < 2.f);
	}

	SECTION("SwitchUpdatesActiveCounts")
	{
		TArray<TSharedPtr<FManagedArrayCollection>> Collections = MakeClothTestCollections(2);
		SetWeightedProperty(Collections[1], Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeClothTestLODChain(2, true), Collections);
		CHECK(Cloth->GetNumActiveKinematicParticles() == 0);
		CHECK(Cloth->GetNumActiveDynamicParticles() == 9);

		Scene.GetMesh(Cloth).SetLODIndex(1);
		Scene.Update(0.f);
		CHECK(Cloth->GetNumActiveKinematicParticles() == 9);
		CHECK(Cloth->GetNumActiveDynamicParticles() == 0);
	}

	SECTION("SwitchedLODUsesItsConfig")
	{
		TArray<TSharedPtr<FManagedArrayCollection>> Collections = MakeClothTestCollections(2);
		SetWeightedProperty(Collections[1], Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(4.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeClothTestLODChain(2, true), Collections);
		CHECK_THAT(Cloth->GetParticleInvMasses()[0], Catch::Matchers::WithinRel(1.f, 1.e-5f));

		Scene.GetMesh(Cloth).SetLODIndex(1);
		Scene.Update(0.f);
		CHECK_THAT(Cloth->GetParticleInvMasses()[0], Catch::Matchers::WithinRel(0.25f, 1.e-5f));
	}
}

// Test: FDeformableSimulationCloth normals after the solver update
// Setup: Flat 3x3 grid cloth in the XY plane, kinematic and dynamic
// Verify: Particle normals stay unit length along Z with a consistent sign; animation normals follow the mesh (+Z)
TEST_CASE("DeformableSimulationClothNormals", "[ChaosDeformable][Cloth][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	FDeformableSolverTestScene Scene;
	const bool bKinematic = GENERATE(true, false);
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), bKinematic ? MakeClothTestKinematicCollection() : MakeClothPropertyCollection());
	Scene.Simulate(2);

	const TConstArrayView<FSolverVec3> Normals = Cloth->GetParticleNormals();
	REQUIRE(Normals.Num() == 9);
	const float Sign = FMath::Sign(Normals[0].Z);
	INFO("Kinematic = " << bKinematic << ", first normal Z = " << Normals[0].Z);
	CHECK(Sign != 0.f);
	for (const FSolverVec3& Normal : Normals)
	{
		CHECK_THAT(Normal.Z * Sign, Catch::Matchers::WithinAbs(1.f, 1.e-4f));
	}
	for (const FSolverVec3& AnimationNormal : Cloth->GetAnimationNormals())
	{
		CHECK_THAT(AnimationNormal.Z, Catch::Matchers::WithinAbs(1.f, 1.e-4f));
	}
}

// Test: FDeformableSimulationCloth constraint features through the solver
// Setup: 4x5 grid, 10 cm spacing, 8 iterations, 10 frames; each feature compared against a baseline run without it
// Verify: The constraint is created from the config properties and changes the result in the expected direction
TEST_CASE("DeformableSimulationClothFeatures", "[ChaosDeformable][Cloth][Constraints][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::FDeformableClothConstraints;
	using Chaos::Softs::FSolverVec3;

	const FClothFeatureResult PinnedBaseline = RunClothFeature(
		[](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection) { PinClothFeatureFirstRow(LOD, Collection); },
		ClothFeatureNoConstraintCheck, ClothFeatureNoSolverSetup);
	const FClothFeatureResult FreeBaseline = RunClothFeature(
		[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>&) {},
		ClothFeatureNoConstraintCheck, ClothFeatureNoSolverSetup);
	REQUIRE(PinnedBaseline.NumKinematicParticles == ClothFeatureNumX);
	const float BaselineStretch = GetClothFeatureMaxEdgeRatio(PinnedBaseline);
	const float BaselineFreeDisplacement = GetMaxDistanceBetween(FreeBaseline.Positions, FreeBaseline.AnimationPositions);
	INFO("Baseline stretch ratio = " << BaselineStretch << ", baseline free displacement = " << BaselineFreeDisplacement);
	REQUIRE(BaselineStretch > 3.f);

	SECTION("EdgeSprings")
	{
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				PinClothFeatureFirstRow(LOD, Collection);
				SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetEdgeSpringConstraints().IsValid(); },
			ClothFeatureNoSolverSetup);
		const float Stretch = GetClothFeatureMaxEdgeRatio(Result);
		INFO("Edge spring stretch ratio = " << Stretch);
		CHECK(Result.bHasConstraint);
		CHECK(Stretch < 1.5f);
		CHECK(Stretch < 0.5f * BaselineStretch);
		CHECK(AreAllFinite(Result.Positions));
	}

	SECTION("BendingSprings")
	{
		// Cantilever: two pinned rows, the bending springs across the second row keep the free part from hinging down
		auto ConfigureCantilever = [](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
		{
			TArray<int32> Pinned = GetClothTestRow(ClothFeatureNumX, 0);
			Pinned.Append(GetClothTestRow(ClothFeatureNumX, 1));
			AddClothTestKinematicSet(LOD, Collection, Pinned);
			SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
		};
		const FClothFeatureResult EdgeOnly = RunClothFeature(ConfigureCantilever, ClothFeatureNoConstraintCheck, ClothFeatureNoSolverSetup);
		const FClothFeatureResult Result = RunClothFeature(
			[&ConfigureCantilever](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				ConfigureCantilever(LOD, Collection);
				SetWeightedProperty(Collection, Chaos::Softs::FPBDBendingSpringConstraints::BendingSpringStiffnessName, FVector2f(1.f));
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetBendingSpringConstraints().IsValid(); },
			ClothFeatureNoSolverSetup);
		const float TipZ = GetClothFeatureRowAverageZ(Result, ClothFeatureNumY - 1);
		const float EdgeOnlyTipZ = GetClothFeatureRowAverageZ(EdgeOnly, ClothFeatureNumY - 1);
		INFO("Tip Z with bending = " << TipZ << ", edge springs only = " << EdgeOnlyTipZ);
		CHECK(Result.bHasConstraint);
		CHECK(TipZ > EdgeOnlyTipZ + 1.f);
	}

	SECTION("AreaSprings")
	{
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				PinClothFeatureFirstRow(LOD, Collection);
				SetWeightedProperty(Collection, Chaos::Softs::FPBDAreaSpringConstraints::AreaSpringStiffnessName, FVector2f(1.f));
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetAreaSpringConstraints().IsValid(); },
			ClothFeatureNoSolverSetup);
		const float Stretch = GetClothFeatureMaxEdgeRatio(Result);
		INFO("Area spring stretch ratio = " << Stretch);
		CHECK(Result.bHasConstraint);
		CHECK(Stretch < 0.5f * BaselineStretch);
	}

	SECTION("LongRangeTethers")
	{
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				PinClothFeatureFirstRow(LOD, Collection);
				// Each dynamic particle is tethered to the pinned particle of its column
				TArray<TTuple<int32, int32, float>>& Batch = LOD.Tethers.Emplace_GetRef();
				for (int32 Y = 1; Y < ClothFeatureNumY; ++Y)
				{
					for (int32 X = 0; X < ClothFeatureNumX; ++X)
					{
						Batch.Emplace(X, Y * ClothFeatureNumX + X, (float)Y * ClothTestSpacing);
					}
				}
				SetWeightedProperty(Collection, Chaos::Softs::FPBDLongRangeConstraints::TetherStiffnessName, FVector2f(1.f));
				SetWeightedProperty(Collection, Chaos::Softs::FPBDLongRangeConstraints::TetherScaleName, FVector2f(1.f));
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetLongRangeConstraints().IsValid(); },
			ClothFeatureNoSolverSetup);
		CHECK(Result.bHasConstraint);
		float MaxTetherRatio = 0.f;
		float BaselineMaxTetherRatio = 0.f;
		for (int32 Y = 1; Y < ClothFeatureNumY; ++Y)
		{
			for (int32 X = 0; X < ClothFeatureNumX; ++X)
			{
				const int32 Index = Y * ClothFeatureNumX + X;
				const float RefLength = (float)Y * ClothTestSpacing;
				MaxTetherRatio = FMath::Max(MaxTetherRatio, (Result.Positions[Index] - Result.Positions[X]).Size() / RefLength);
				BaselineMaxTetherRatio = FMath::Max(BaselineMaxTetherRatio, (PinnedBaseline.Positions[Index] - PinnedBaseline.Positions[X]).Size() / RefLength);
			}
		}
		INFO("Max tether ratio = " << MaxTetherRatio << ", baseline = " << BaselineMaxTetherRatio);
		CHECK(MaxTetherRatio < 1.01f);
		CHECK(BaselineMaxTetherRatio > 1.5f);
	}

	SECTION("MaxDistance")
	{
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				TArray<float> Weights;
				Weights.Init(1.f, LOD.Positions.Num());
				LOD.AddWeightMap(FName("MaxDistanceMap"), MoveTemp(Weights));
				SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(0.f, ClothFeatureMaxDistance), TEXT("MaxDistanceMap"));
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetMaximumDistanceConstraints().IsValid(); },
			ClothFeatureNoSolverSetup);
		const float Displacement = GetMaxDistanceBetween(Result.Positions, Result.AnimationPositions);
		INFO("Max displacement from animation = " << Displacement);
		CHECK(Result.bHasConstraint);
		CHECK(Result.NumKinematicParticles == 0);
		CHECK(Displacement <= ClothFeatureMaxDistance * 1.01f);
		CHECK(BaselineFreeDisplacement > 4.f * ClothFeatureMaxDistance);
	}

	SECTION("MaxDistancesMultiplier")
	{
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, 1) });
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(5.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing), Collection);
		Cloth->SetMaxDistancesMultiplier(0.5f);
		Scene.Simulate(ClothFeatureNumFrames);
		const float Displacement = GetMaxDistanceBetween(Cloth->GetParticlePositions(), Cloth->GetAnimationPositions());
		INFO("Max displacement with a 0.5 multiplier = " << Displacement);
		CHECK(Displacement <= 2.5f * 1.01f);
	}

	SECTION("Backstop")
	{
		// The grid's first column sits at X = 0, which the ISPC kernels must not mistake for an uncorrected particle
		const bool bUseISPC = GENERATE(true, false);
		const FScopedCVar SphericalISPC(TEXT("p.Chaos.Spherical.ISPC"), bUseISPC ? TEXT("1") : TEXT("0"));
		INFO("ISPC = " << bUseISPC);
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalBackstopConstraint::BackstopRadiusName, FVector2f(100.f));
				SetWeightedProperty(Collection, Chaos::Softs::FPBDSphericalBackstopConstraint::BackstopDistanceName, FVector2f(ClothFeatureBackstopDistance));
				SetProperty(Collection, Chaos::Softs::FPBDSphericalBackstopConstraint::UseLegacyBackstopName, false);
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetBackstopConstraints().IsValid(); },
			ClothFeatureNoSolverSetup);
		// The backstop sphere sits behind the animation normal (+Z), so falling particles stop about BackstopDistance below it
		const float MinRelativeZ = GetClothFeatureMinRelativeZ(Result);
		INFO("Lowest particle relative to the animation = " << MinRelativeZ);
		CHECK(Result.bHasConstraint);
		CHECK(MinRelativeZ >= -ClothFeatureBackstopDistance - 0.5f);
		CHECK(GetClothFeatureMinRelativeZ(FreeBaseline) < -10.f * ClothFeatureBackstopDistance);
	}

	SECTION("AnimDrive")
	{
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDAnimDriveConstraint::AnimDriveStiffnessName, FVector2f(1.f));
				SetWeightedProperty(Collection, Chaos::Softs::FPBDAnimDriveConstraint::AnimDriveDampingName, FVector2f(0.f));
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetAnimDriveConstraints().IsValid(); },
			ClothFeatureNoSolverSetup);
		const float Displacement = GetMaxDistanceBetween(Result.Positions, Result.AnimationPositions);
		INFO("Anim drive displacement = " << Displacement);
		CHECK(Result.bHasConstraint);
		CHECK(Displacement < 0.25f * BaselineFreeDisplacement);
	}

	SECTION("Damping")
	{
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::DampingCoefficientName, FVector2f(0.5f));
			},
			ClothFeatureNoConstraintCheck, ClothFeatureNoSolverSetup);
		const float Speed = GetClothFeatureMaxSpeed(Result);
		const float BaselineSpeed = GetClothFeatureMaxSpeed(FreeBaseline);
		INFO("Damped speed = " << Speed << ", undamped = " << BaselineSpeed);
		CHECK(Speed < 0.9f * BaselineSpeed);
		CHECK(Speed > 0.f);
	}

	SECTION("WindDrag")
	{
		// No gravity: only the aerodynamic force from the solver wind can move the cloth, along the wind
		constexpr float WindSpeed = 10.f;  // m/s, a strong gust (the QA Cloth_Drag map wind is ~13 m/s)
		auto ConfigureWind = [](Chaos::Softs::FUnifiedDeformableSolver& Solver)
		{
			Solver.SetGravity(FSolverVec3(0.f));
			Solver.SetWindVelocity(FSolverVec3(0.f, 0.f, WindSpeed));
		};
		// UChaosClothConfig defaults: Density mass mode at 0.35 kg/m2, fluid density 1.225 kg/m3, drag 0.035
		auto ConfigureProductionAerodynamics = [](const TSharedPtr<FManagedArrayCollection>& Collection)
		{
			SetProperty(Collection, Chaos::FDeformableSimulationCloth::MassModeName, (int32)Chaos::FDeformableSimulationBase::EMassMode::Density);
			SetWeightedProperty(Collection, Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(0.35f));
			SetProperty(Collection, Chaos::Softs::FVelocityAndPressureField::FluidDensityName, 1.225f);
		};
		const FClothFeatureResult NoDrag = RunClothFeature(
			[&ConfigureProductionAerodynamics](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				ConfigureProductionAerodynamics(Collection);
			},
			ClothFeatureNoConstraintCheck, ConfigureWind);
		const FClothFeatureResult Result = RunClothFeature(
			[&ConfigureProductionAerodynamics](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				ConfigureProductionAerodynamics(Collection);
				SetWeightedProperty(Collection, Chaos::Softs::FVelocityAndPressureField::DragName, FVector2f(0.035f));
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetVelocityAndPressureField().IsValid(); },
			ConfigureWind);
		const float AverageZ = GetAveragePosition(Result.Positions).Z;
		const float NoDragAverageZ = GetAveragePosition(NoDrag.Positions).Z;
		INFO("Average Z with drag = " << AverageZ << ", without drag = " << NoDragAverageZ);
		CHECK(Result.bHasConstraint);
		CHECK(FMath::Abs(NoDragAverageZ) < 1.e-3f);
		// Drifts with the wind, and drag can never carry the cloth further than the wind itself travels
		CHECK(AverageZ > 0.5f);
		CHECK(AverageZ < 100.f * WindSpeed * ClothFeatureNumFrames * SolverTestDeltaTime);  // m to cm
		CHECK(AreAllFinite(Result.Positions));
	}

#if CHAOS_DEBUG_DRAW
	SECTION("EdgeSpringsDraw")
	{
		// SimulationPBDEdgeSpringConfigNode default stiffness 1
		CheckClothCouplingDraw(EDeformableDebugDraw::EdgeConstraints, [](const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
			});
	}

	SECTION("BendingSpringsDraw")
	{
		// SimulationPBDBendingSpringConfigNode default stiffness 1
		CheckClothCouplingDraw(EDeformableDebugDraw::BendingConstraints, [](const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				SetWeightedProperty(Collection, Chaos::Softs::FPBDBendingSpringConstraints::BendingSpringStiffnessName, FVector2f(1.f));
			});
	}

	SECTION("MaxDistanceDraw")
	{
		const double ComponentScale = GENERATE(1., 2.);
		INFO("Component scale = " << ComponentScale);
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
		Chaos::FDeformableSimulationCloth* const Cloth = AddClothMaxDistanceDrawCloth(Scene, ComponentScale);
		TArray<FSolverVec3> PreviousAnimationPositions;
		SimulateClothMaxDistanceDrawFrames(Scene, *Cloth, ComponentScale, PreviousAnimationPositions);

		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		// A draw on the previous frame's animation pose would be off by the component rise
		REQUIRE(GetClothDrawMinDistance(Cloth->GetAnimationPositions(), PreviousAnimationPositions) > 100. * DebugDrawTolerance);
		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::MaxDistances);
		CHECK(Draw.GetLines().Num() == Positions.Num());

		// Each drawn segment is a max distance sphere: anim position to radius along the anim normal
		int32 NumOnLimit = 0;
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[Index]);
			double MinSignedDistance = TNumericLimits<double>::Max();
			for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
			{
				MinSignedDistance = FMath::Min(MinSignedDistance, (Position - Line.Start).Size() - (Line.End - Line.Start).Size());
			}
			INFO("Particle " << Index << " signed distance to the closest drawn max distance sphere = " << MinSignedDistance);
			CHECK(MinSignedDistance <= DebugDrawTolerance);
			NumOnLimit += FMath::Abs(MinSignedDistance) < DebugDrawTolerance ? 1 : 0;
		}
		CHECK(NumOnLimit > 0);
	}

	SECTION("LongRangeTethersDraw")
	{
		// The component slides sideways, carrying the pinned tether anchors, while gravity stretches every tether to its limit
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
		Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
		FFakeMeshLOD LOD = MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing);
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		PinClothFeatureFirstRow(LOD, Collection);
		TArray<TTuple<int32, int32, float>>& Batch = LOD.Tethers.Emplace_GetRef();
		for (int32 Y = 1; Y < ClothFeatureNumY; ++Y)
		{
			for (int32 X = 0; X < ClothFeatureNumX; ++X)
			{
				Batch.Emplace(X, Y * ClothFeatureNumX + X, (float)Y * ClothTestSpacing);
			}
		}
		// SimulationLongRangeAttachmentConfigNode defaults: tether stiffness and scale 1
		SetWeightedProperty(Collection, Chaos::Softs::FPBDLongRangeConstraints::TetherStiffnessName, FVector2f(1.f));
		SetWeightedProperty(Collection, Chaos::Softs::FPBDLongRangeConstraints::TetherScaleName, FVector2f(1.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		const FDeformableClothConstraints* const Constraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(GetCurrentParticleRangeId(*Cloth));
		REQUIRE(Constraints);
		const TSharedPtr<Chaos::Softs::FPBDLongRangeConstraints>& LongRange = Constraints->GetLongRangeConstraints();
		REQUIRE(LongRange.IsValid());
		for (int32 Frame = 0; Frame < ClothFeatureNumFrames; ++Frame)
		{
			Scene.GetMesh(Cloth).SetComponentToWorldTransform(FTransform(FVector(2. * Frame, 0., 0.)));
			Scene.Simulate(1);
		}

		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		const TConstArrayView<float> InvMasses = Cloth->GetParticleInvMasses();
		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::LongRangeConstraints);
		int32 NumTethers = 0;
		for (const TConstArrayView<Chaos::Softs::FPBDLongRangeConstraints::FTether>& TetherBatch : LongRange->GetTethers())
		{
			NumTethers += TetherBatch.Num();
		}
		CHECK(Draw.GetLines().Num() == NumTethers);

		int32 NumAtLimit = 0;
		for (const FRecordingDebugDraw::FLine& Line : Draw.GetLines())
		{
			const int32 Start = FindDrawnPosition(Positions, Params, Line.Start, DebugDrawTolerance);
			const int32 End = FindDrawnPosition(Positions, Params, Line.End, DebugDrawTolerance);
			INFO("Drawn tether from particle " << Start << " to particle " << End);
			REQUIRE(Start != INDEX_NONE);
			REQUIRE(End != INDEX_NONE);
			CHECK(InvMasses[Start] == 0.f);
			CHECK(InvMasses[End] > 0.f);
			const Chaos::Softs::FPBDLongRangeConstraints::FTether* DrawnTether = nullptr;
			for (const TConstArrayView<Chaos::Softs::FPBDLongRangeConstraints::FTether>& TetherBatch : LongRange->GetTethers())
			{
				for (const Chaos::Softs::FPBDLongRangeConstraints::FTether& Tether : TetherBatch)
				{
					DrawnTether = LongRange->GetStartIndex(Tether) == Start && LongRange->GetEndIndex(Tether) == End ? &Tether : DrawnTether;
				}
			}
			REQUIRE(DrawnTether);
			const float Length = (Positions[End] - Positions[Start]).Size();
			const float TargetLength = LongRange->GetTargetLength(*DrawnTether);
			INFO("Length = " << Length << ", tether target length = " << TargetLength);
			CHECK(Length <= TargetLength + DebugDrawTolerance);
			NumAtLimit += FMath::Abs(Length - TargetLength) < DebugDrawTolerance ? 1 : 0;
		}
		CHECK(NumAtLimit > 0);
	}

	SECTION("AnimDriveDraw")
	{
		// No gravity: only the anim drive pulls the particles after the component, which turns 0.2 rad per frame about Z and then stops
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
		Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
		FFakeMeshLOD LOD = MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing, FVector3f(20.f, -20.f, 0.f));
		TArray<float> StiffnessWeights;
		StiffnessWeights.Init(0.5f, LOD.Positions.Num());
		LOD.AddWeightMap(FName("AnimDriveStiffness"), MoveTemp(StiffnessWeights));
		// SimulationAnimDriveConfigNode defaults: stiffness and damping {0, 1} on maps named after them; stiffness map painted half, damping unpainted
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, Chaos::Softs::FPBDAnimDriveConstraint::AnimDriveStiffnessName, FVector2f(0.f, 1.f), TEXT("AnimDriveStiffness"));
		SetWeightedProperty(Collection, Chaos::Softs::FPBDAnimDriveConstraint::AnimDriveDampingName, FVector2f(0.f, 1.f), TEXT("AnimDriveDamping"));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		FFakeSimulationMesh& Mesh = Scene.GetMesh(Cloth);
		for (int32 Frame = 0; Frame < ClothFeatureNumFrames; ++Frame)
		{
			Mesh.SetComponentToWorldTransform(FTransform(FQuat(FVector::ZAxisVector, 0.2 * Frame)));
			Scene.Simulate(1);
		}

		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::AnimDrive);
		const TArray<FSolverVec3> Positions = CopyPositions(Cloth->GetParticlePositions());
		const TArray<FSolverVec3> Velocities = CopyPositions(Cloth->GetParticleVelocities());
		CHECK(Draw.GetLines().Num() == Positions.Num());
		TArray<FVector> Targets;
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			const FVector Position = DeformableDebugDraw::GetWorldPosition(Params, Positions[Index]);
			const FRecordingDebugDraw::FLine* const Line = Draw.GetLines().FindByPredicate(
				[&Position](const FRecordingDebugDraw::FLine& DrawnLine) { return (DrawnLine.End - Position).Size() < DebugDrawTolerance; });
			INFO("Particle " << Index);
			REQUIRE(Line);
			// The drive is not yet satisfied, so the drawn target is a real pull
			CHECK((Line->Start - Position).Size() > 100. * DebugDrawTolerance);
			Targets.Add(Line->Start);
		}

		// With the component stopped, the drive correction over the next step pulls each particle from its inertial position toward the drawn target
		Scene.Simulate(1);
		const TConstArrayView<FSolverVec3> NewPositions = Cloth->GetParticlePositions();
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			const FVector InertialPosition = DeformableDebugDraw::GetWorldPosition(Params, Positions[Index] + Velocities[Index] * SolverTestDeltaTime);
			const FVector Correction = DeformableDebugDraw::GetWorldPosition(Params, NewPositions[Index]) - InertialPosition;
			const double Angle = GetAngleBetween(Correction, Targets[Index] - InertialPosition);
			INFO("Particle " << Index << " drive correction = " << Correction.Size() << " cm, angle to the drawn target = " << Angle);
			REQUIRE(Correction.Size() > 10. * DebugDrawTolerance);
			CHECK(Angle < DebugDrawAngleTolerance);
		}
	}

	SECTION("WindDraw")
	{
		// Oblique wind on a pinned sheet without gravity: the aerodynamic force is the only force, and it varies over the swinging sheet
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
		Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		Scene.GetSolver().SetWindVelocity(FSolverVec3(6.f, 0.f, 8.f));
		Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
		FFakeMeshLOD LOD = MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing);
		const TArray<uint32> Indices = LOD.Indices;
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		PinClothFeatureFirstRow(LOD, Collection);
		SetClothDrawProductionAerodynamics(Collection);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		Scene.Simulate(5);

		const FDebugDrawStepRecord Record = RecordDebugDrawBeforeStep(Scene, *Cloth, EDeformableDebugDraw::Wind);
		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const int32 NumTriangles = Indices.Num() / 3;
		REQUIRE(Record.Draw.GetLines().Num() == NumTriangles);

		// Each drawn arrow is the force on one triangle, drawn at its centroid; the solver adds it to each of the triangle's particles
		TArray<FVector> ElementForces;
		for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
		{
			const FSolverVec3 Centroid = (Record.PositionsBeforeStep[Indices[3 * Triangle]] + Record.PositionsBeforeStep[Indices[3 * Triangle + 1]] + Record.PositionsBeforeStep[Indices[3 * Triangle + 2]]) / 3.f;
			const int32 LineIndex = FindDrawnLineStartingAt(Record.Draw, DeformableDebugDraw::GetWorldPosition(Params, Centroid), DebugDrawTolerance);
			INFO("Triangle " << Triangle);
			REQUIRE(LineIndex != INDEX_NONE);
			ElementForces.Add(Record.Draw.GetLines()[LineIndex].End - Record.Draw.GetLines()[LineIndex].Start);
		}
		double MaxForceAngle = 0.;
		for (const FVector& ElementForce : ElementForces)
		{
			MaxForceAngle = FMath::Max(MaxForceAngle, GetAngleBetween(ElementForce, ElementForces[0]));
		}
		// Parallel forces everywhere would hide a draw mixing up triangles
		REQUIRE(MaxForceAngle > 0.05);

		const TConstArrayView<float> InvMasses = Cloth->GetParticleInvMasses();
		TArray<FVector> Drawn;
		TArray<FVector> Measured;
		for (int32 Index = 0; Index < InvMasses.Num(); ++Index)
		{
			if (InvMasses[Index] == 0.f)
			{
				continue;
			}
			FVector DrawnForce(0.);
			for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
			{
				if ((int32)Indices[3 * Triangle] == Index || (int32)Indices[3 * Triangle + 1] == Index || (int32)Indices[3 * Triangle + 2] == Index)
				{
					DrawnForce += ElementForces[Triangle];
				}
			}
			Drawn.Add(DrawnForce);
			Measured.Add(FVector(Record.VelocitiesAfterStep[Index] - Record.VelocitiesBeforeStep[Index]) / InvMasses[Index]);
		}
		const FDrawnVectorComparison Comparison = CompareDrawnVectors(Drawn, Measured);
		INFO("Max angle between the drawn wind forces and the momentum change = " << Comparison.MaxAngle << ", drawn to measured ratio spread = " << Comparison.GetRatioSpread());
		CHECK(Comparison.MaxAngle < DebugDrawAngleTolerance);
		CHECK(Comparison.GetRatioSpread() < DebugDrawRatioTolerance);
	}

	SECTION("WindVelocityDraw")
	{
		const FSolverVec3 WindVelocity(6.f, 0.f, 8.f);
		const FVector ReferenceBoneLocation(20., 30., 40.);
		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
		Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		Scene.GetSolver().SetWindVelocity(WindVelocity);
		Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
		const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetClothDrawProductionAerodynamics(Collection);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing), Collection);
		Scene.GetMesh(Cloth).SetReferenceBoneTransform(FTransform(ReferenceBoneLocation));
		Scene.Simulate(1);

		const FDeformableClothConstraints* const Constraints = Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(GetCurrentParticleRangeId(*Cloth));
		REQUIRE(Constraints);
		const Chaos::Softs::FVelocityAndPressureField* const VelocityField = Constraints->GetVelocityAndPressureField().Get();
		REQUIRE(VelocityField);
		// The wind the aerodynamic forces use is the solver wind
		CHECK(GetAngleBetween(FVector(VelocityField->GetVelocity()), FVector(WindVelocity)) < DebugDrawAngleTolerance);

		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::WindVelocity);
		REQUIRE(Draw.GetLines().Num() == 1);
		const FRecordingDebugDraw::FLine& Line = Draw.GetLines()[0];
		INFO("Drawn wind arrow from (" << Line.Start.X << ", " << Line.Start.Y << ", " << Line.Start.Z << ")");
		CHECK((Line.Start - ReferenceBoneLocation).Size() < DebugDrawTolerance);
		CHECK(GetAngleBetween(Line.End - Line.Start, FVector(VelocityField->GetVelocity())) < DebugDrawAngleTolerance);
	}
#endif // CHAOS_DEBUG_DRAW

	SECTION("SelfCollisionStaysFinite")
	{
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD& LOD, const TSharedPtr<FManagedArrayCollection>& Collection)
			{
				PinClothFeatureFirstRow(LOD, Collection);
				SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
				SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::UseSelfCollisionsName, true);
				SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::SelfCollisionThicknessName, 0.5f);
				SetProperty(Collection, Chaos::Softs::FPBDCollisionSpringConstraints::SelfCollisionStiffnessName, 0.5f);
			},
			[](const FDeformableClothConstraints& Constraints) { return Constraints.GetSelfCollisionConstraints().IsValid(); },
			ClothFeatureNoSolverSetup);
		CHECK(Result.bHasConstraint);
		CHECK(AreAllFinite(Result.Positions));
		CHECK(AreAllFinite(Result.Velocities));
	}

	SECTION("NoFeaturePropertiesCreateNoOptionalConstraints")
	{
		const FClothFeatureResult Result = RunClothFeature(
			[](FFakeMeshLOD&, const TSharedPtr<FManagedArrayCollection>&) {},
			[](const FDeformableClothConstraints& Constraints)
			{
				return !Constraints.GetEdgeSpringConstraints().IsValid()
					&& !Constraints.GetBendingSpringConstraints().IsValid()
					&& !Constraints.GetAreaSpringConstraints().IsValid()
					&& !Constraints.GetLongRangeConstraints().IsValid()
					&& !Constraints.GetBackstopConstraints().IsValid()
					&& !Constraints.GetAnimDriveConstraints().IsValid()
					&& !Constraints.GetSelfCollisionConstraints().IsValid()
					&& Constraints.GetExternalForces().IsValid()
					&& Constraints.GetCollisionConstraint().IsValid();
			},
			ClothFeatureNoSolverSetup, 1.f, /*NumFrames =*/ 1);
		CHECK(Result.bHasConstraint);
	}
}

#if CHAOS_DEBUG_DRAW
namespace ChaosDeformableTests::Private
{
	constexpr float ClothBackstopDrawTolerance = 1.e-2f;
	// Below the animation mesh: a raised backstop would project the particles up and launch them off it
	constexpr float ClothBackstopAccessoryOffsetZ = -20.f;
}

// Test: Backstop debug draw against the backstop constraint, with the backstop on the animation mesh or on an accessory mesh (BackstopMeshName)
// Setup: 4x5 grid, backstop only, accessory mesh 20 cm below the animation mesh; gravity pushes every particle into the backstop of the used mesh
// Verify: Particles rest at the backstop limit of the mesh the constraint uses and lie on a drawn backstop sphere; BackstopDistances segments start on that mesh, not on the other one
TEST_CASE("DeformableSimulationClothBackstopDebugDraw", "[ChaosDeformable][Cloth][Constraints][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FPBDSphericalBackstopConstraint;
	using Chaos::Softs::FSolverVec3;

	const bool bBackstopOnAccessoryMesh = GENERATE(false, true);
	INFO("Backstop on accessory mesh = " << bBackstopOnAccessoryMesh);

	const FName AccessoryMeshName("BackstopMesh");
	FFakeMeshLOD LOD = MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing);
	TArray<FVector3f> AccessoryPositions;
	for (const FVector3f& Position : LOD.Positions)
	{
		AccessoryPositions.Add(Position + FVector3f(0.f, 0.f, ClothBackstopAccessoryOffsetZ));
	}
	LOD.AddAccessoryMesh(AccessoryMeshName, MoveTemp(AccessoryPositions), TArray<FVector3f>(LOD.Normals));
	TArray<float> RadiusWeights;
	RadiusWeights.Init(1.f, LOD.Positions.Num());
	LOD.AddWeightMap(FName("BackstopRadius"), MoveTemp(RadiusWeights));

	// SimulationBackstopConfigNode defaults: Low 0, High 100 cm, maps named after the properties; radius map painted full, distance map unpainted (Low applies)
	const TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
	SetWeightedProperty(Collection, FPBDSphericalBackstopConstraint::BackstopDistanceName, FVector2f(0.f, 100.f), TEXT("BackstopDistance"));
	SetWeightedProperty(Collection, FPBDSphericalBackstopConstraint::BackstopRadiusName, FVector2f(0.f, 100.f), TEXT("BackstopRadius"));
	Chaos::Softs::FCollectionPropertyMutableFacade(Collection).AddStringValue(FPBDSphericalBackstopConstraint::BackstopMeshNameName,
		bBackstopOnAccessoryMesh ? AccessoryMeshName.ToString() : FString());

	FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
	const Chaos::FDeformableClothConstraints* const Constraints =
		Scene.GetSolver().GetSoftBodyTypedDeformableConstraints<Chaos::FDeformableClothConstraints>(GetCurrentParticleRangeId(*Cloth));
	REQUIRE(Constraints);
	const TSharedPtr<FPBDSphericalBackstopConstraint>& Backstop = Constraints->GetBackstopConstraints();
	REQUIRE(Backstop.IsValid());
	Scene.Simulate(ClothFeatureNumFrames);

	const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
	const TConstArrayView<float> InvMasses = Cloth->GetParticleInvMasses();
	const TConstArrayView<FSolverVec3> AnimationPositions = Cloth->GetAnimationPositions();
	const TConstArrayView<FSolverVec3> AccessoryMeshPositions = Cloth->GetAccessoryMeshPositions(AccessoryMeshName);
	const TConstArrayView<FSolverVec3> AccessoryMeshNormals = Cloth->GetAccessoryMeshNormals(AccessoryMeshName);
	REQUIRE(AccessoryMeshPositions.Num() == Positions.Num());
	REQUIRE(AccessoryMeshNormals.Num() == Positions.Num());
	const TConstArrayView<FSolverVec3> UsedMeshPositions = bBackstopOnAccessoryMesh ? AccessoryMeshPositions : AnimationPositions;
	const TConstArrayView<FSolverVec3> UsedMeshNormals = bBackstopOnAccessoryMesh ? AccessoryMeshNormals : Cloth->GetAnimationNormals();
	const TConstArrayView<FSolverVec3> OtherMeshPositions = bBackstopOnAccessoryMesh ? AnimationPositions : AccessoryMeshPositions;

	FUnifiedDeformableDebugDrawParams WorldParams;
	WorldParams.LocalSpaceScale = (float)Scene.GetSolver().GetLocalSpaceScale();
	WorldParams.LocalSpaceLocation = FVector(Scene.GetSolver().GetLocalSpaceLocation());
	const auto ToWorld = [&WorldParams](const FSolverVec3& Position) { return DeformableDebugDraw::GetWorldPosition(WorldParams, Position); };

	const FRecordingDebugDraw BackstopsDraw = RecordDebugDraw(Scene, EDeformableDebugDraw::Backstops);
	const FRecordingDebugDraw DistancesDraw = RecordDebugDraw(Scene, EDeformableDebugDraw::BackstopDistances);
	const TArray<FRecordingDebugDraw::FSphere> Spheres = BackstopsDraw.GetSpheres();
	REQUIRE_FALSE(Spheres.IsEmpty());

	int32 NumDynamicParticles = 0;
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		if (InvMasses[Index] == 0.f)
		{
			continue;
		}
		++NumDynamicParticles;
		INFO("Particle " << Index);

		// A draw against the wrong mesh could still pass if both meshes coincide
		REQUIRE((AnimationPositions[Index] - AccessoryMeshPositions[Index]).Size() > 100.f * ClothBackstopDrawTolerance);

		const float BackstopDistance = Backstop->GetBackstopDistance(Index) * Backstop->GetScale();
		const float OffsetAlongNormal = FSolverVec3::DotProduct(Positions[Index] - UsedMeshPositions[Index], UsedMeshNormals[Index]);
		INFO("Offset along the backstop mesh normal = " << OffsetAlongNormal << ", backstop distance = " << BackstopDistance);
		CHECK_THAT(OffsetAlongNormal, Catch::Matchers::WithinAbs(-BackstopDistance, ClothBackstopDrawTolerance));

		const FVector Position = ToWorld(Positions[Index]);
		double MinSurfaceDistance = TNumericLimits<double>::Max();
		for (const FRecordingDebugDraw::FSphere& Sphere : Spheres)
		{
			MinSurfaceDistance = FMath::Min(MinSurfaceDistance, FMath::Abs((Position - Sphere.Center).Size() - Sphere.Radius));
		}
		INFO("Distance to the closest drawn backstop sphere surface = " << MinSurfaceDistance);
		CHECK(MinSurfaceDistance < ClothBackstopDrawTolerance);

		const FVector UsedMeshPosition = ToWorld(UsedMeshPositions[Index]);
		const FVector OtherMeshPosition = ToWorld(OtherMeshPositions[Index]);
		bool bStartsOnUsedMesh = false;
		bool bStartsOnOtherMesh = false;
		for (const FRecordingDebugDraw::FLine& Line : DistancesDraw.GetLines())
		{
			bStartsOnUsedMesh |= (Line.Start - UsedMeshPosition).Size() < ClothBackstopDrawTolerance;
			bStartsOnOtherMesh |= (Line.Start - OtherMeshPosition).Size() < ClothBackstopDrawTolerance;
		}
		CHECK(bStartsOnUsedMesh);
		CHECK_FALSE(bStartsOnOtherMesh);
	}
	CHECK(NumDynamicParticles == Positions.Num());
	CHECK(DistancesDraw.GetLines().Num() == NumDynamicParticles);
}

namespace ChaosDeformableTests::Private
{
	/** The number MaxDistancesAsNumbers draws at each particle is the distance the max distance constraint holds it at from its animation position. */
	void CheckClothMaxDistancesAsNumbersDraw(double ComponentScale)
	{
		using Chaos::Softs::FSolverVec3;

		FDeformableSolverTestScene Scene({ MakeSolverPropertyCollection(ClothFeatureNumIterations, /*NumSubsteps =*/ 1) });
		Chaos::FDeformableSimulationCloth* const Cloth = AddClothMaxDistanceDrawCloth(Scene, ComponentScale);
		TArray<FSolverVec3> PreviousAnimationPositions;
		SimulateClothMaxDistanceDrawFrames(Scene, *Cloth, ComponentScale, PreviousAnimationPositions);

		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		const TConstArrayView<FSolverVec3> AnimationPositions = Cloth->GetAnimationPositions();
		const FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::MaxDistancesAsNumbers);
		CHECK(Draw.GetTexts().Num() == Positions.Num());
		for (const FRecordingDebugDraw::FText& Text : Draw.GetTexts())
		{
			const int32 Index = FindDrawnPosition(Positions, Params, Text.Position, DebugDrawTolerance);
			REQUIRE(Index != INDEX_NONE);
			const double Shown = FCString::Atod(*Text.Text);
			const double Held = (Positions[Index] - AnimationPositions[Index]).Size() * Params.LocalSpaceScale;
			INFO("Particle " << Index << " drawn max distance = " << *Text.Text << ", held at " << Held << " cm from its animation position");
			REQUIRE(Held > 1.);
			CHECK_THAT(Shown, Catch::Matchers::WithinAbs(Held, 0.05 + DebugDrawTolerance));  // Drawn with one decimal
		}
	}
}

// Test: MaxDistancesAsNumbers debug draw against the max distance the constraint enforces
// Setup: 4x5 grid, max distance {0, 5} cm on a full map, unscaled component rising 3 cm per frame; gravity holds every particle at its limit
// Verify: The number drawn at each particle is the distance the constraint holds it at from its animation position
TEST_CASE("DeformableSimulationClothMaxDistancesAsNumbersDebugDraw", "[ChaosDeformable][Cloth][Constraints][DebugDraw][unit]")
{
	ChaosDeformableTests::Private::CheckClothMaxDistancesAsNumbersDraw(/*ComponentScale =*/ 1.);
}

// Test: MaxDistancesAsNumbers debug draw on a scaled component
// Setup: As DeformableSimulationClothMaxDistancesAsNumbersDebugDraw, with the component scaled by 2
// Verify: The number drawn at each particle is the distance the constraint holds it at from its animation position
TEST_CASE("DeformableSimulationClothMaxDistancesAsNumbersScaledDebugDraw", "[ChaosDeformable][Cloth][Constraints][DebugDraw][unit]")
{
	ChaosDeformableTests::Private::CheckClothMaxDistancesAsNumbersDraw(/*ComponentScale =*/ 2.);
}

// Test: Debug draws of the mesh data: animation mesh and normals, particle normals and velocities, open edges, accessory mesh and normals
// Setup: 4x5 cloth falling under oblique gravity on a component that slides and turns every frame, accessory mesh 20 cm below with tilted normals,
//        solver origin away from the world origin
// Verify: Each draw shows the solver buffer it names, as read through the cloth getters, after asserting the buffers it could be mistaken for differ
TEST_CASE("DeformableSimulationClothMeshDataDebugDraw", "[ChaosDeformable][Cloth][DebugDraw][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	const FName AccessoryMeshName("Accessory");
	FFakeMeshLOD LOD = MakeGridLOD(ClothFeatureNumX, ClothFeatureNumY, ClothTestSpacing);
	TArray<FVector3f> AccessoryPositions;
	for (const FVector3f& Position : LOD.Positions)
	{
		AccessoryPositions.Add(Position + FVector3f(0.f, 0.f, ClothBackstopAccessoryOffsetZ));
	}
	TArray<FVector3f> AccessoryNormals;
	AccessoryNormals.Init(FVector3f(0.3f, 0.f, 1.f).GetSafeNormal(), LOD.Positions.Num());
	LOD.AddAccessoryMesh(AccessoryMeshName, MoveTemp(AccessoryPositions), MoveTemp(AccessoryNormals));
	const TArray<uint32> Indices = LOD.Indices;
	const int32 NumTriangles = Indices.Num() / 3;

	FDeformableSolverTestScene Scene;
	// Oblique gravity keeps the velocities off the normals of the flat falling sheet
	Scene.GetSolver().SetGravity(FSolverVec3(300.f, 0.f, SolverTestDefaultGravityZ));
	Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), MakeClothPropertyCollection());
	for (int32 Frame = 1; Frame <= 5; ++Frame)
	{
		Scene.GetMesh(Cloth).SetComponentToWorldTransform(FTransform(FQuat(FVector::XAxisVector, 0.1 * Frame), FVector(3. * Frame, 0., 0.)));
		Scene.Simulate(1);
	}

	FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
	const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
	const TConstArrayView<FSolverVec3> AnimationPositions = Cloth->GetAnimationPositions();
	const TConstArrayView<FSolverVec3> AccessoryMeshPositions = Cloth->GetAccessoryMeshPositions(AccessoryMeshName);
	const TConstArrayView<FSolverVec3> Normals = Cloth->GetParticleNormals();
	const TConstArrayView<FSolverVec3> AnimationNormals = Cloth->GetAnimationNormals();
	const TConstArrayView<FSolverVec3> AccessoryMeshNormals = Cloth->GetAccessoryMeshNormals(AccessoryMeshName);
	const TConstArrayView<FSolverVec3> Velocities = Cloth->GetParticleVelocities();
	REQUIRE(AccessoryMeshPositions.Num() == Positions.Num());
	REQUIRE(AccessoryMeshNormals.Num() == Positions.Num());
	REQUIRE(GetClothDrawMinDistance(Positions, AnimationPositions) > 100. * DebugDrawTolerance);
	REQUIRE(GetClothDrawMinDistance(Positions, AccessoryMeshPositions) > 100. * DebugDrawTolerance);
	REQUIRE(GetClothDrawMinDistance(AnimationPositions, AccessoryMeshPositions) > 100. * DebugDrawTolerance);
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		INFO("Particle " << Index);
		REQUIRE(GetAngleBetween(FVector(AnimationNormals[Index]), FVector(Normals[Index])) > 100. * DebugDrawAngleTolerance);
		REQUIRE(GetAngleBetween(FVector(AnimationNormals[Index]), FVector(AccessoryMeshNormals[Index])) > 100. * DebugDrawAngleTolerance);
		REQUIRE(GetAngleBetween(FVector(Velocities[Index]), FVector(Normals[Index])) > 100. * DebugDrawAngleTolerance);
		REQUIRE(GetAngleBetween(FVector(Velocities[Index]), -FVector(Normals[Index])) > 100. * DebugDrawAngleTolerance);
	}

	SECTION("AnimMeshWired")
	{
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::AnimMeshWired);
		CHECK(Draw.GetLines().Num() == 3 * NumTriangles);
		CHECK(CountClothDrawLinesOnEdges(Draw, AnimationPositions, Params, GetClothDrawEdges(Indices, /*bOpenOnly =*/ false)) == Draw.GetLines().Num());
	}

	SECTION("AnimNormals")
	{
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::AnimNormals);
		CHECK(Draw.GetLines().Num() == Positions.Num());
		CHECK(CountClothDrawLinesAlongVectors(Draw, AnimationPositions, AnimationNormals, Params) == Positions.Num());
	}

	SECTION("PointNormals")
	{
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::PointNormals);
		CHECK(Draw.GetLines().Num() == Positions.Num());
		CHECK(CountClothDrawLinesAlongVectors(Draw, Positions, Normals, Params) == Positions.Num());
	}

	SECTION("PointVelocities")
	{
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::PointVelocities);
		CHECK(Draw.GetLines().Num() == Positions.Num());
		CHECK(CountClothDrawLinesAlongVectors(Draw, Positions, Velocities, Params) == Positions.Num());
	}

	SECTION("OpenEdges")
	{
		// Drawn on the animation pose on purpose, as ChaosCloth does
		const TSet<FClothDrawEdge> OpenEdges = GetClothDrawEdges(Indices, /*bOpenOnly =*/ true);
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::OpenEdges);
		CHECK(Draw.GetLines().Num() == OpenEdges.Num());
		CHECK(CountClothDrawLinesOnEdges(Draw, AnimationPositions, Params, OpenEdges) == Draw.GetLines().Num());
	}

	SECTION("AccessoryMesh")
	{
		Params.AccessoryMeshName = AccessoryMeshName;
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::AccessoryMesh, Params);
		CHECK(Draw.GetLines().Num() == 3 * NumTriangles);
		CHECK(CountClothDrawLinesOnEdges(Draw, AccessoryMeshPositions, Params, GetClothDrawEdges(Indices, /*bOpenOnly =*/ false)) == Draw.GetLines().Num());
	}

	SECTION("AccessoryMeshNormals")
	{
		Params.AccessoryMeshName = AccessoryMeshName;
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::AccessoryMeshNormals, Params);
		CHECK(Draw.GetLines().Num() == Positions.Num());
		CHECK(CountClothDrawLinesAlongVectors(Draw, AccessoryMeshPositions, AccessoryMeshNormals, Params) == Positions.Num());
	}
}
#endif // CHAOS_DEBUG_DRAW

// Test: FDeformableSimulationCloth morph targets
// Setup: Kinematic 3x3 grid with a morph target raising the center vertex by 2 cm, selected through ActiveMorphTarget
// Verify: The animation pose (and so the kinematic particles) carries the weighted delta; rest length resets from a morph target take effect
TEST_CASE("DeformableSimulationClothMorphTarget", "[ChaosDeformable][Cloth][MorphTarget][unit]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;
	using Chaos::Softs::FSolverVec3;

	constexpr int32 CenterVertex = 4;
	FDeformableSolverTestScene Scene;
	FFakeMeshLOD LOD = MakeGridLOD(3, 3, ClothTestSpacing);
	LOD.AddMorphTarget(TEXT("Raise"), { CenterVertex }, { FVector3f(0.f, 0.f, 2.f) });

	SECTION("FullWeightMovesKinematicParticle")
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothTestKinematicCollection();
		SetClothTestMorphTarget(Collection, TEXT("Raise"), 1.f);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		CHECK(Cloth->GetCurrentMorphTargetIndex() == 0);
		CHECK(Cloth->GetCurrentMorphTargetWeight() == 1.f);
		CHECK(Cloth->GetAllMorphTargetNames().Contains(TEXT("Raise")));

		Scene.Simulate(1);
		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		CHECK_THAT(Positions[CenterVertex].Z, Catch::Matchers::WithinAbs(2.f, 1.e-3f));
		CHECK_THAT(Positions[0].Z, Catch::Matchers::WithinAbs(0.f, 1.e-4f));
	}

#if CHAOS_DEBUG_DRAW
	SECTION("FullWeightDebugDraw")
	{
		// Component 50 cm up: the drawn morph target stays in rest space (ChaosCloth semantics), away from the simulated pose
		Scene.GetSolver().SetLocalSpaceLocation(ClothDrawLocalSpaceLocation, /*bReset =*/ true);
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothTestKinematicCollection();
		SetClothTestMorphTarget(Collection, TEXT("Raise"), 1.f);
		TArray<FSolverVec3> MorphedRestPositions = MakeClothTestSolverPositions(LOD.Positions);
		MorphedRestPositions[CenterVertex] += FSolverVec3(LOD.MorphTargetPositionDeltas[0][0]);
		const TArray<uint32> Indices = LOD.Indices;
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		Scene.GetMesh(Cloth).SetComponentToWorldTransform(FTransform(FVector(0., 0., 50.)));
		Scene.Simulate(1);

		const TConstArrayView<FSolverVec3> Positions = Cloth->GetParticlePositions();
		REQUIRE(GetClothDrawMinDistance(Positions, MorphedRestPositions) > 100. * DebugDrawTolerance);
		FUnifiedDeformableDebugDrawParams Params = MakeWorldDebugDrawParams(Scene.GetSolver());
		Params.MorphTargetName = FName("Raise");
		const FRecordingDebugDraw Draw = RecordDebugDraw(Scene, EDeformableDebugDraw::SimMorphTarget, Params);
		CHECK(Draw.GetLines().Num() == Indices.Num());
		CHECK(CountClothDrawLinesOnEdges(Draw, MorphedRestPositions, Params, GetClothDrawEdges(Indices, /*bOpenOnly =*/ false)) == Draw.GetLines().Num());
		// The drawn shape is the morph the solver applied: the kinematic pose is the drawn one moved with the component
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			INFO("Particle " << Index);
			CHECK(((Positions[Index] - Positions[0]) - (MorphedRestPositions[Index] - MorphedRestPositions[0])).Size() < DebugDrawTolerance);
		}
	}
#endif

	SECTION("HalfWeight")
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothTestKinematicCollection();
		SetClothTestMorphTarget(Collection, TEXT("Raise"), 0.5f);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		Scene.Simulate(1);
		CHECK_THAT(Cloth->GetParticlePositions()[CenterVertex].Z, Catch::Matchers::WithinAbs(1.f, 1.e-3f));
	}

	SECTION("WeightIsClamped")
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothTestKinematicCollection();
		SetClothTestMorphTarget(Collection, TEXT("Raise"), 3.f);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		CHECK(Cloth->GetCurrentMorphTargetWeight() == 1.f);
	}

	SECTION("UnknownMorphTargetIsIgnored")
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothTestKinematicCollection();
		SetClothTestMorphTarget(Collection, TEXT("DoesNotExist"), 1.f);
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		CHECK(Cloth->GetCurrentMorphTargetIndex() == INDEX_NONE);
		Scene.Simulate(1);
		CHECK_THAT(Cloth->GetParticlePositions()[CenterVertex].Z, Catch::Matchers::WithinAbs(0.f, 1.e-4f));
	}

	SECTION("RestLengthResetFromMorphTarget")
	{
		// No gravity and no motion: only longer rest lengths around the raised center can move the particles
		Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
		const TArray<uint32> Indices = LOD.Indices;
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		const float RestSum = GetClothFeatureEdgeLengthSum(Cloth->GetParticlePositions(), Indices);

		Scene.Simulate(2);
		const float NoResetSum = GetClothFeatureEdgeLengthSum(Cloth->GetParticlePositions(), Indices);
		CHECK_THAT(NoResetSum, Catch::Matchers::WithinAbs(RestSum, 1.e-3f));

		Cloth->RequestRestLengthReset(TEXT("Raise"));
		Scene.Simulate(5);
		const float ResetSum = GetClothFeatureEdgeLengthSum(Cloth->GetParticlePositions(), Indices);
		INFO("Edge length sum at rest = " << RestSum << ", after the reset = " << ResetSum);
		CHECK(AreAllFinite(Cloth->GetParticlePositions()));
		CHECK(ResetSum > RestSum + 0.5f);
	}

	SECTION("RestLengthResetWithUnknownMorphTarget")
	{
		Scene.GetSolver().SetGravity(FSolverVec3(0.f));
		TSharedPtr<FManagedArrayCollection> Collection = MakeClothPropertyCollection();
		SetWeightedProperty(Collection, Chaos::Softs::FPBDEdgeSpringConstraints::EdgeSpringStiffnessName, FVector2f(1.f));
		Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MoveTemp(LOD), Collection);
		const TArray<FSolverVec3> Positions = CopyPositions(Cloth->GetParticlePositions());
		Cloth->RequestRestLengthReset(TEXT("DoesNotExist"));
		Scene.Simulate(3);
		// Resetting to the unmorphed rest pose keeps the cloth at rest
		CHECK(GetMaxDistanceBetween(Cloth->GetParticlePositions(), Positions) < 1.e-3f);
	}
}

// Test: FDeformableSimulationCloth with a mesh reporting an LOD index past its LOD data
// Setup: Single LOD dynamic cloth whose fake mesh switches to LOD 5
// Verify: The cloth treats the LOD as invalid (no particles) and recovers when the mesh goes back to LOD 0
// Regression: FDeformableSimulationBase::Update used to take Mesh->GetLODIndex() unchecked and the cloth indexed LODData past its end
TEST_CASE("DeformableSimulationClothOutOfRangeLOD", "[ChaosDeformable][Cloth][LOD]")
{
	using namespace ChaosDeformableTests;
	using namespace ChaosDeformableTests::Private;

	FDeformableSolverTestScene Scene;
	Chaos::FDeformableSimulationCloth* const Cloth = Scene.AddCloth(MakeGridLOD(3, 3, ClothTestSpacing), MakeClothPropertyCollection());
	Scene.Simulate(2);

	Scene.GetMesh(Cloth).SetLODIndex(5);
	Scene.Update(0.f);
	CHECK(Cloth->GetParticlePositions().IsEmpty());
	CHECK(Cloth->GetNumActiveDynamicParticles() == 0);

	Scene.GetMesh(Cloth).SetLODIndex(0);
	Scene.Simulate(1);
	CHECK(Cloth->GetLODIndex() == 0);
	CHECK(Cloth->GetParticlePositions().Num() == 9);
	CHECK(AreAllFinite(Cloth->GetParticlePositions()));
}

// Test: A cloth node built without a config owns a default one and frees it exactly once
// Setup: FDeformableSimulationCloth with a null config, destroyed without being added to a solver
// Verify: A default config exists and destruction doesn't double delete it (used to crash)
TEST_CASE("DeformableSimulationClothDefaultConfigOwnership", "[ChaosDeformable][Cloth][unit]")
{
	using namespace ChaosDeformableTests;

	TArray<FFakeMeshLOD> MeshLODs;
	MeshLODs.Add(MakeGridLOD(3, 3));
	FFakeSimulationMesh Mesh(MoveTemp(MeshLODs));
	{
		const Chaos::FDeformableSimulationCloth Cloth(/*InConfig =*/ nullptr, &Mesh, TArray<Chaos::FDeformableSimulationCollider*>(), /*InGroupId =*/ 0);
		REQUIRE(Cloth.GetConfig() != nullptr);
		CHECK(Cloth.GetConfig()->GetNumLODs() == 1);
		CHECK(Cloth.GetNumLODData() == 1);
	}
	SUCCEED("Destroying a cloth with a default config did not crash");
}
