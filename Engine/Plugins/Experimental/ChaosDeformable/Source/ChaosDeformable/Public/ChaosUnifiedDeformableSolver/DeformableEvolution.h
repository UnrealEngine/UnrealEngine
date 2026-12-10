// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Core.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Chaos/PBDSoftsSolverParticles.h"
#include "Chaos/PerParticleDampVelocity.h"
#include "Chaos/SoftsSolverParticlesRange.h"
#include "Chaos/SoftsSolverCollisionParticles.h"
#include "Chaos/SoftsSolverCollisionParticlesRange.h"
#include "Chaos/VelocityField.h"
#include "Misc/EnumClassFlags.h"

enum struct EChaosSoftsLocalDampingSpace : uint8;

namespace Chaos::Softs
{

// Cross-cutting evolution-mode defaults read from FCollectionPropertyConstFacade. Lives here (not on FGaussSeidelMainConstraints) because these flags affect both PBD and GS dispatch paths.
namespace DeformableEvolutionDefault
{
	constexpr bool bDoQuasistatics = false;
	constexpr bool bUseGaussSeidelConstraints = false;
}

enum struct ESolverMode : uint8
{
	None = 0,
	PBD = 1 << 0
};
ENUM_CLASS_FLAGS(ESolverMode);

/**
 * Per Group context with information about the current solver configuration.
 */
struct FDeformableEvolutionGroupContext
{
	ESolverMode SolverMode = ESolverMode::None;
	FSolverReal Dt = (FSolverReal)0.;

	int32 NumPBDIterations = 0;
	int32 CurrentPBDIteration = INDEX_NONE;

	void Reset()
	{
		SolverMode = ESolverMode::None;
		Dt = (FSolverReal)0.;

		NumPBDIterations = 0;
		CurrentPBDIteration = INDEX_NONE;
	}

	void Init(ESolverMode InSolverMode, FSolverReal InDt, int32 InNumPBDIterations)
	{
		SolverMode = InSolverMode;
		Dt = InDt;
		NumPBDIterations = InNumPBDIterations;
		CurrentPBDIteration = INDEX_NONE;
	}
};

/**
 * Solver can contain multiple "Groups". Groups do not interact with each other. 
 * They may be in different spaces. They may be solved in parallel, completely independently of each other. 
 * The only reason why they're in the same evolution is because they share the same solver
 * settings and step together in time. 
 * 
 * A Group can contain multiple "SoftBodies". SoftBodies can interact but have different 
 * constraint rules/forces.
 */
class FDeformableEvolution
{
public:

	CHAOSDEFORMABLE_API FDeformableEvolution(const FCollectionPropertyConstFacade& Properties);
	~FDeformableEvolution() = default;

	/** Reset/empty everything.*/
	CHAOSDEFORMABLE_API void Reset();

	/** Move forward in time */
	CHAOSDEFORMABLE_API void AdvanceOneTimeStep(const FSolverReal Dt, const FSolverReal TimeDependentIterationMultiplier);

	// Per-substep interpolation fraction set by the solver before each AdvanceOneTimeStep for per-substep init rules to blend per-frame inputs.
	void SetCurrentInterpolationAlpha(FSolverReal InAlpha) { CurrentInterpolationAlpha = InAlpha; }
	FSolverReal GetCurrentInterpolationAlpha() const { return CurrentInterpolationAlpha; }

	/** Add custom collection arrays */
	void AddGroupArray(TArrayCollectionArrayBase* Array) { Groups.AddArray(Array); }
	void AddCollisionParticleArray(TArrayCollectionArrayBase* Array) { CollisionParticles.AddArray(Array); }

	/** Every group id, including groups without active soft bodies: their colliders still need the per-step kinematic and pre-simulation updates. */
	CHAOSDEFORMABLE_API TArray<uint32> GetAllGroupsArray() const;
	CHAOSDEFORMABLE_API int32 NumActiveParticles() const;

	const FDeformableEvolutionGroupContext& GetGroupContext(uint32 GroupId) const
	{
		return Groups.SolverContexts[GroupId];
	}

