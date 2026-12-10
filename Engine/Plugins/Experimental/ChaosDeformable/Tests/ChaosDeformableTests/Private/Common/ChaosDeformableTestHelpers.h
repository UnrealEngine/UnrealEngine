// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Async/TaskGraphInterfaces.h"
#include "ChaosDeformableTestHarness.h"
#include "HAL/PlatformMisc.h"

// Solver / Evolution
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"

// PBD cloth constraints
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/PBDAxialSpringConstraints.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/PBDAnimDriveConstraint.h"
#include "Chaos/PBDLongRangeConstraints.h"
#include "Chaos/PBDSoftBodyCollisionConstraint.h"

// XPBD flesh constraints
#include "Chaos/XPBDWeakConstraints.h"
#include "Chaos/XPBDCorotatedConstraints.h"

// Gauss-Seidel constraints
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "Chaos/Deformable/GaussSeidelCorotatedConstraints.h"
#include "Chaos/Deformable/GaussSeidelWeakConstraints.h"
#include "Chaos/Deformable/GaussSeidelCorotatedCodimensionalConstraints.h"
#include "Chaos/Utilities.h"

// Cross-asset constraints
#include "ChaosUnifiedDeformableSolver/GaussSeidelCrossAssetWeakConstraints.h"
#include "ChaosUnifiedDeformableSolver/GaussSeidelRepulsionSpringConstraints.h"
#include "ChaosUnifiedDeformableSolver/XPBDRepulsionSpringConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableCrossAssetConstraints.h"

namespace ChaosDeformableTests
{
	DEFINE_LOG_CATEGORY_STATIC(LogChaosDeformableTests, Verbose, All);
	using namespace Chaos::Softs;

	// ============================================================================
	// Shared test defaults
	// ============================================================================
	constexpr int32 DefaultGroupId = 0;
	constexpr int32 DefaultNumFrames = 24;
	constexpr int32 DefaultNumIterations = 10;
	constexpr int32 DefaultFPS = 24;
	constexpr FSolverReal DefaultGravity = (FSolverReal)980.665;
	constexpr FSolverReal DefaultClothMeshSize = (FSolverReal)1.;
	constexpr FSolverReal DefaultFleshMeshSize = (FSolverReal)1.;
	constexpr int32 NumCubeParticles = 8;
	const FSolverVec3 DefaultGravityVec(0, 0, -DefaultGravity);
	const FSolverVec3 DefaultHeightOffset(0, 0, 100);
	constexpr FSolverReal DefaultStiffness = (FSolverReal)1000.;
	constexpr FSolverReal DefaultPoissonRatio = (FSolverReal)0.3;
	constexpr FSolverReal DefaultAlphaJ = (FSolverReal)1.;
	constexpr FSolverReal DefaultCollisionThickness = (FSolverReal)1.;

