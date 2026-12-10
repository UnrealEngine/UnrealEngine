// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Common/ChaosDeformableFakeSimulationMesh.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/Deformable/ChaosDeformableSolverTypes.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCloth.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "HAL/IConsoleManager.h"
#include "Templates/UniquePtr.h"

namespace ChaosDeformableTests
{
	constexpr float SolverTestDeltaTime = 1.f / 30.f;
	constexpr float SolverTestDefaultGravityZ = -980.665f;
	// Large enough to never limit a falling test particle, while still marking every particle dynamic
	constexpr float SolverTestUnlimitedMaxDistance = 1.e6f;

	/** Property collection with the solver-level keys used by FUnifiedDeformableSolver. */
	// The solver keys are protected on FUnifiedDeformableSolver, so they stay literal
	inline TSharedPtr<FManagedArrayCollection> MakeSolverPropertyCollection(int32 NumIterations = 1, int32 NumSubsteps = 1)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.DefineSchema();
		Properties.AddValue(FName("NumIterations"), NumIterations);
		Properties.AddValue(FName("MaxNumIterations"), FMath::Max(NumIterations, 1));
		Properties.AddValue(FName("NumSubsteps"), NumSubsteps);
		return Collection;
	}

	/**
	 * Property collection for one cloth LOD: dynamic particles (large max distance), uniform mass, no damping.
	 * Tests add the constraint keys they exercise on top.
	 */
	inline TSharedPtr<FManagedArrayCollection> MakeClothPropertyCollection(float UniformMass = 1.f)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.DefineSchema();
		Properties.AddValue(Chaos::FDeformableSimulationCloth::MassModeName, (int32)Chaos::FDeformableSimulationBase::EMassMode::UniformMass);
		Properties.AddWeightedFloatValue(Chaos::FDeformableSimulationCloth::MassValueName, FVector2f(UniformMass));
		Properties.AddValue(Chaos::FDeformableSimulationCloth::MinPerParticleMassName, 0.0001f);
		Properties.AddWeightedFloatValue(Chaos::Softs::FPBDSphericalConstraint::MaxDistanceName, FVector2f(SolverTestUnlimitedMaxDistance));
		Properties.AddWeightedFloatValue(Chaos::FDeformableSimulationCloth::DampingCoefficientName, FVector2f(0.f));
		Properties.AddValue(Chaos::FDeformableSimulationCloth::LocalDampingCoefficientName, 0.f);
		// Keep the reference frame motion fully transferred, so moving a test mesh doesn't inject fictitious velocities
		Properties.AddValue(Chaos::FDeformableSimulationBase::LinearVelocityScaleName, FVector3f(1.f));
		Properties.AddValue(Chaos::FDeformableSimulationBase::AngularVelocityScaleName, 1.f);
		return Collection;
	}

	/** Set (or add) a property value on a collection created by one of the Make*PropertyCollection helpers. */
	template<typename T>
	void SetProperty(const TSharedPtr<FManagedArrayCollection>& Collection, const FName& Key, const T& Value)
	{
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		if (Properties.GetKeyNameIndex(Key) == INDEX_NONE)
		{
			Properties.AddValue(Key, Value);
		}
		else
		{
			Properties.SetValue(Key, Value);
		}
	}

	/**
	 * Replace the fixture's unit velocity scales with the cloth asset defaults, so the reference frame motion is only partly
	 * transferred and the rest is carried rigidly or shows up as fictitious forces.
	 * Values from FChaosClothAssetSimulationVelocityScaleConfigNode (SimulationVelocityScaleConfigNode.h): reference bone space,
	 * linear and angular velocity scale 0.75, max velocity scale 1, fictitious angular scale 1, no clamping.
	 */
	inline void SetProductionVelocityScale(const TSharedPtr<FManagedArrayCollection>& Collection)
	{
		SetProperty(Collection, Chaos::FDeformableSimulationBase::VelocityScaleSpaceName, (int32)EChaosSoftsSimulationSpace::ReferenceBoneSpace);
		SetProperty(Collection, Chaos::FDeformableSimulationBase::LinearVelocityScaleName, FVector3f(0.75f));
		SetProperty(Collection, Chaos::FDeformableSimulationBase::AngularVelocityScaleName, 0.75f);
		SetProperty(Collection, Chaos::FDeformableSimulationBase::MaxVelocityScaleName, 1.f);
		SetProperty(Collection, Chaos::FDeformableSimulationBase::FictitiousAngularScaleName, 1.f);
	}

	inline void SetWeightedProperty(const TSharedPtr<FManagedArrayCollection>& Collection, const FName& Key, const FVector2f& Value, const FString& WeightMapName = FString())
	{
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		int32 KeyIndex = Properties.GetKeyNameIndex(Key);
		if (KeyIndex == INDEX_NONE)
		{
			KeyIndex = Properties.AddWeightedFloatValue(Key, Value);
		}
		else
		{
			Properties.SetWeightedFloatValue(KeyIndex, Value);
		}
		if (!WeightMapName.IsEmpty())
		{
			Properties.SetStringValue(KeyIndex, WeightMapName);
		}
	}

	/** Set a console variable for the lifetime of the scope, restoring its previous value afterwards. */
	class FScopedCVar
	{
	public:
		FScopedCVar(const TCHAR* Name, const FString& Value)
			: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (Variable)
			{
				PreviousValue = Variable->GetString();
				Variable->Set(*Value, ECVF_SetByCode);
			}
		}

		~FScopedCVar()
		{
			if (Variable)
			{
				Variable->Set(*PreviousValue, ECVF_SetByCode);
			}
		}

		bool IsValid() const { return Variable != nullptr; }

	private:
		IConsoleVariable* Variable = nullptr;
		FString PreviousValue;
	};

	/**
	 * Owns a FUnifiedDeformableSolver with its config, plus any fake meshes, configs and cloth deformables added to it.
	 * Tears down in solver order: deformables leave the solver before the solver, configs and meshes are destroyed.
	 */
	class FDeformableSolverTestScene
	{
	public:
		explicit FDeformableSolverTestScene(TArray<TSharedPtr<const FManagedArrayCollection>>&& InSolverCollections = { MakeSolverPropertyCollection() })
			: SolverCollections(MoveTemp(InSolverCollections))
			, SolverConfig(MakeUnique<Chaos::FDeformableSimulationConfig>(SolverCollections))
			, Solver(MakeUnique<Chaos::Softs::FUnifiedDeformableSolver>(SolverConfig.Get()))
		{
		}

		~FDeformableSolverTestScene()
		{
			Solver->RemoveDeformables();
			Solver.Reset();
			Cloths.Reset();
			ClothConfigs.Reset();
			Meshes.Reset();
		}

		FDeformableSolverTestScene(const FDeformableSolverTestScene&) = delete;
		FDeformableSolverTestScene& operator=(const FDeformableSolverTestScene&) = delete;

		Chaos::Softs::FUnifiedDeformableSolver& GetSolver() { return *Solver; }
		Chaos::FDeformableSimulationConfig& GetSolverConfig() { return *SolverConfig; }

		Chaos::Softs::FUnifiedDeformableSolver::FPhysicsThreadAccess PhysicsThreadAccess()
		{
			return Chaos::Softs::FUnifiedDeformableSolver::FPhysicsThreadAccess(Solver.Get(), Chaos::Softs::FPhysicsThreadAccessor());
		}

		Chaos::Softs::FUnifiedDeformableSolver::FGameThreadAccess GameThreadAccess()
		{
			return Chaos::Softs::FUnifiedDeformableSolver::FGameThreadAccess(Solver.Get(), Chaos::Softs::FGameThreadAccessor());
		}

		Chaos::Softs::FDeformableEvolution& GetEvolution()
		{
			return *PhysicsThreadAccess().GetEvolution();
		}

		int32 GetFrame() { return GameThreadAccess().GetFrame(); }

		/** Create a cloth deformable over a fake mesh, one property collection per mesh LOD, and add it to the solver. */
		Chaos::FDeformableSimulationCloth* AddCloth(
			TArray<FFakeMeshLOD>&& MeshLODs,
			const TArray<TSharedPtr<FManagedArrayCollection>>& ClothCollections,
			uint32 GroupId = 0,
			bool bAddToSolver = true)
		{
			FFakeSimulationMesh* const Mesh = Meshes.Add_GetRef(MakeUnique<FFakeSimulationMesh>(MoveTemp(MeshLODs))).Get();
			TArray<TSharedPtr<const FManagedArrayCollection>> ConstCollections;
			for (const TSharedPtr<FManagedArrayCollection>& Collection : ClothCollections)
			{
				ConstCollections.Add(Collection);
			}
			Chaos::FDeformableSimulationConfig* const Config = ClothConfigs.Add_GetRef(MakeUnique<Chaos::FDeformableSimulationConfig>(ConstCollections)).Get();
			Chaos::FDeformableSimulationCloth* const Cloth = Cloths.Add_GetRef(
				MakeUnique<Chaos::FDeformableSimulationCloth>(Config, Mesh, TArray<Chaos::FDeformableSimulationCollider*>(), GroupId)).Get();
			if (bAddToSolver)
			{
				Solver->AddDeformable(Cloth);
			}
			return Cloth;
		}

		/** Single LOD cloth helper. */
		Chaos::FDeformableSimulationCloth* AddCloth(FFakeMeshLOD&& MeshLOD, const TSharedPtr<FManagedArrayCollection>& ClothCollection, uint32 GroupId = 0)
		{
			TArray<FFakeMeshLOD> MeshLODs;
			MeshLODs.Add(MoveTemp(MeshLOD));
			return AddCloth(MoveTemp(MeshLODs), { ClothCollection }, GroupId);
		}

		FFakeSimulationMesh& GetMesh(const Chaos::FDeformableSimulationBase* Deformable)
		{
			return *static_cast<FFakeSimulationMesh*>(Deformable->GetMesh());
		}

		/** Re-read the cloth config collections, e.g. after a test changed a property value. */
		void RefreshClothConfig(int32 ClothIndex, const TArray<TSharedPtr<FManagedArrayCollection>>& ClothCollections)
		{
			TArray<TSharedPtr<const FManagedArrayCollection>> ConstCollections;
			for (const TSharedPtr<FManagedArrayCollection>& Collection : ClothCollections)
			{
				ConstCollections.Add(Collection);
			}
			ClothConfigs[ClothIndex]->Initialize(ConstCollections, /*bForceDirty =*/ false);
		}

		void Simulate(int32 NumFrames = 1, float DeltaTime = SolverTestDeltaTime)
		{
			for (int32 Frame = 0; Frame < NumFrames; ++Frame)
			{
				PhysicsThreadAccess().Simulate(DeltaTime);
			}
		}

		void Update(float DeltaTime = SolverTestDeltaTime)
		{
			PhysicsThreadAccess().Update(DeltaTime);
		}

	private:
		TArray<TSharedPtr<const FManagedArrayCollection>> SolverCollections;
		TUniquePtr<Chaos::FDeformableSimulationConfig> SolverConfig;
		TUniquePtr<Chaos::Softs::FUnifiedDeformableSolver> Solver;
		TArray<TUniquePtr<FFakeSimulationMesh>> Meshes;
		TArray<TUniquePtr<Chaos::FDeformableSimulationConfig>> ClothConfigs;
		TArray<TUniquePtr<Chaos::FDeformableSimulationCloth>> Cloths;
	};

	// The deformable types' private LOD-qualified overrides hide these base class overloads
	inline int32 GetCurrentParticleRangeId(const Chaos::FDeformableSimulationBase& Deformable)
	{
		return Deformable.GetParticleRangeId();
	}

	inline int32 GetCurrentNumParticles(const Chaos::FDeformableSimulationBase& Deformable)
	{
		return Deformable.GetNumParticles();
	}

	inline TArray<Chaos::Softs::FSolverVec3> CopyPositions(TConstArrayView<Chaos::Softs::FSolverVec3> Positions)
	{
		return TArray<Chaos::Softs::FSolverVec3>(Positions);
	}

	inline bool AreAllFinite(TConstArrayView<Chaos::Softs::FSolverVec3> Positions)
	{
		for (const Chaos::Softs::FSolverVec3& Position : Positions)
		{
			if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y) || !FMath::IsFinite(Position.Z))
			{
				return false;
			}
		}
		return true;
	}

	inline Chaos::Softs::FSolverReal GetMaxDistanceBetween(TConstArrayView<Chaos::Softs::FSolverVec3> A, TConstArrayView<Chaos::Softs::FSolverVec3> B)
	{
		check(A.Num() == B.Num());
		Chaos::Softs::FSolverReal MaxDistance = 0.f;
		for (int32 Index = 0; Index < A.Num(); ++Index)
		{
			MaxDistance = FMath::Max(MaxDistance, (A[Index] - B[Index]).Size());
		}
		return MaxDistance;
	}

	inline Chaos::Softs::FSolverVec3 GetAveragePosition(TConstArrayView<Chaos::Softs::FSolverVec3> Positions)
	{
		Chaos::Softs::FSolverVec3 Sum(0.f);
		for (const Chaos::Softs::FSolverVec3& Position : Positions)
		{
			Sum += Position;
		}
		return Positions.Num() ? Sum / (Chaos::Softs::FSolverReal)Positions.Num() : Sum;
	}
}