	// Convenience method to get by SoftBodyId
	const FDeformableEvolutionGroupContext& GetGroupContextForSoftBody(int32 SoftBodyId) const
	{
		return Groups.SolverContexts[SoftBodies[SoftBodyId].GroupId];
	}

	/** 
	 * Add a SoftBody to a Group. Adding and removing soft bodies is not threadsafe.
	 * 
	 * @return SoftBodyId
	 */
	[[nodiscard]] CHAOSDEFORMABLE_API int32 AddSoftBody(uint32 GroupId, int32 NumParticles, bool bEnable);
	// TODO: add garbage collection. Currently soft bodies and their particles are recycled only if another softbody with the exact same number of particles is requested. 
	// This is the common use case with cloth collision ranges, but we will likely need something more sophisticated.
	// (Or we could have each SoftBody own its own SolverParticles--we don't take advantage of a single Particle list anywhere)
	CHAOSDEFORMABLE_API void RemoveSoftBody(int32 SoftBodyId);
	int32 GetNumSoftBody() const { return SoftBodies.Num(); }
	int32 GetSoftBodyParticleNum(int32 SoftBodyId) const { return SoftBodies[SoftBodyId].Particles.Size(); }
	int32 GetSoftBodyGroupId(int32 SoftBodyId) const { return SoftBodies[SoftBodyId].GroupId; }
	CHAOSDEFORMABLE_API void SetSoftBodyProperties(int32 SoftBodyId, const FCollectionPropertyConstFacade& PropertyCollection,
		const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
		const FSolverVec3& ReferenceSpaceLocation,
		const FSolverVec3& ReferenceSpaceVelocity,
		const FSolverVec3& ReferenceSpaceAngularVelocity,
		const FSolverReal DefaultDampingCoefficient
	);

	// Thread safe: only the soft body's own status changes, the group active lists are rebuilt by UpdateActiveSoftBodies
	CHAOSDEFORMABLE_API void ActivateSoftBody(int32 SoftBodyId, bool bActivate);
	// Rebuild the group active lists after activations; call serially, before reading GetGroupActiveSoftBodies
	void UpdateActiveSoftBodies();
	bool IsSoftBodyActive(int32 SoftBodyId) const { return SoftBodies[SoftBodyId].Status == FSoftBodyCollection::EStatus::Active; }
	FSolverParticlesRange GetSoftBodyParticlesRange(int32 SoftBodyId) { return TParticlesRange(&SoftBodies[SoftBodyId].Particles, 0, SoftBodies[SoftBodyId].Particles.Size(), SoftBodyId); }
	const FSolverParticlesRange GetSoftBodyParticlesRange(int32 SoftBodyId) const { return TParticlesRange(const_cast<FSolverParticles*>(&SoftBodies[SoftBodyId].Particles), 0, SoftBodies[SoftBodyId].Particles.Size(), SoftBodyId); }
	TArrayCollectionArray<FSolverVec3>& GetSoftBodyNormals(int32 SoftBodyId) { return SoftBodies[SoftBodyId].Normals; }
	TArrayCollectionArray<FSolverVec3>& GetSoftBodyOldAnimationPositions(int32 SoftBodyId) { return SoftBodies[SoftBodyId].OldAnimationPositions; }
	TArrayCollectionArray<FSolverVec3>& GetSoftBodyAnimationPositions(int32 SoftBodyId) { return SoftBodies[SoftBodyId].AnimationPositions; }
	TArrayCollectionArray<FSolverVec3>& GetSoftBodyInterpolatedAnimationPositions(int32 SoftBodyId) { return SoftBodies[SoftBodyId].InterpolatedAnimationPositions; }
	TArrayCollectionArray<FSolverVec3>& GetSoftBodyOldAnimationNormals(int32 SoftBodyId) { return SoftBodies[SoftBodyId].OldAnimationNormals; }
	TArrayCollectionArray<FSolverVec3>& GetSoftBodyAnimationNormals(int32 SoftBodyId) { return SoftBodies[SoftBodyId].AnimationNormals; }
	TArrayCollectionArray<FSolverVec3>& GetSoftBodyInterpolatedAnimationNormals(int32 SoftBodyId) { return SoftBodies[SoftBodyId].InterpolatedAnimationNormals; }
	TArrayCollectionArray<FSolverVec3>& GetSoftBodyAnimationVelocities(int32 SoftBodyId) { return SoftBodies[SoftBodyId].AnimationVelocities; }
	void SwapSoftBodyAnimationData();
	const TArray<int32>& GetGroupSoftBodies(uint32 GroupId) const { return Groups.SoftBodies[GroupId]; }
	const TSet<int32>& GetGroupActiveSoftBodies(uint32 GroupId) const { return Groups.ActiveSoftBodies[GroupId]; }
	