	// Create a zero-damping ManagedArrayCollection suitable for deterministic tests.
	// Caller constructs FCollectionPropertyMutableFacade from the returned pointer.
	inline TSharedPtr<FManagedArrayCollection> CreateZeroDampingCollection()
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>(FManagedArrayCollection());
		FCollectionPropertyMutableFacade PropertyCollection(Collection);
		PropertyCollection.DefineSchema();
		PropertyCollection.AddWeightedFloatValue(FName(TEXT("DampingCoefficient")), FVector2f(0.f, 0.f));
		return Collection;
	}

	// ============================================================================
	// ISPC control
	// ============================================================================
	inline void SetISPC(bool bEnable)
	{
		const int32 Value = bEnable ? 1 : 0;
		const TCHAR* CVarNames[] = {
			TEXT("p.Chaos.Spherical.ISPC"),
			TEXT("p.Chaos.SoftBodyCollision.ISPC"),
			TEXT("p.Chaos.LongRange.ISPC"),
		};
		for (const TCHAR* Name : CVarNames)
		{
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
			{
				Var->Set(Value);
			}
		}
	}

	// ============================================================================
	// Particle mass helpers — must set both InvM and PAndInvM.InvM in sync
	// (Evolution reads PAndInvM for initial guess; constraints read InvM)
	// ============================================================================

	inline void SetParticleKinematic(FSolverParticlesRange Particles, int32 ParticleIdx)
	{
		Particles.InvM(ParticleIdx) = 0.f;
		Particles.PAndInvM(ParticleIdx).InvM = 0.f;
	}

	inline void SetParticleMass(FSolverParticlesRange Particles, int32 ParticleIdx, FSolverReal Mass)
	{
		Particles.M(ParticleIdx) = Mass;
		const FSolverReal InvMass = (FSolverReal)1.0 / Mass;
		Particles.InvM(ParticleIdx) = InvMass;
		Particles.PAndInvM(ParticleIdx).InvM = InvMass;
	}

	// ============================================================================
	// Evolution setup
	// ============================================================================

	inline TUniquePtr<FDeformableEvolution> InitDeformableEvolution(
		const FCollectionPropertyMutableFacade& PropertyCollection)
	{
		TUniquePtr<FDeformableEvolution> Evolution(new FDeformableEvolution(PropertyCollection));
		Evolution->SetCollisionKinematicUpdateFunction(
			[](FSolverCollisionParticlesRange& ParticlesInput, const FSolverReal Dt, const FSolverReal LocalTime)
			{});
		Evolution->SetKinematicUpdateFunction(
			[&Evo = *Evolution](int32 SoftBodyId, const FSolverReal Dt, const FSolverReal LocalTime)
			{
				// For kinematic particles (InvM == 0), set P = X so constraints see correct positions.
				// In the solver this is P = InterpAnimPos, but tests have no animation — X is the target.
				FPAndInvM* const PAndInvM = Evo.GetSoftBodyParticlesRange(SoftBodyId).GetPAndInvM().GetData();
				const FSolverVec3* const X = Evo.GetSoftBodyParticlesRange(SoftBodyId).XArray().GetData();
				for (int32 Index = 0; Index < Evo.GetSoftBodyParticleNum(SoftBodyId); ++Index)
				{
					if (PAndInvM[Index].InvM == (FSolverReal)0.)
					{
						PAndInvM[Index].P = X[Index];
					}
				}
			});
		return Evolution;
	}

	// ============================================================================
	// Soft body initialization
	// ============================================================================

	// Reset start pose for a soft body — zeroes V, Acceleration, and sets P = X.
	// Mirrors FUnifiedDeformableSolver::ResetStartPose to ensure clean initial state
	// when tests bypass the solver and use FDeformableEvolution directly.
	inline void ResetStartPose(FSolverParticlesRange Particles)
	{
		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			Particles.PAndInvM(Index).P = Particles.GetX(Index);
			Particles.V(Index) = FSolverVec3(0);
			Particles.Acceleration(Index) = FSolverVec3(0);
		}
	}

	inline int32 InitSingleParticleSoftBody(
		FDeformableEvolution& Evolution,
		int32 GroupId,
		const FSolverVec3& Position = FSolverVec3(0),
		const FSolverReal Mass = 1.0)
	{
		int32 SoftBodyId = Evolution.AddSoftBody(GroupId, /*NumParticles =*/ 1, /*bEnable =*/ true);
		FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		Particles.SetX(0, Position);
		SetParticleMass(Particles, 0, Mass);
		ResetStartPose(Particles);
		return SoftBodyId;
	}

	// Unit square cloth on the XY plane (Z=0). 4 vertices, 2 triangles.
	// Scaled by MeshScale and offset by XOffset.
	//
	//        Y
	//        ^
	//        |
	//   3---------2        Triangles: (0,1,2) and (0,2,3)
	//   |       / |        Edges: 0-1, 1-2, 2-3, 3-0, 0-2 (diagonal)
	//   |     /   |
	//   |   /     |
	//   | /       |
	//   0---------1 --> X
	//
	//   Vertex 0: (0, 0, 0)
	//   Vertex 1: (1, 0, 0)
	//   Vertex 2: (1, 1, 0)
	//   Vertex 3: (0, 1, 0)
	//
	inline int32 InitSquareClothSoftBody(
		Chaos::FTriangleMesh& TriMesh,
		FDeformableEvolution& Evolution,
		int32 GroupId,
		FSolverReal MeshScale = DefaultClothMeshSize,
		const FSolverVec3& XOffset = FSolverVec3(0))
	{
		const int32 NumParticles = 4;
		int32 SoftBodyId = Evolution.AddSoftBody(GroupId, NumParticles, /*bEnable =*/ true);
		FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		TArray<TVec3<int32>> Elements;
		Elements.SetNum(2);
		Elements[0] = TVec3<int32>(0, 1, 2);
		Elements[1] = TVec3<int32>(0, 2, 3);
		TriMesh.Init(MoveTemp(Elements));
		TriMesh.GetPointToTriangleMap(); // Build map for GetPointNormals

		Particles.SetX(0, FSolverVec3(0, 0, 0));
		Particles.SetX(1, FSolverVec3(1, 0, 0));
		Particles.SetX(2, FSolverVec3(1, 1, 0));
		Particles.SetX(3, FSolverVec3(0, 1, 0));

		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			Particles.SetX(Index, MeshScale * Particles.GetX(Index) + XOffset);
			SetParticleMass(Particles, Index, (FSolverReal)1.0);
		}
		ResetStartPose(Particles);
		return SoftBodyId;
	}

	// Unit cube. 8 vertices, 5 tetrahedra.
	// Scaled by MeshScale and offset by XOffset.
	//
	//   Bottom face (Z=0):          Top face (Z=1):
	//
	//        Y                           Y
	//        ^                           ^
	//        |                           |
	//   3---------2                 7---------6
	//   |         |                 |         |
	//   |         |                 |         |
	//   |         |                 |         |
	//   0---------1 --> X           4---------5 --> X
	//
	//   Vertex 0: (0, 0, 0)    Vertex 4: (0, 0, 1)
	//   Vertex 1: (1, 0, 0)    Vertex 5: (1, 0, 1)
	//   Vertex 2: (1, 1, 0)    Vertex 6: (1, 1, 1)
	//   Vertex 3: (0, 1, 0)    Vertex 7: (0, 1, 1)
	//
	//   Tetrahedra: (0,1,3,4) (1,2,3,6) (1,4,5,6) (3,7,4,6) (1,3,4,6)
	//
	inline int32 InitCubeSoftBody(
		TArray<Chaos::TVec4<int32>>& TetMesh,
		FDeformableEvolution& Evolution,
		int32 GroupId,
		FSolverReal MeshScale = DefaultFleshMeshSize,
		const FSolverVec3& XOffset = FSolverVec3(0))
	{
		const int32 NumParticles = 8;
		int32 SoftBodyId = Evolution.AddSoftBody(GroupId, NumParticles, /*bEnable =*/ true);
		FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		Particles.SetX(0, FSolverVec3(0, 0, 0));
		Particles.SetX(1, FSolverVec3(1, 0, 0));
		Particles.SetX(2, FSolverVec3(1, 1, 0));
		Particles.SetX(3, FSolverVec3(0, 1, 0));
		Particles.SetX(4, FSolverVec3(0, 0, 1));
		Particles.SetX(5, FSolverVec3(1, 0, 1));
		Particles.SetX(6, FSolverVec3(1, 1, 1));
		Particles.SetX(7, FSolverVec3(0, 1, 1));

		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			Particles.SetX(Index, MeshScale * Particles.GetX(Index) + XOffset);
			SetParticleMass(Particles, Index, (FSolverReal)1.0);
		}

		ResetStartPose(Particles);

		TetMesh.SetNum(5);
		TetMesh[0] = Chaos::TVec4<int32>(0, 1, 3, 4);
		TetMesh[1] = Chaos::TVec4<int32>(1, 2, 3, 6);
		TetMesh[2] = Chaos::TVec4<int32>(1, 4, 5, 6);
		TetMesh[3] = Chaos::TVec4<int32>(3, 7, 4, 6);
		TetMesh[4] = Chaos::TVec4<int32>(1, 3, 4, 6);
		return SoftBodyId;
	}

	// Build a surface triangle mesh for a unit cube (12 triangles, 6 faces).
	// Used for point-triangle collision detection on volumetric bodies.
	inline void InitCubeSurfaceTriangleMesh(Chaos::FTriangleMesh& TriMesh)
	{
		TArray<TVec3<int32>> Elements;
		Elements.SetNum(12);
		// Bottom (Z=0)
		Elements[0] = TVec3<int32>(0, 2, 1);
		Elements[1] = TVec3<int32>(0, 3, 2);
		// Top (Z=1)
		Elements[2] = TVec3<int32>(4, 5, 6);
		Elements[3] = TVec3<int32>(4, 6, 7);
		// Front (Y=0)
		Elements[4] = TVec3<int32>(0, 1, 5);
		Elements[5] = TVec3<int32>(0, 5, 4);
		// Back (Y=1)
		Elements[6] = TVec3<int32>(2, 3, 7);
		Elements[7] = TVec3<int32>(2, 7, 6);
		// Left (X=0)
		Elements[8] = TVec3<int32>(0, 4, 7);
		Elements[9] = TVec3<int32>(0, 7, 3);
		// Right (X=1)
		Elements[10] = TVec3<int32>(1, 2, 6);
		Elements[11] = TVec3<int32>(1, 6, 5);
		TriMesh.Init(MoveTemp(Elements));
		TriMesh.GetPointToTriangleMap();
	}

	// ============================================================================
	// External forces / gravity
	// ============================================================================

	inline void AddExternalForceConstraint(FDeformableEvolution& Evolution, const FCollectionPropertyMutableFacade& PropertyCollection, int32 SoftBodyId)
	{
		const TMap<FString, TConstArrayView<Chaos::FRealSingle>> WeightMaps;
		FExternalForces ExternalForceConstraint = FExternalForces(Evolution.GetSoftBodyParticlesRange(SoftBodyId),
			Evolution.GetSoftBodyNormals(SoftBodyId),
			WeightMaps,
			PropertyCollection);

		Evolution.AddPBDExternalForceRule(SoftBodyId,
			[ExternalForceConstraint](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				ExternalForceConstraint.Apply(Particles, Dt);
			});

		Evolution.SetSoftBodyProperties(SoftBodyId, PropertyCollection, WeightMaps,
			FSolverVec3(0, 0, 0),
			FSolverVec3(0, 0, 0),
			FSolverVec3(0, 0, 0),
			/*DefaultDampingCoefficient =*/ (FSolverReal)0.01);
	}

	// ============================================================================
	// PBD constraint registration helpers
	// ============================================================================

	inline void AddEdgeLengthConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const Chaos::FTriangleMesh& TriMesh,
		FSolverReal InStiffness)
	{
		TConstArrayView<Chaos::FRealSingle> Multipliers;
		const FSolverVec2 Stiffness(InStiffness, InStiffness);
		TSharedPtr<FPBDSpringConstraints> EdgeConstraints = MakeShared<FPBDSpringConstraints>(
			Evolution.GetSoftBodyParticlesRange(SoftBodyId),
			TriMesh.GetSurfaceElements(),
			Multipliers,
			Stiffness);
		Evolution.AddPostInitialGuessParallelInit(SoftBodyId,
			[EdgeConstraints, &Evolution](const FSolverParticlesRange& Particles, const FSolverReal Dt, const ESolverMode SolverMode)
			{
				if ((SolverMode & ESolverMode::PBD) != ESolverMode::None)
				{
					EdgeConstraints->ApplyProperties(Dt, Evolution.GetIterations());
				}
			});
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[EdgeConstraints, &Evolution](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				EdgeConstraints->Apply(Particles, Dt);
			});
	}

	inline void AddBendingSpringConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<Chaos::TVec2<int32>>& BendingEdges,
		FSolverReal InStiffness)
	{
		TConstArrayView<Chaos::FRealSingle> Multipliers;
		const FSolverVec2 Stiffness(InStiffness, InStiffness);
		TSharedPtr<FPBDSpringConstraints> BendingConstraints = MakeShared<FPBDSpringConstraints>(
			Evolution.GetSoftBodyParticlesRange(SoftBodyId),
			BendingEdges,
			Multipliers,
			Stiffness);
		Evolution.AddPostInitialGuessParallelInit(SoftBodyId,
			[BendingConstraints, &Evolution](const FSolverParticlesRange& Particles, const FSolverReal Dt, const ESolverMode SolverMode)
			{
				if ((SolverMode & ESolverMode::PBD) != ESolverMode::None)
				{
					BendingConstraints->ApplyProperties(Dt, Evolution.GetIterations());
				}
			});
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[BendingConstraints](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				BendingConstraints->Apply(Particles, Dt);
			});
	}

	inline void AddAreaConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<TVec3<int32>>& Triangles,
		FSolverReal InStiffness)
	{
		TConstArrayView<Chaos::FRealSingle> Multipliers;
		const FSolverVec2 Stiffness(InStiffness, InStiffness);
		TSharedPtr<FPBDAxialSpringConstraints> AreaConstraints = MakeShared<FPBDAxialSpringConstraints>(
			Evolution.GetSoftBodyParticlesRange(SoftBodyId),
			Triangles,
			Multipliers,
			Stiffness,
			/*bTrimKinematicConstraints =*/ false);
		Evolution.AddPostInitialGuessParallelInit(SoftBodyId,
			[AreaConstraints, &Evolution](const FSolverParticlesRange& Particles, const FSolverReal Dt, const ESolverMode SolverMode)
			{
				if ((SolverMode & ESolverMode::PBD) != ESolverMode::None)
				{
					AreaConstraints->ApplyProperties(Dt, Evolution.GetIterations());
				}
			});
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[AreaConstraints](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				AreaConstraints->Apply(Particles, Dt);
			});
	}

	inline void AddMaxDistanceConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<FSolverVec3>& AnimationPositions,
		const TConstArrayView<Chaos::FRealSingle>& SphereRadii,
		int32 ParticleOffset,
		int32 ParticleCount)
	{
		TSharedPtr<FPBDSphericalConstraint> MaxDistConstraints = MakeShared<FPBDSphericalConstraint>(
			(uint32)ParticleOffset,
			(uint32)ParticleCount,
			AnimationPositions,
			SphereRadii);
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[MaxDistConstraints](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				MaxDistConstraints->Apply(Particles, Dt);
			});
	}

	inline void AddBackstopConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<FSolverVec3>& AnimationPositions,
		const TArray<FSolverVec3>& AnimationNormals,
		TArray<Chaos::FRealSingle> SphereRadii,
		TArray<Chaos::FRealSingle> SphereOffsetDistances,
		int32 ParticleOffset,
		int32 ParticleCount)
	{
		// Store radii/offsets in a shared struct so they outlive the constraint's TConstArrayView references
		struct FBackstopData
		{
			TArray<Chaos::FRealSingle> Radii;
			TArray<Chaos::FRealSingle> Offsets;
			TSharedPtr<FPBDSphericalBackstopConstraint> Constraint;
		};
		TSharedPtr<FBackstopData> Data = MakeShared<FBackstopData>();
		Data->Radii = MoveTemp(SphereRadii);
		Data->Offsets = MoveTemp(SphereOffsetDistances);
		Data->Constraint = MakeShared<FPBDSphericalBackstopConstraint>(
			ParticleOffset,
			ParticleCount,
			AnimationPositions,
			AnimationNormals,
			TConstArrayView<Chaos::FRealSingle>(Data->Radii),
			TConstArrayView<Chaos::FRealSingle>(Data->Offsets),
			/*bUseLegacyBackstop =*/ false);
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[Data](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				Data->Constraint->Apply(Particles, Dt);
			});
	}

	inline void AddAnimDriveConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<FSolverVec3>& AnimationPositions,
		const TArray<FSolverVec3>& OldAnimationPositions,
		const TArray<FSolverVec3>& AnimationVelocities,
		const TConstArrayView<Chaos::FRealSingle>& StiffnessMultipliers,
		const TConstArrayView<Chaos::FRealSingle>& DampingMultipliers,
		int32 ParticleOffset,
		int32 ParticleCount,
		const FSolverVec2& InStiffness,
		const FSolverVec2& InDamping)
	{
		TSharedPtr<FPBDAnimDriveConstraint> AnimDriveConstraints = MakeShared<FPBDAnimDriveConstraint>(
			ParticleOffset,
			ParticleCount,
			AnimationPositions,
			OldAnimationPositions,
			AnimationVelocities,
			StiffnessMultipliers,
			DampingMultipliers);
		AnimDriveConstraints->SetProperties(InStiffness, InDamping);
		Evolution.AddPostInitialGuessParallelInit(SoftBodyId,
			[AnimDriveConstraints, &Evolution](const FSolverParticlesRange& Particles, const FSolverReal Dt, const ESolverMode SolverMode)
			{
				if ((SolverMode & ESolverMode::PBD) != ESolverMode::None)
				{
					AnimDriveConstraints->ApplyProperties(Dt, Evolution.GetIterations());
				}
			});
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[AnimDriveConstraints](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				AnimDriveConstraints->Apply(Particles, Dt);
			});
	}

	inline void AddLongRangeConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const FSolverParticlesRange& Particles,
		const TArray<TConstArrayView<TTuple<int32, int32, Chaos::FRealSingle>>>& Tethers,
		const TMap<FString, TConstArrayView<Chaos::FRealSingle>>& WeightMaps,
		const FCollectionPropertyMutableFacade& PropertyCollection,
		FSolverReal MeshScale = DefaultClothMeshSize)
	{
		TSharedPtr<FPBDLongRangeConstraints> LongRangeConstraints = MakeShared<FPBDLongRangeConstraints>(
			Particles,
			Tethers,
			WeightMaps,
			PropertyCollection,
			MeshScale);
		Evolution.AddPostInitialGuessParallelInit(SoftBodyId,
			[LongRangeConstraints, &Evolution](const FSolverParticlesRange& InParticles, const FSolverReal Dt, const ESolverMode SolverMode)
			{
				if ((SolverMode & ESolverMode::PBD) != ESolverMode::None)
				{
					LongRangeConstraints->ApplyProperties(Dt, Evolution.GetIterations());
				}
			});
		Evolution.AddPreSubstepConstraintRule(SoftBodyId,
			[LongRangeConstraints](FSolverParticlesRange& InParticles, const FSolverReal Dt, const ESolverMode /*SolverMode*/)
			{
				LongRangeConstraints->Apply(InParticles, Dt);
			});
	}

	inline void AddCorotatedConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<Chaos::TVec4<int32>>& InMesh,
		FSolverReal InStiffness)
	{
		TArray<FSolverReal> TetStiffness;
		TetStiffness.Init(InStiffness, InMesh.Num());
		TArray<FSolverReal> TetNu;
		TetNu.Init(DefaultPoissonRatio, InMesh.Num());
		TArray<FSolverReal> AlphaJMesh;
		AlphaJMesh.Init(DefaultAlphaJ, InMesh.Num());
		TSharedPtr<FXPBDCorotatedTetrahedralConstraints> CorotatedConstraints = MakeShared<FXPBDCorotatedTetrahedralConstraints>(
			Evolution.GetSoftBodyParticlesRange(SoftBodyId), InMesh, TetStiffness, TetNu, MoveTemp(AlphaJMesh), FDeformableXPBDCorotatedParams());

		Evolution.AddPostInitialGuessParallelInit(SoftBodyId,
			[CorotatedConstraints, &Evolution](const FSolverParticlesRange& Particles, const FSolverReal Dt, const ESolverMode SolverMode)
			{
				if ((SolverMode & ESolverMode::PBD) != ESolverMode::None)
				{
					CorotatedConstraints->Init();
				}
			});
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[CorotatedConstraints, &Evolution](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				CorotatedConstraints->Apply(Particles, Dt);
			});
	}

	inline void AddWeakSpringConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<TArray<int32>>& Indices,
		const TArray<TArray<FSolverReal>>& Weights,
		const TArray<FSolverReal>& Stiffness)
	{
		const FSolverParticlesRange ParticlesRange = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		TSharedPtr<FXPBDWeightedSpringConstraints> WeakConstraints = MakeShared<FXPBDWeightedSpringConstraints>(
			ParticlesRange,
			Indices,
			Weights,
			Stiffness);
		// Set initial target positions for the position-target spring mode (Apply uses bUseConstraintTargetPosition=true)
		TArray<FSolverVec3> Targets;
		Targets.SetNum(Indices.Num());
		for (int32 ConstraintIdx = 0; ConstraintIdx < Indices.Num(); ConstraintIdx++)
		{
			FSolverVec3 WeightedPos((FSolverReal)0.);
			for (int32 LocalIdx = 0; LocalIdx < Indices[ConstraintIdx].Num(); LocalIdx++)
			{
				WeightedPos += Weights[ConstraintIdx][LocalIdx] * ParticlesRange.GetX(Indices[ConstraintIdx][LocalIdx]);
			}
			Targets[ConstraintIdx] = WeightedPos;
		}
		WeakConstraints->UpdateTargets(MoveTemp(Targets));
		Evolution.AddPostInitialGuessParallelInit(SoftBodyId,
			[WeakConstraints](const FSolverParticlesRange& Particles, const FSolverReal Dt, const ESolverMode SolverMode)
			{
				if ((SolverMode & ESolverMode::PBD) != ESolverMode::None)
				{
					WeakConstraints->Init(Particles, Dt);
				}
			});
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[WeakConstraints](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				WeakConstraints->Apply(Particles, Dt);
			});
	}

	// ============================================================================
	// Collision helpers
	// ============================================================================

	// Register LastSubframeCollisionTransformsCCD on the evolution so it auto-sizes with collision particles.
	// Must be called once before any AddCollisionFloor calls.
	inline void RegisterCollisionTransformsArray(FDeformableEvolution& Evolution, Chaos::TArrayCollectionArray<FSolverRigidTransform3>& LastSubframeCollisionTransformsCCD)
	{
		Evolution.AddCollisionParticleArray(&LastSubframeCollisionTransformsCCD);
	}

	inline int32 AddCollisionFloor(FDeformableEvolution& Evolution, FCollectionPropertyMutableFacade& PropertyCollection, int32 GroupId, int32 SoftBodyId,
		Chaos::TArrayCollectionArray<FSolverRigidTransform3>& LastSubframeCollisionTransformsCCD,
		const FSolverVec3& FloorPosition = FSolverVec3(0.),
		FSolverReal CollisionThickness = DefaultCollisionThickness)
	{
		const int32 CollisionRangeId = Evolution.AddCollisionParticleRange(GroupId, /*NumCollisionParticles*/ 1, /*bActivate*/ true);
		Evolution.GetCollisionParticleRange(CollisionRangeId).XArray()[0] = FloorPosition;
		Evolution.GetCollisionParticleRange(CollisionRangeId).GetR()[0] = FSolverRotation3::FromIdentity();
		Evolution.GetCollisionParticleRange(CollisionRangeId).SetGeometry(0, MakeImplicitObjectPtr<Chaos::TPlane<Chaos::FReal, 3>>(Chaos::FVec3(0.f, 0.f, 0.f), Chaos::FVec3(0.f, 0.f, 1.f)));

		// Initialize last-frame transforms to current collision particle state
		const FSolverCollisionParticlesRange CollisionRange = Evolution.GetCollisionParticleRange(CollisionRangeId);
		for (int32 ParticleIdx = 0; ParticleIdx < CollisionRange.GetRangeSize(); ++ParticleIdx)
		{
			LastSubframeCollisionTransformsCCD[ParticleIdx + CollisionRange.GetOffset()] = FSolverRigidTransform3(CollisionRange.XArray()[ParticleIdx], CollisionRange.GetR()[ParticleIdx]);
		}

		// Set CollisionThickness in the property collection so the constraint reads it
		PropertyCollection.AddWeightedFloatValue(FName(TEXT("CollisionThickness")), FVector2f(CollisionThickness, CollisionThickness));

		TSharedPtr<FPBDSoftBodyCollisionConstraint> CollisionConstraint = MakeShared<FPBDSoftBodyCollisionConstraint>(
			LastSubframeCollisionTransformsCCD,
			PropertyCollection, /*InMeshScale*/ FSolverReal(1)
		);
		Evolution.AddPerIterationCollisionPBDConstraintRule(SoftBodyId,
			[&Evolution, CollisionConstraint](FSolverParticlesRange& Particles, const FSolverReal Dt, const TArray<FSolverCollisionParticlesRange>& CollisionParticles)
			{
				const FDeformableEvolutionGroupContext& Context = Evolution.GetGroupContextForSoftBody(Particles.GetRangeId());
				if (Context.NumPBDIterations == 1)
				{
					CollisionConstraint->Apply(Particles, Dt, CollisionParticles);
				}
				else
				{
					CollisionConstraint->ApplyWithPlanarConstraints(Particles, Dt, CollisionParticles, Context.CurrentPBDIteration == 0);
				}
			});
		return CollisionRangeId;
	}

	// ============================================================================
	// Gauss-Seidel helpers
	// ============================================================================

	inline void ComputeIncidentElements(
		const TArray<Chaos::TVec4<int32>>& TetMesh,
		int32 NumParticles,
		TArray<TArray<int32>>& OutIncidentElements,
		TArray<TArray<int32>>& OutIncidentElementsLocal)
	{
		OutIncidentElements.SetNum(NumParticles);
		OutIncidentElementsLocal.SetNum(NumParticles);
		for (int32 ElemIdx = 0; ElemIdx < TetMesh.Num(); ++ElemIdx)
		{
			const Chaos::TVec4<int32>& Tet = TetMesh[ElemIdx];
			for (int32 LocalIdx = 0; LocalIdx < 4; ++LocalIdx)
			{
				const int32 VertIdx = Tet[LocalIdx];
				OutIncidentElements[VertIdx].Add(ElemIdx);
				OutIncidentElementsLocal[VertIdx].Add(LocalIdx);
			}
		}
	}



	// Enable quasistatic mode on the evolution's property collection.
	// Must be called before AdvanceTime so SetSolverProperties picks it up.
	// In quasistatic mode, the evolution sets P = X (no velocity/acceleration initial guess).
	inline void EnableQuasistatics(FCollectionPropertyMutableFacade& PropertyCollection)
	{
		const FName PropertyName = FName(TEXT("DoQuasistatics"));
		int32 KeyIndex = PropertyCollection.GetKeyNameIndex(PropertyName);
		if (KeyIndex == INDEX_NONE)
		{
			KeyIndex = PropertyCollection.AddProperty(PropertyName);
		}
		PropertyCollection.SetValue(KeyIndex, true);
	}

	struct FGSFleshSetup
	{
		TSharedPtr<FGaussSeidelMainConstraints> GSMainConstraint;
		TSharedPtr<FGaussSeidelCorotatedTetrahedralConstraints> GSCorotatedConstraints;
		TSharedPtr<FGaussSeidelSpringConstraints> GSWeakConstraints;
	};

	struct FGSClothSetup
	{
		TSharedPtr<FGaussSeidelMainConstraints> GSMainConstraint;
		TSharedPtr<FGaussSeidelCorotatedTriangleConstraints> GSCorotatedTriangleConstraints;
		TSharedPtr<FGaussSeidelSpringConstraints> GSWeakConstraints;
	};

	// Core registration: register GSMain + optional GSWeak on the evolution.
	// Call after all constraints are added to the setup.
	inline void RegisterGSSetupOnEvolution(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		TSharedPtr<FGaussSeidelMainConstraints>& GSMainConstraint,
		TSharedPtr<FGaussSeidelSpringConstraints>& GSWeakConstraints)
	{
		const FSolverParticlesRange ParticlesRange = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		GSMainConstraint->InitStaticColor(ParticlesRange);

		TSharedPtr<FGaussSeidelMainConstraints> GSMainRef = GSMainConstraint;
		TSharedPtr<FGaussSeidelSpringConstraints> GSWeakInitRef = GSWeakConstraints;
		Evolution.AddPostInitialGuessParallelInit(SoftBodyId,
			[GSMainRef, GSWeakInitRef](const FSolverParticlesRange& Particles, const FSolverReal Dt, const ESolverMode SolverMode)
			{
				if ((SolverMode & ESolverMode::PBD) != ESolverMode::None)
				{
					if (GSWeakInitRef)
					{
						GSWeakInitRef->Init(Particles, Dt);
					}
					GSMainRef->Init(Dt, Particles);
				}
			});
		Evolution.AddPerIterationPBDConstraintRule(SoftBodyId,
			[GSMainRef](FSolverParticlesRange& Particles, const FSolverReal Dt)
			{
				GSMainRef->Apply(Particles, Dt);
			});
	}

	inline void RegisterGSSetupOnEvolution(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		FGSFleshSetup& Setup)
	{
		RegisterGSSetupOnEvolution(Evolution, SoftBodyId, Setup.GSMainConstraint, Setup.GSWeakConstraints);
	}

	inline void RegisterGSSetupOnEvolution(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		FGSClothSetup& Setup)
	{
		RegisterGSSetupOnEvolution(Evolution, SoftBodyId, Setup.GSMainConstraint, Setup.GSWeakConstraints);
	}

	// Add GS corotated to an existing FGSFleshSetup.
	// Must be called before RegisterGSSetupOnEvolution.
	inline void AddGSCorotatedToSetup(
		FGSFleshSetup& Setup,
		const FSolverParticlesRange& ParticlesRange,
		const TArray<Chaos::TVec4<int32>>& TetMesh,
		FSolverReal InStiffness)
	{
		const int32 NumParticles = ParticlesRange.Size();

		TArray<FSolverReal> TetStiffness;
		TetStiffness.Init(InStiffness, TetMesh.Num());
		TArray<FSolverReal> TetNu;
		TetNu.Init(DefaultPoissonRatio, TetMesh.Num());
		TArray<FSolverReal> AlphaJMesh;
		AlphaJMesh.Init(DefaultAlphaJ, TetMesh.Num());

		TArray<TArray<int32>> IncidentElements, IncidentElementsLocal;
		ComputeIncidentElements(TetMesh, NumParticles, IncidentElements, IncidentElementsLocal);

		Setup.GSCorotatedConstraints = MakeShared<FGaussSeidelCorotatedTetrahedralConstraints>(
			ParticlesRange, TetMesh, TetStiffness, TetNu, MoveTemp(AlphaJMesh),
			MoveTemp(IncidentElements), MoveTemp(IncidentElementsLocal),
			0, NumParticles,
			/*bDoQuasistatics =*/ false,
			/*bDoSOR =*/ true,
			/*OmegaSOR =*/ (FSolverReal)1.6);

		Setup.GSMainConstraint->AddStaticConstraints(
			Setup.GSCorotatedConstraints->GetMeshArray(),
			Setup.GSCorotatedConstraints->GetIncidentElements(),
			Setup.GSCorotatedConstraints->GetIncidentElementsLocal());

		const int32 StaticIndex = Setup.GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);
		TSharedPtr<FGaussSeidelCorotatedTetrahedralConstraints> GSCorotatedRef = Setup.GSCorotatedConstraints;
		Setup.GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] =
			[GSCorotatedRef](const FSolverParticlesRange& Particles, const int32 ElementIndex, const int32 ElementIndexLocal,
				const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSCorotatedRef->AddHyperelasticResidualAndHessian(Particles, ElementIndex, ElementIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};
	}

	inline FGSFleshSetup AddGSCorotatedConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<Chaos::TVec4<int32>>& TetMesh,
		FSolverReal InStiffness)
	{
		FGSFleshSetup Setup;
		const FSolverParticlesRange ParticlesRange = Evolution.GetSoftBodyParticlesRange(SoftBodyId);

		Setup.GSMainConstraint = MakeShared<FGaussSeidelMainConstraints>(
			ParticlesRange,
			/*bDoQuasistatics =*/ false,
			/*bDoSOR =*/ true,
			/*OmegaSOR =*/ (FSolverReal)1.6);

		AddGSCorotatedToSetup(Setup, ParticlesRange, TetMesh, InStiffness);
		RegisterGSSetupOnEvolution(Evolution, SoftBodyId, Setup);

		return Setup;
	}

	// Core: Add GS springs to an existing GSMain/GSWeak pair.
	// Must be called before the setup is registered on the evolution (before InitStaticColor).
	inline void AddGSSpringsToSetup(
		TSharedPtr<FGaussSeidelMainConstraints>& GSMainConstraint,
		TSharedPtr<FGaussSeidelSpringConstraints>& GSWeakConstraints,
		const FSolverParticlesRange& ParticlesRange,
		const TArray<TArray<int32>>& Indices,
		const TArray<TArray<FSolverReal>>& Weights,
		const TArray<FSolverReal>& Stiffness,
		const TArray<TArray<int32>>& SecondIndices,
		const TArray<TArray<FSolverReal>>& SecondWeights)
	{
		TArray<bool> IsAnisotropic;
		IsAnisotropic.Init(false, Indices.Num());
		TArray<bool> IsZeroRestLength;
		IsZeroRestLength.Init(false, Indices.Num());

		GSWeakConstraints = MakeShared<FGaussSeidelSpringConstraints>(
			Indices, Weights, Stiffness, SecondIndices, SecondWeights,
			IsAnisotropic, IsZeroRestLength);
		GSWeakConstraints->ComputeInitialWCData(ParticlesRange);

		const TArray<TArray<int32>>* StaticIncidentElements = nullptr;
		const TArray<TArray<int32>>* StaticIncidentElementsLocal = nullptr;
		const TArray<TArray<int32>>& StaticConstraints = GSWeakConstraints->GetStaticConstraintArrays(StaticIncidentElements, StaticIncidentElementsLocal);
		GSMainConstraint->AddStaticConstraints(StaticConstraints, *StaticIncidentElements, *StaticIncidentElementsLocal);

		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);
		TSharedPtr<FGaussSeidelSpringConstraints> GSWeakRef = GSWeakConstraints;
		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] =
			[GSWeakRef](const FSolverParticlesRange& Particles, const int32 ConstraintIndex, const int32 ConstraintIndexLocal,
				const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSWeakRef->AddWCResidual(Particles, ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};

		const int32 PerNodeIndex = GSMainConstraint->AddPerNodeHessianRange(1);
		GSMainConstraint->PerNodeHessian()[PerNodeIndex] =
			[GSWeakRef](const int32 ParticleIdx, const FSolverReal Dt, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSWeakRef->AddWCHessian(ParticleIdx, Dt, ParticleHessian);
			};
	}

	inline void AddGSSpringsToSetup(
		FGSFleshSetup& Setup,
		const FSolverParticlesRange& ParticlesRange,
		const TArray<TArray<int32>>& Indices,
		const TArray<TArray<FSolverReal>>& Weights,
		const TArray<FSolverReal>& Stiffness,
		const TArray<TArray<int32>>& SecondIndices,
		const TArray<TArray<FSolverReal>>& SecondWeights)
	{
		AddGSSpringsToSetup(Setup.GSMainConstraint, Setup.GSWeakConstraints, ParticlesRange,
			Indices, Weights, Stiffness, SecondIndices, SecondWeights);
	}

	inline void AddGSSpringsToSetup(
		FGSClothSetup& Setup,
		const FSolverParticlesRange& ParticlesRange,
		const TArray<TArray<int32>>& Indices,
		const TArray<TArray<FSolverReal>>& Weights,
		const TArray<FSolverReal>& Stiffness,
		const TArray<TArray<int32>>& SecondIndices,
		const TArray<TArray<FSolverReal>>& SecondWeights)
	{
		AddGSSpringsToSetup(Setup.GSMainConstraint, Setup.GSWeakConstraints, ParticlesRange,
			Indices, Weights, Stiffness, SecondIndices, SecondWeights);
	}

	inline FGSFleshSetup AddGSSpringConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<TArray<int32>>& Indices,
		const TArray<TArray<FSolverReal>>& Weights,
		const TArray<FSolverReal>& Stiffness,
		const TArray<TArray<int32>>& SecondIndices,
		const TArray<TArray<FSolverReal>>& SecondWeights)
	{
		FGSFleshSetup Setup;
		const FSolverParticlesRange ParticlesRange = Evolution.GetSoftBodyParticlesRange(SoftBodyId);

		Setup.GSMainConstraint = MakeShared<FGaussSeidelMainConstraints>(
			ParticlesRange,
			/*bDoQuasistatics =*/ false,
			/*bDoSOR =*/ true,
			/*OmegaSOR =*/ (FSolverReal)1.6);

		AddGSSpringsToSetup(Setup, ParticlesRange, Indices, Weights, Stiffness, SecondIndices, SecondWeights);
		RegisterGSSetupOnEvolution(Evolution, SoftBodyId, Setup);

		return Setup;
	}

	// Add GS corotated triangle to an existing FGSClothSetup.
	// Must be called before RegisterGSSetupOnEvolution.
	inline void AddGSCorotatedTriangleToSetup(
		FGSClothSetup& Setup,
		const FSolverParticlesRange& ParticlesRange,
		const TArray<TVec3<int32>>& TriMesh,
		FSolverReal InStiffness)
	{
		Setup.GSCorotatedTriangleConstraints = MakeShared<FGaussSeidelCorotatedTriangleConstraints>(
			ParticlesRange, TriMesh, false, InStiffness);

		TArray<TArray<int32>> ConstraintArrays = Setup.GSCorotatedTriangleConstraints->GetConstraintsArray();
		TArray<TArray<int32>> IncidentElementsLocal;
		TArray<TArray<int32>> IncidentElements = Chaos::Utilities::ComputeIncidentElements(ConstraintArrays, &IncidentElementsLocal);

		Setup.GSMainConstraint->AddStaticConstraints(ConstraintArrays, IncidentElements, IncidentElementsLocal);

		const int32 StaticIndex = Setup.GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);
		TSharedPtr<FGaussSeidelCorotatedTriangleConstraints> GSCorotRef = Setup.GSCorotatedTriangleConstraints;
		Setup.GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] =
			[GSCorotRef](const FSolverParticlesRange& Particles, const int32 ElementIndex, const int32 ElementIndexLocal,
				const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSCorotRef->AddHyperelasticResidualAndHessian(Particles, ElementIndex, ElementIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};
	}

	inline FGSClothSetup AddGSCorotatedTriangleConstraint(
		FDeformableEvolution& Evolution,
		int32 SoftBodyId,
		const TArray<TVec3<int32>>& TriMesh,
		FSolverReal InStiffness)
	{
		FGSClothSetup Setup;
		const FSolverParticlesRange ParticlesRange = Evolution.GetSoftBodyParticlesRange(SoftBodyId);

		Setup.GSMainConstraint = MakeShared<FGaussSeidelMainConstraints>(
			ParticlesRange,
			/*bDoQuasistatics =*/ false,
			/*bDoSOR =*/ true,
			/*OmegaSOR =*/ (FSolverReal)1.6);

		AddGSCorotatedTriangleToSetup(Setup, ParticlesRange, TriMesh, InStiffness);
		RegisterGSSetupOnEvolution(Evolution, SoftBodyId, Setup);

		return Setup;
	}

	// ============================================================================
	// Cross-asset XPBD helpers
	// ============================================================================

	inline TSharedPtr<FXPBDWeightedSpringConstraints> AddXPBDCrossAssetSpring(
		FDeformableEvolution& Evolution,
		int32 SourceSoftBodyId,
		int32 TargetSoftBodyId,
		const TArray<TArray<int32>>& SourceIndices,
		const TArray<TArray<FSolverReal>>& SourceWeights,
		const TArray<FSolverReal>& Stiffness,
		const TArray<TArray<int32>>& TargetIndices,
		const TArray<TArray<FSolverReal>>& TargetWeights)
	{
		TSharedPtr<FXPBDWeightedSpringConstraints> CrossAssetSpring = MakeShared<FXPBDWeightedSpringConstraints>(
			Evolution.GetSoftBodyParticlesRange(SourceSoftBodyId),
			Evolution.GetSoftBodyParticlesRange(TargetSoftBodyId),
			SourceIndices,
			SourceWeights,
			Stiffness,
			TargetIndices,
			TargetWeights);

		// Register init
		TSharedPtr<FXPBDWeightedSpringConstraints> SpringRef = CrossAssetSpring;
		int32 SrcId = SourceSoftBodyId;
		int32 TgtId = TargetSoftBodyId;
		Evolution.AddPostInitialGuessCrossAssetInit(
			[SpringRef, &Evolution, SrcId, TgtId](const TArray<FSolverParticlesRange>& Particles, const FSolverReal Dt)
			{
				SpringRef->Init(Evolution.GetSoftBodyParticlesRange(SrcId), Dt);
			});

		// Register apply rule
		Evolution.AddPerIterationPBDCrossAssetConstraintRule(SourceSoftBodyId, TargetSoftBodyId,
			[SpringRef](FSolverParticlesRange& SourceParticles, FSolverParticlesRange& TargetParticles, const FSolverReal Dt)
			{
				SpringRef->ApplyInParallel(SourceParticles, TargetParticles, Dt);
			});

		return CrossAssetSpring;
	}

	inline TSharedPtr<FXPBDWeightedRepulsionSpringConstraints> AddXPBDCrossAssetRepulsion(
		FDeformableEvolution& Evolution,
		int32 SourceSoftBodyId,
		int32 TargetSoftBodyId,
		const TArray<TArray<int32>>& SourceIndices,
		const TArray<TArray<FSolverReal>>& SourceWeights,
		const TArray<FSolverReal>& Stiffness,
		const TArray<TArray<int32>>& TargetIndices,
		const TArray<TArray<FSolverReal>>& TargetWeights,
		const TArray<FSolverReal>& RepulsionRadius)
	{
		TSharedPtr<FXPBDWeightedRepulsionSpringConstraints> RepulsionSpring = MakeShared<FXPBDWeightedRepulsionSpringConstraints>(
			Evolution.GetSoftBodyParticlesRange(SourceSoftBodyId),
			Evolution.GetSoftBodyParticlesRange(TargetSoftBodyId),
			SourceIndices,
			SourceWeights,
			Stiffness,
			TargetIndices,
			TargetWeights,
			RepulsionRadius);

		// Register init
		TSharedPtr<FXPBDWeightedRepulsionSpringConstraints> SpringRef = RepulsionSpring;
		int32 SrcId = SourceSoftBodyId;
		Evolution.AddPostInitialGuessCrossAssetInit(
			[SpringRef, &Evolution, SrcId](const TArray<FSolverParticlesRange>& Particles, const FSolverReal Dt)
			{
				SpringRef->Init(Evolution.GetSoftBodyParticlesRange(SrcId), Dt);
			});

		// Register apply rule
		Evolution.AddPerIterationPBDCrossAssetConstraintRule(SourceSoftBodyId, TargetSoftBodyId,
			[SpringRef](FSolverParticlesRange& SourceParticles, FSolverParticlesRange& TargetParticles, const FSolverReal Dt)
			{
				SpringRef->ApplyInParallel(SourceParticles, TargetParticles, Dt);
			});

		return RepulsionSpring;
	}

	// ============================================================================
	// Cross-asset Gauss-Seidel helpers
	// ============================================================================

	inline TSharedRef<FGaussSeidelCrossAssetSpringConstraints> AddGSCrossAssetSpring(
		FDeformableEvolution& Evolution,
		int32 SourceSoftBodyId,
		int32 TargetSoftBodyId,
		const TArray<TArray<int32>>& SourceIndices,
		const TArray<TArray<FSolverReal>>& SourceWeights,
		const TArray<FSolverReal>& Stiffness,
		const TArray<TArray<int32>>& TargetIndices,
		const TArray<TArray<FSolverReal>>& TargetWeights,
		TSharedPtr<FGaussSeidelMainConstraints> SourceGSMain,
		TSharedPtr<FGaussSeidelMainConstraints> TargetGSMain,
		bool bIsAnisotropic = false,
		bool bIsZeroRestLength = false)
	{
		TSharedRef<FGaussSeidelCrossAssetSpringConstraints> GSSpring = MakeShared<FGaussSeidelCrossAssetSpringConstraints>(
			Evolution.GetSoftBodyParticlesRange(SourceSoftBodyId),
			Evolution.GetSoftBodyParticlesRange(TargetSoftBodyId),
			SourceIndices,
			SourceWeights,
			Stiffness,
			TargetIndices,
			TargetWeights,
			bIsAnisotropic,
			bIsZeroRestLength);

		// Register init on evolution (cross-asset init range)
		int32 SrcId = SourceSoftBodyId;
		int32 TgtId = TargetSoftBodyId;
		Evolution.AddPostInitialGuessCrossAssetInit(
			[GSSpring, &Evolution, SrcId, TgtId](const TArray<FSolverParticlesRange>& Particles, const FSolverReal Dt)
			{
				GSSpring->Init(Evolution.GetSoftBodyParticlesRange(SrcId), Evolution.GetSoftBodyParticlesRange(TgtId));
			});

		// Register source-side on SourceGSMain
		const TArray<TArray<int32>>* SrcStaticIncidentElements = nullptr;
		const TArray<TArray<int32>>* SrcStaticIncidentElementsLocal = nullptr;
		const TArray<TArray<int32>>& SrcStaticConstraints = GSSpring->GetSourceStaticConstraintArrays(SrcStaticIncidentElements, SrcStaticIncidentElementsLocal);
		SourceGSMain->AddStaticConstraints(SrcStaticConstraints, *SrcStaticIncidentElements, *SrcStaticIncidentElementsLocal);

		const int32 SrcStaticIdx = SourceGSMain->AddStaticConstraintResidualAndHessianRange(1);
		SourceGSMain->StaticConstraintResidualAndHessian()[SrcStaticIdx] =
			[GSSpring, &Evolution, SrcId, TgtId](const FSolverParticlesRange& Particles, const int32 ConstraintIndex,
				const int32 ConstraintIndexLocal, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual,
				Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSSpring->AddSourceWCResidual(Evolution.GetSoftBodyParticlesRange(SrcId),
					Evolution.GetSoftBodyParticlesRange(TgtId), ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual);
			};

		const int32 SrcPerNodeIdx = SourceGSMain->AddPerNodeHessianRange(1);
		SourceGSMain->PerNodeHessian()[SrcPerNodeIdx] =
			[GSSpring](const int32 ParticleIdx, const FSolverReal Dt, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSSpring->AddSourceWCHessian(ParticleIdx, Dt, ParticleHessian);
			};

		// Register target-side on TargetGSMain
		const TArray<TArray<int32>>* TgtStaticIncidentElements = nullptr;
		const TArray<TArray<int32>>* TgtStaticIncidentElementsLocal = nullptr;
		const TArray<TArray<int32>>& TgtStaticConstraints = GSSpring->GetTargetStaticConstraintArrays(TgtStaticIncidentElements, TgtStaticIncidentElementsLocal);
		TargetGSMain->AddStaticConstraints(TgtStaticConstraints, *TgtStaticIncidentElements, *TgtStaticIncidentElementsLocal);

		const int32 TgtStaticIdx = TargetGSMain->AddStaticConstraintResidualAndHessianRange(1);
		TargetGSMain->StaticConstraintResidualAndHessian()[TgtStaticIdx] =
			[GSSpring, &Evolution, SrcId, TgtId](const FSolverParticlesRange& Particles, const int32 ConstraintIndex,
				const int32 ConstraintIndexLocal, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual,
				Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSSpring->AddTargetWCResidual(Evolution.GetSoftBodyParticlesRange(SrcId),
					Evolution.GetSoftBodyParticlesRange(TgtId), ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual);
			};

		const int32 TgtPerNodeIdx = TargetGSMain->AddPerNodeHessianRange(1);
		TargetGSMain->PerNodeHessian()[TgtPerNodeIdx] =
			[GSSpring](const int32 ParticleIdx, const FSolverReal Dt, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSSpring->AddTargetWCHessian(ParticleIdx, Dt, ParticleHessian);
			};

		// Re-init coloring after adding cross-asset constraints
		SourceGSMain->InitStaticColor(Evolution.GetSoftBodyParticlesRange(SourceSoftBodyId));
		TargetGSMain->InitStaticColor(Evolution.GetSoftBodyParticlesRange(TargetSoftBodyId));

		return GSSpring;
	}

	inline TSharedRef<FGaussSeidelRepulsionSpringConstraints> AddGSCrossAssetRepulsion(
		FDeformableEvolution& Evolution,
		int32 SourceSoftBodyId,
		int32 TargetSoftBodyId,
		const TArray<TArray<int32>>& SourceIndices,
		const TArray<TArray<FSolverReal>>& SourceWeights,
		const TArray<FSolverReal>& Stiffness,
		const TArray<TArray<int32>>& TargetIndices,
		const TArray<TArray<FSolverReal>>& TargetWeights,
		const TArray<float>& RepulsionRadius,
		TSharedPtr<FGaussSeidelMainConstraints> SourceGSMain,
		TSharedPtr<FGaussSeidelMainConstraints> TargetGSMain)
	{
		TSharedRef<FGaussSeidelRepulsionSpringConstraints> GSRepulsion = MakeShared<FGaussSeidelRepulsionSpringConstraints>(
			Evolution.GetSoftBodyParticlesRange(SourceSoftBodyId),
			Evolution.GetSoftBodyParticlesRange(TargetSoftBodyId),
			SourceIndices,
			SourceWeights,
			Stiffness,
			TargetIndices,
			TargetWeights,
			RepulsionRadius);

		// Register as transient on source GSMain
		const TArray<TArray<int32>>* SrcIncidentElements = nullptr;
		const TArray<TArray<int32>>* SrcIncidentElementsLocal = nullptr;
		const TArray<TArray<int32>>& SrcConstraints = GSRepulsion->GetSourceStaticConstraintArrays(SrcIncidentElements, SrcIncidentElementsLocal);
		SourceGSMain->AddTransientConstraints(SrcConstraints, *SrcIncidentElements, *SrcIncidentElementsLocal, /*CheckIncidentElements =*/ true);

		const int32 SrcTransientIdx = SourceGSMain->AddTransientConstraintResidualAndHessianRange(1);
		int32 SrcId = SourceSoftBodyId;
		int32 TgtId = TargetSoftBodyId;
		SourceGSMain->TransientConstraintResidualAndHessian()[SrcTransientIdx] =
			[GSRepulsion, &Evolution, SrcId, TgtId](const FSolverParticlesRange& Particles, const int32 ConstraintIndex,
				const int32 ConstraintIndexLocal, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual,
				Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSRepulsion->AddSourceWCResidual(Evolution.GetSoftBodyParticlesRange(SrcId),
					Evolution.GetSoftBodyParticlesRange(TgtId), ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual);
			};

		const int32 SrcPerNodeIdx = SourceGSMain->AddTransientPerNodeHessianRange(1);
		SourceGSMain->TransientPerNodeHessian()[SrcPerNodeIdx] =
			[GSRepulsion](const int32 ParticleIdx, const FSolverReal Dt, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSRepulsion->AddSourceWCHessian(ParticleIdx, Dt, ParticleHessian);
			};

		// Register as transient on target GSMain
		const TArray<TArray<int32>>* TgtIncidentElements = nullptr;
		const TArray<TArray<int32>>* TgtIncidentElementsLocal = nullptr;
		const TArray<TArray<int32>>& TgtConstraints = GSRepulsion->GetTargetStaticConstraintArrays(TgtIncidentElements, TgtIncidentElementsLocal);
		TargetGSMain->AddTransientConstraints(TgtConstraints, *TgtIncidentElements, *TgtIncidentElementsLocal, /*CheckIncidentElements =*/ true);

		const int32 TgtTransientIdx = TargetGSMain->AddTransientConstraintResidualAndHessianRange(1);
		TargetGSMain->TransientConstraintResidualAndHessian()[TgtTransientIdx] =
			[GSRepulsion, &Evolution, SrcId, TgtId](const FSolverParticlesRange& Particles, const int32 ConstraintIndex,
				const int32 ConstraintIndexLocal, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual,
				Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSRepulsion->AddTargetWCResidual(Evolution.GetSoftBodyParticlesRange(SrcId),
					Evolution.GetSoftBodyParticlesRange(TgtId), ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual);
			};

		const int32 TgtPerNodeIdx = TargetGSMain->AddTransientPerNodeHessianRange(1);
		TargetGSMain->TransientPerNodeHessian()[TgtPerNodeIdx] =
			[GSRepulsion](const int32 p, const FSolverReal Dt, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				GSRepulsion->AddTargetWCHessian(p, Dt, ParticleHessian);
			};

		// Init coloring (static must be called before transient)
		SourceGSMain->InitStaticColor(Evolution.GetSoftBodyParticlesRange(SourceSoftBodyId));
		TargetGSMain->InitStaticColor(Evolution.GetSoftBodyParticlesRange(TargetSoftBodyId));
		SourceGSMain->InitTransientColor(Evolution.GetSoftBodyParticlesRange(SourceSoftBodyId));
		TargetGSMain->InitTransientColor(Evolution.GetSoftBodyParticlesRange(TargetSoftBodyId));

		// GSMain::Init wipes transient topology each frame; re-seed after Init, before Apply.
		Evolution.AddPostInitialGuessCrossAssetInit(
			[GSRepulsion, &Evolution, SrcId, TgtId, SourceGSMain, TargetGSMain](const TArray<FSolverParticlesRange>& /*Particles*/, const FSolverReal /*Dt*/)
			{
				const TArray<TArray<int32>>* SrcIE = nullptr;
				const TArray<TArray<int32>>* SrcIEL = nullptr;
				const TArray<TArray<int32>>& SrcC = GSRepulsion->GetSourceStaticConstraintArrays(SrcIE, SrcIEL);
				SourceGSMain->AddTransientConstraints(SrcC, *SrcIE, *SrcIEL, /*CheckIncidentElements =*/ true);

				const TArray<TArray<int32>>* TgtIE = nullptr;
				const TArray<TArray<int32>>* TgtIEL = nullptr;
				const TArray<TArray<int32>>& TgtC = GSRepulsion->GetTargetStaticConstraintArrays(TgtIE, TgtIEL);
				TargetGSMain->AddTransientConstraints(TgtC, *TgtIE, *TgtIEL, /*CheckIncidentElements =*/ true);

				SourceGSMain->InitTransientColor(Evolution.GetSoftBodyParticlesRange(SrcId));
				TargetGSMain->InitTransientColor(Evolution.GetSoftBodyParticlesRange(TgtId));
			});

		return GSRepulsion;
	}

	// ============================================================================
	// Time stepping and point utilities
	// ============================================================================

	inline void AdvanceTime(
		FDeformableEvolution& Evolution,
		FCollectionPropertyMutableFacade& PropertyCollection,
		const int32 NumFrames = 1,
		const int32 NumIterations = 1,
		const int32 FPS = 24)
	{
		check(NumIterations > 0);
		const FName PropertyName = FName(TEXT("NumIterations"));
		int32 KeyIndex = PropertyCollection.GetKeyNameIndex(PropertyName);
		if (KeyIndex == INDEX_NONE)
		{
			KeyIndex = PropertyCollection.AddProperty(PropertyName);
		}
		PropertyCollection.SetValue(KeyIndex, NumIterations);
		Evolution.SetSolverProperties(/*LODProperties =*/ PropertyCollection, /*LODInvariantProperties =*/ PropertyCollection);
		check(FPS > 0);
		const FSolverReal Dt = 1.0 / FPS;
		for (int32 FrameIdx = 0; FrameIdx < NumFrames; FrameIdx++)
		{
			Evolution.AdvanceOneTimeStep(Dt, /*TimeDependentIterationMultiplier = */ 1);
		}
	}

	inline TArray<Chaos::FSolverVec3> CopySoftBodyParticlePositions(const FDeformableEvolution& Evolution, int32 SoftBodyId)
	{
		TArray<Chaos::FSolverVec3> Positions;
		const FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		Positions.SetNum(Particles.Size());
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			Positions[ParticleIdx] = Particles.GetX(ParticleIdx);
		}
		return Positions;
	}

	inline void ResetSoftBody(FDeformableEvolution& Evolution, int32 SoftBodyId, const TArray<Chaos::FSolverVec3>& Positions)
	{
		FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			Particles.X(ParticleIdx) = Positions[ParticleIdx];
			Particles.V(ParticleIdx) = Chaos::FSolverVec3(0);
		}
	}

	// ============================================================================
	// Normal computation (matches solver's FDeformableSimulationCloth::UpdateNormals)
	// ============================================================================

	// Compute per-vertex normals from a triangle mesh and particle positions.
	// Uses the same FTriangleMesh::GetFaceNormals + GetPointNormals path as the solver.
	inline void ComputePointNormals(Chaos::FTriangleMesh& TriMesh, const FSolverParticlesRange& Particles, TArrayView<FSolverVec3> OutNormals)
	{
		TArray<FSolverVec3> Positions;
		Positions.SetNum(Particles.Size());
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			Positions[ParticleIdx] = Particles.GetX(ParticleIdx);
		}
		TArray<FSolverVec3> FaceNormals;
		TriMesh.GetFaceNormals(FaceNormals, TConstArrayView<FSolverVec3>(Positions), /*ReturnEmptyOnError =*/ false);
		TriMesh.GetPointNormals(OutNormals, TConstArrayView<FSolverVec3>(FaceNormals), /*bUseGlobalArray =*/ false);
	}

	// ============================================================================
	// Measurement utilities
	// ============================================================================

	inline FSolverReal GetTriangleArea(const FSolverVec3& A, const FSolverVec3& B, const FSolverVec3& C)
	{
		return (FSolverReal)0.5 * FSolverVec3::CrossProduct(B - A, C - A).Size();
	}

	inline FSolverReal GetMaxParticleDistance(const FDeformableEvolution& Evolution, int32 SoftBodyId, const FSolverVec3& ReferencePoint)
	{
		const FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		FSolverReal MaxDist = 0;
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			const FSolverReal Dist = (Particles.GetX(ParticleIdx) - ReferencePoint).Size();
			MaxDist = FMath::Max(MaxDist, Dist);
		}
		return MaxDist;
	}

	inline FSolverReal GetMinInterBodyDistance(const FDeformableEvolution& Evolution, int32 SoftBodyIdA, int32 SoftBodyIdB)
	{
		const FSolverParticlesRange ParticlesA = Evolution.GetSoftBodyParticlesRange(SoftBodyIdA);
		const FSolverParticlesRange ParticlesB = Evolution.GetSoftBodyParticlesRange(SoftBodyIdB);
		FSolverReal MinDist = TNumericLimits<FSolverReal>::Max();
		for (int32 ParticleIdxA = 0; ParticleIdxA < ParticlesA.Size(); ++ParticleIdxA)
		{
			for (int32 ParticleIdxB = 0; ParticleIdxB < ParticlesB.Size(); ++ParticleIdxB)
			{
				const FSolverReal Dist = (ParticlesA.GetX(ParticleIdxA) - ParticlesB.GetX(ParticleIdxB)).Size();
				MinDist = FMath::Min(MinDist, Dist);
			}
		}
		return MinDist;
	}

	inline FSolverReal GetMaxDisplacement(const FDeformableEvolution& Evolution, int32 SoftBodyId, const TArray<FSolverVec3>& InitialPositions)
	{
		const FSolverParticlesRange Particles = Evolution.GetSoftBodyParticlesRange(SoftBodyId);
		FSolverReal MaxDisp = 0;
		for (int32 ParticleIdx = 0; ParticleIdx < Particles.Size(); ++ParticleIdx)
		{
			const FSolverReal Disp = (Particles.GetX(ParticleIdx) - InitialPositions[ParticleIdx]).Size();
			MaxDisp = FMath::Max(MaxDisp, Disp);
		}
		return MaxDisp;
	}

	inline FSolverReal SimulateAndMeasureMaxDisplacement(
		FDeformableEvolution& Evolution,
		FCollectionPropertyMutableFacade& PropertyCollection,
		int32 SoftBodyId,
		int32 NumFrames,
		int32 NumIterations,
		int32 FPS)
	{
		const TArray<FSolverVec3> InitPos = CopySoftBodyParticlePositions(Evolution, SoftBodyId);
		AdvanceTime(Evolution, PropertyCollection, NumFrames, NumIterations, FPS);
		return GetMaxDisplacement(Evolution, SoftBodyId, InitPos);
	}

	// Analytic free-fall displacement vector for forward Euler: V += Dt*g, then P += Dt*V.
	// Discrete sum after N steps from rest: N*(N+1)/2 * g * Dt^2.
	// The (NumFrames+1)/NumFrames factor vs continuous 0.5*g*T^2 accounts for
	// the velocity update happening before the position update.
	inline FSolverVec3 AnalyticForwardEulerDisplacement(
		int32 NumFrames = DefaultNumFrames,
		int32 FPS = DefaultFPS,
		const FSolverVec3& GravityVec = DefaultGravityVec)
	{
		const FSolverReal TimeElapsed = FSolverReal(NumFrames) / FSolverReal(FPS);
		const FSolverReal Scale = (FSolverReal)0.5 * FSolverReal(NumFrames + 1) / FSolverReal(NumFrames) * TimeElapsed * TimeElapsed;
		return GravityVec * Scale;
	}


} // namespace ChaosDeformableTests