	/**
	 * Add Collision particle range to a group. Adding and removing collision particle ranges is not threadsafe.
	 * 
	 * @return Particle range offset (unique id for this range)
	 */
	[[nodiscard]] CHAOSDEFORMABLE_API int32 AddCollisionParticleRange(uint32 GroupId, int32 NumParticles, bool bEnable);
	CHAOSDEFORMABLE_API void RemoveCollisionParticleRange(int32 CollisionRangeId);
	// Remove all of a group's collision particle ranges, return their ids
	TArray<int32> RemoveGroupCollisionParticleRanges(uint32 GroupId);
	// Activating/deactivating Collision Particle ranges in different groups is threadsafe. Activations within a group is not threadsafe.
	CHAOSDEFORMABLE_API void ActivateCollisionParticleRange(int32 CollisionRangeId, bool bEnable);
	const TSet<int32>& GetGroupActiveCollisionParticleRanges(uint32 GroupId) const { return Groups.ActiveCollisionParticleRanges[GroupId]; }
	CHAOSDEFORMABLE_API TArray<FSolverCollisionParticlesRange> GetActiveCollisionParticles(uint32 GroupId) const;

	bool IsValidCollisionParticleRange(int32 CollisionRangeId) const { return CollisionRanges.ParticleRanges.IsValidIndex(CollisionRangeId); }
	bool IsCollisionParticleRangeActive(int32 CollisionRangeId) const { return CollisionRanges.ParticleRanges.IsValidIndex(CollisionRangeId) && CollisionRanges.Status[CollisionRangeId] == FCollisionBodyRanges::EStatus::Active; }
	FSolverCollisionParticlesRange& GetCollisionParticleRange(int32 CollisionRangeId) { return CollisionRanges.ParticleRanges[CollisionRangeId]; }
	const FSolverCollisionParticlesRange& GetCollisionParticleRange(int32 CollisionRangeId) const { return CollisionRanges.ParticleRanges[CollisionRangeId]; }
	
	/** Global Rules*/
	typedef TFunction<void(int32 SoftBodyId, const FSolverReal Dt, const FSolverReal Time)> KinematicUpdateFunc;
	typedef TFunction<void(FSolverCollisionParticlesRange&, const FSolverReal Dt, const FSolverReal Time)> CollisionKinematicUpdateFunc;
	void SetKinematicUpdateFunction(KinematicUpdateFunc Func) { KinematicUpdate = Func; }
	void SetCollisionKinematicUpdateFunction(CollisionKinematicUpdateFunc Func) { CollisionKinematicUpdate = Func; }

	/** Soft Body Rules. */
	typedef TFunction<void(const FSolverParticlesRange&, const FSolverReal Dt, const ESolverMode)> ParallelInitFunc;
	typedef TFunction<void(FSolverParticlesRange&, const FSolverReal Dt, const ESolverMode)> ConstraintRuleFunc;
	typedef TFunction<void(FSolverParticlesRange&, const FSolverReal Dt)> PBDConstraintRuleFunc;
	typedef TFunction<void(FSolverParticlesRange&, const FSolverReal Dt, const TArray<FSolverCollisionParticlesRange>&)> PBDCollisionConstraintRuleFunc;
	typedef TFunction<void(FSolverParticlesRange&, FSolverParticlesRange&, const FSolverReal Dt)> PBDCrossAssetConstraintRuleFunc;
	typedef TFunction<void(const TArray<FSolverParticlesRange>&, const FSolverReal Dt)> CrossAssetInitFunc;
	typedef TFunction<bool(const TArray<FSolverParticlesRange>&, const TArray<FSolverAABB3>& SoftBodyBounds, TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds,
		TArray<TArrayView<bool>>& IsParticleInContact, float InParticleConservativeBoundRatio)> OffsetGeometricContactCollisionDetectionInitFunc;
	/* Rule registration: rules append in call order within their category, and AddSoftBody resets all rule arrays for the acquired soft body. */

	// Presubstep init methods (always run at beginning of substep)
	void AddPreSubstepParallelInit(int32 SoftBodyId, ParallelInitFunc&& Rule)
	{
		SoftBodies[SoftBodyId].PreSubstepParallelInits.Add(MoveTemp(Rule));
	}
	// PBD Rules that apply external forces (only run if doing PBD)
	void AddPBDExternalForceRule(int32 SoftBodyId, PBDConstraintRuleFunc&& Rule)
	{
		SoftBodies[SoftBodyId].PBDExternalForceRules.Add(MoveTemp(Rule));
	}
	// Post initial guess init methods (always run after kinematic and initial guess update, before any solving.)
	void AddPostInitialGuessParallelInit(int32 SoftBodyId, ParallelInitFunc&& Rule)
	{
		SoftBodies[SoftBodyId].PostInitialGuessParallelInits.Add(MoveTemp(Rule));
	}
	// Rules that run once per substep after all initial guess and initialization is done.
	void AddPreSubstepConstraintRule(int32 SoftBodyId, ConstraintRuleFunc&& Rule)
	{
		SoftBodies[SoftBodyId].PreSubstepConstraintRules.Add(MoveTemp(Rule));
	}
	// Normal per-iteration PBD rules (only run if doing PBD)
	void AddPerIterationPBDConstraintRule(int32 SoftBodyId, PBDConstraintRuleFunc&& Rule)
	{
		SoftBodies[SoftBodyId].PerIterationPBDConstraintRules.Add(MoveTemp(Rule));
	}
	// Collision per-iteration PBD rules (only run if doing PBD)
	void AddPerIterationCollisionPBDConstraintRule(int32 SoftBodyId, PBDCollisionConstraintRuleFunc&& Rule)
	{
		SoftBodies[SoftBodyId].PerIterationCollisionPBDConstraintRules.Add(MoveTemp(Rule));
	}
	// Normal per-iteration PBD rules that run after collisions (only run if doing PBD)
	void AddPerIterationPostCollisionsPBDConstraintRule(int32 SoftBodyId, PBDConstraintRuleFunc&& Rule)
	{
		SoftBodies[SoftBodyId].PerIterationPostCollisionsPBDConstraintRules.Add(MoveTemp(Rule));
	}
	// Post substep rules (always run at end of substep)
	void AddPostSubstepConstraintRule(int32 SoftBodyId, ConstraintRuleFunc&& Rule)
	{
		SoftBodies[SoftBodyId].PostSubstepConstraintRules.Add(MoveTemp(Rule));
	}
	// Normal per-iteration PBD cross asset rules (only run if doing PBD)
	void AddPerIterationPBDCrossAssetConstraintRule(int32 SourceSoftBodyId, int32 TargetSoftBodyId, PBDCrossAssetConstraintRuleFunc&& Rule)
	{
		PerIterationPBDCrossAssetConstraintRules.FindOrAdd(TPair<int32, int32>(SourceSoftBodyId, TargetSoftBodyId)).Add(MoveTemp(Rule));
	}
	// Normal per-iteration PBD cross asset dynamic rules (only run if doing PBD)
	void AddPerIterationPBDCrossAssetDynamicConstraintRule(int32 SourceSoftBodyId, int32 TargetSoftBodyId, PBDCrossAssetConstraintRuleFunc&& Rule)
	{
		PerIterationPBDCrossAssetDynamicConstraintRules.FindOrAdd(TPair<int32, int32>(SourceSoftBodyId, TargetSoftBodyId)).Add(MoveTemp(Rule));
	}
	void ClearPerIterationPBDCrossAssetDynamicConstraintRules()
	{
		PerIterationPBDCrossAssetDynamicConstraintRules.Empty();
	}
	// Drop every cross asset rule and init, static and dynamic, e.g. before rebuilding them for new soft body ids
	void ClearCrossAssetRules();
	// Forces the offset geometric contact detection to re-run, e.g. after a LOD switch invalidates the contact set
	void RequireCollisionDetection()
	{
		bRequiresCollisionDetection = true;
	}
	// Post initial guess cross asset init methods
	void AddPostInitialGuessCrossAssetInit(CrossAssetInitFunc&& Rule)
	{
		PostInitialGuessCrossAssetInits.Add(MoveTemp(Rule));
	}
	// Offset Geometric Contact collision detection init methods
	void AddOffsetGeometricContactCollisionDetectionInit(OffsetGeometricContactCollisionDetectionInitFunc&& Rule)
	{
		OffsetGeometricContactCollisionDetectionInits.Add(MoveTemp(Rule));
	}

	/** Solver settings */
	FSolverReal GetTime() const { return Time; }
	int32 GetIterations() const { return NumIterations; }
	int32 GetMaxIterations() const { return MaxNumIterations; }
	int32 GetNumUsedIterations() const { return NumUsedIterations; }
	bool GetDisableTimeDependentNumIterations() const { return bDisableTimeDependentNumIterations; }
	bool GetDoQuasistatics() const { return bDoQuasistatics; }
	void SetDisableTimeDependentNumIterations(bool bDisable) { bDisableTimeDependentNumIterations = bDisable; }
	// Iteration counts are per LOD, the solver mode keys (quasistatics, Gauss-Seidel, SOR, frequency) are LOD invariant
	CHAOSDEFORMABLE_API void SetSolverProperties(const FCollectionPropertyConstFacade& LODProperties, const FCollectionPropertyConstFacade& LODInvariantProperties);

private:

	// SoftBody SOA
	struct FSoftBodyCollection
	{
		static const FName ParticlesAttribute;
		static const FName ParticlesGroup;

		enum struct EStatus : uint8
		{
			Invalid = 0,
			Active = 1,
			Inactive = 2,
			Free = 3 // Available for recycling
		};

		// Per-Particle data
		FSolverParticles Particles;
		TArrayCollectionArray<FSolverReal> ParticleDampings;
		TArrayCollectionArray<FSolverVec3> Normals;
		TArrayCollectionArray<FSolverVec3> OldAnimationPositions;
		TArrayCollectionArray<FSolverVec3> AnimationPositions;
		TArrayCollectionArray<FSolverVec3> InterpolatedAnimationPositions;
		TArrayCollectionArray<FSolverVec3> OldAnimationNormals;
		TArrayCollectionArray<FSolverVec3> AnimationNormals;
		TArrayCollectionArray<FSolverVec3> InterpolatedAnimationNormals;
		TArrayCollectionArray<FSolverVec3> AnimationVelocities;

		//Offset Geometric Contact
		TArrayCollectionArray<bool> IsParticleInContact;
		TArrayCollectionArray<FSolverReal> ParticleConservativeBounds;
		TArrayCollectionArray<FSolverVec3> PreviousPositions;

		FSolverAABB3 Bounds;

		EStatus Status;
		uint32 GroupId;
		FSolverReal GlobalDampings;
		FPerParticleDampVelocity LocalDamping;
		bool UsePerParticleDamping;

		TArray<ParallelInitFunc> PreSubstepParallelInits;
		TArray<PBDConstraintRuleFunc> PBDExternalForceRules;
		TArray<ParallelInitFunc> PostInitialGuessParallelInits;
		TArray<ConstraintRuleFunc> PreSubstepConstraintRules;
		TArray<PBDConstraintRuleFunc> PerIterationPBDConstraintRules;
		TArray<PBDCollisionConstraintRuleFunc> PerIterationCollisionPBDConstraintRules;
		TArray<PBDConstraintRuleFunc> PerIterationPostCollisionsPBDConstraintRules;
		TArray<ConstraintRuleFunc> PostSubstepConstraintRules;
		FSoftBodyCollection()
		{
			Particles.AddArray(&ParticleDampings);
			Particles.AddArray(&Normals);
			Particles.AddArray(&OldAnimationPositions);
			Particles.AddArray(&AnimationPositions);
			Particles.AddArray(&InterpolatedAnimationPositions);
			Particles.AddArray(&OldAnimationNormals);
			Particles.AddArray(&AnimationNormals);
			Particles.AddArray(&InterpolatedAnimationNormals);
			Particles.AddArray(&AnimationVelocities);
			Particles.AddArray(&IsParticleInContact);
			Particles.AddArray(&ParticleConservativeBounds);
			Particles.AddArray(&PreviousPositions);
		}

		void SwapAnimationData()
		{
			Swap(OldAnimationPositions, AnimationPositions);
			Swap(OldAnimationNormals, AnimationNormals);
		}

		void UpdateBounds()
		{
			//For collision broad phase test
			Bounds = FSolverAABB3::EmptyAABB();
			for (int32 ParticleIndex = 0; ParticleIndex < (int32)Particles.Size(); ++ParticleIndex)
			{
				Bounds.GrowToInclude(Particles.P(ParticleIndex));
			}
		}

		void UpdatePreviousPositionsAndResetContact()
		{
			for (int32 ParticleIndex = 0; ParticleIndex < (int32)Particles.Size(); ++ParticleIndex)
			{
				PreviousPositions[ParticleIndex] = Particles.P(ParticleIndex);
				IsParticleInContact[ParticleIndex] = false;
			}
		}

		int32 ClampParticlePositions()
		{
			int32 NumClamped = 0;
			for (int32 ParticleIndex = 0; ParticleIndex < (int32)Particles.Size(); ++ParticleIndex)
			{
				if (IsParticleInContact[ParticleIndex] && Particles.InvM(ParticleIndex) != (FSolverReal)0.f)
				{
					FSolverVec3 Direction = Particles.P(ParticleIndex) - PreviousPositions[ParticleIndex];
					FSolverReal DxSize = Direction.SafeNormalize();
					const FSolverReal& Bound = ParticleConservativeBounds[ParticleIndex];
					if (DxSize > Bound)
					{
						Particles.P(ParticleIndex) = PreviousPositions[ParticleIndex] + Direction * Bound;
						check(Particles.P(ParticleIndex).SizeSquared() < UE_BIG_NUMBER);
						++NumClamped;
					}
				}
			}
			return NumClamped;
		}
		// GetX, GetP...
	};

	// CollisionBodyRange SOA
	struct FCollisionBodyRanges : public TArrayCollection
	{
		FCollisionBodyRanges()
		{
			TArrayCollection::AddArray(&Status);
			TArrayCollection::AddArray(&GroupId);
			TArrayCollection::AddArray(&ParticleRanges);
		}

		void Reset()
		{
			ResizeHelper(0);
		}

		[[nodiscard]] int32 AddRange()
		{
			const int32 Offset = Size();
			AddElementsHelper(1);
			return Offset;
		}

		enum struct EStatus : uint8
		{
			Invalid = 0,
			Active = 1,
			Inactive = 2,
			Free = 3 // Available for recycling
		};
		TArrayCollectionArray<EStatus> Status;
		TArrayCollectionArray<uint32> GroupId;
		TArrayCollectionArray<FSolverCollisionParticlesRange> ParticleRanges;
	};

	struct FGroups : public TArrayCollection
	{
		FGroups()
		{
			TArrayCollection::AddArray(&SoftBodies);
			TArrayCollection::AddArray(&ActiveSoftBodies);
			TArrayCollection::AddArray(&ActiveCollisionParticleRanges);
			TArrayCollection::AddArray(&SolverContexts);
		}
		
		void Reset()
		{
			ResizeHelper(0);
		}

		void AddGroupsToSize(uint32 DesiredSize)
		{
			if (ensure(DesiredSize >= Size()))
			{
				ResizeHelper((int32)DesiredSize);
			}
		}

		TArrayCollectionArray<TArray<int32>> SoftBodies;
		TArrayCollectionArray<TSet<int32>> ActiveSoftBodies;
		TArrayCollectionArray<TSet<int32>> ActiveCollisionParticleRanges;
		TArrayCollectionArray<FDeformableEvolutionGroupContext> SolverContexts;
	};

	void AdvanceOneTimeStepInternalProcessInitialGuess(const FSolverReal Dt, const int32 TimeDependentNumIterations, uint32 GroupId);
	void AdvanceOneTimeStepInternalPostInitialGuess(const FSolverReal Dt, const int32 TimeDependentNumIterations, const TArray<uint32>& ActiveGroupsArray,
		const TArray<FSolverParticlesRange>& SoftBodyParticlesRanges,
		TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds,
		TArray<TArrayView<bool>>& IsParticleInContact);
	void PostSubstepProcess(const FSolverReal Dt, const int32 TimeDependentNumIterations, uint32 GroupId);
	void GetSolverStatistics(const int32 TimeDependentNumIterations, int32 SoftBodyId, int32& OutNumPBDIterations, ESolverMode& OutSolverMode) const;
	void PostStepUpdate(const FSolverReal Dt, const int32 TimeDependentNumIterations, uint32 GroupId);

	void OffsetGeometricContactCollisionDetection(const TArray<FSolverParticlesRange>& SoftBodyParticlesRanges, TArray<TArrayView<float>>& ParticleConservativeBounds, 
		TArray<TArrayView<bool>>& IsParticleInContact, const TArray<uint32>& ActiveGroupsArray);
	void OffsetGeometricContactClampParticlePositions(const TArray<uint32>& ActiveGroupsArray, bool bUpdateRequiresCollisionDetection);

	// Solver data
	FSolverReal Time;
	FSolverReal CurrentInterpolationAlpha = (FSolverReal)1;
	int32 MaxNumIterations; // Used for time-dependent iteration counts
	int32 NumIterations; // PBD iterations
	int32 NumUsedIterations = 0; // Last actual time-dependent iteration count
	bool bDisableTimeDependentNumIterations = false;
	bool bDoQuasistatics = false;
	FSolverReal SolverFrequency;
	bool bUseGaussSeidelConstraints = false;
	bool bAccelerateSolverUsingSOR = true;
	FSolverReal OmegaSOR = (FSolverReal)1.6;

	// Per-Collision particle data
	FSolverCollisionParticles CollisionParticles;

	// Per-SoftBody data
	TArray<FSoftBodyCollection> SoftBodies;

	// SoftBody free-list
	TMap<int32, TArray<int32>> SoftBodyFreeList; // Key = NumParticles, Value = SoftBodyId(s)

	// Per-CollisionBodyRange data
	FCollisionBodyRanges CollisionRanges;

	// Collision Range free-list
	TMap<int32, TArray<int32>> CollisionRangeFreeList; // Key = NumParticles, Value = CollisionRangeId(s)

	// Per-Group data
	FGroups Groups;

	KinematicUpdateFunc KinematicUpdate;
	CollisionKinematicUpdateFunc CollisionKinematicUpdate;
	TMap<TPair<int32, int32>, TArray<PBDCrossAssetConstraintRuleFunc>> PerIterationPBDCrossAssetConstraintRules;
	TMap<TPair<int32, int32>, TArray<PBDCrossAssetConstraintRuleFunc>> PerIterationPBDCrossAssetDynamicConstraintRules;
	TArray<CrossAssetInitFunc> PostInitialGuessCrossAssetInits;
	TArray<OffsetGeometricContactCollisionDetectionInitFunc> OffsetGeometricContactCollisionDetectionInits;
	bool bRequiresCollisionDetection = true;
	bool bCollisionDetectionSuccess = true;
	const float UpdateCollisionThreshold = 0.01f;
	const int32 NumConstrainedParticles = 0;
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(DampingCoefficient, float);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(LocalDampingCoefficient, float);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(MaxNumIterations, int32);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(NumIterations, int32);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(DoQuasistatics, bool);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(SolverFrequency, float);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(UseGaussSeidelConstraints, bool);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(AccelerateSolverUsingSOR, bool);
	UE_CHAOS_DECLARE_INDEXLESS_PROPERTYCOLLECTION_NAME(OmegaSOR, float);
};
}