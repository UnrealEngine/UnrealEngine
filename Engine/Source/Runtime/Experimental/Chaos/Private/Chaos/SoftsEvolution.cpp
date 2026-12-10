// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Chaos/SoftsEvolution.h"
#include "Chaos/SoftsEvolutionLinearSystem.h"
#include "Chaos/PBDFlatWeightMap.h"

namespace Chaos::Softs {

namespace Private
{
namespace EvolutionSolverDefault
{
constexpr FSolverReal SolverFrequency = (FSolverReal)60.;
constexpr int32 NumIterations = 1;
constexpr int32 MinNumIterations = 1;
constexpr int32 MaxNumIterations = 10;
constexpr bool bEnableForceBasedSolver = false;
constexpr int32 NumNewtonIterations = 1;
constexpr bool bDoQuasistatics = false;
}
namespace EvolutionSoftBodyDefault
{
constexpr FSolverReal GlobalDamping = (FSolverReal)0.01;
constexpr FSolverReal LocalDamping = (FSolverReal)0.;
constexpr EChaosSoftsLocalDampingSpace LocalDampingSpace = EChaosSoftsLocalDampingSpace::CenterOfMass;
constexpr bool bUsePerParticleDamping = false;
}

static void EulerStepVelocity(FSolverParticlesRange& Particles, const FSolverReal Dt)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_EulerStepVelocity);
	// TODO: ISPC and/or ParallelFor
	FSolverVec3* const Velocity = Particles.GetV().GetData();
	const FSolverVec3* const Acceleration = Particles.GetAcceleration().GetData();
	const FSolverReal* const InvM = Particles.GetInvM().GetData();
	for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
	{
		if (InvM[Index] != (FSolverReal)0.f)
		{
			Velocity[Index] += Acceleration[Index] * Dt;
		}
	}
}

static void DampLocalVelocity(FSolverParticlesRange& Particles, const FPerParticleDampVelocity& DampVelocityRule)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_DampLocalVelocity);
	// TODO: ISPC and/or ParallelFor
	FSolverVec3* const Velocity = Particles.GetV().GetData();
	const FSolverVec3* const X = Particles.XArray().GetData();
	const FSolverReal* const InvM = Particles.GetInvM().GetData();
	for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
	{
		if (InvM[Index] != (FSolverReal)0.f)
		{
			DampVelocityRule.Apply(X[Index], Velocity[Index]);
		}
	}
}

static void CalculateGlobalDamping(const FSolverReal DampingScale, const FSolverReal SolverFrequency, const FSolverReal Dt, FSolverReal& OutDampingPowDt, FSolverReal& OutDampingIntegrated)
{
	const FSolverReal Damping = FMath::Clamp(DampingScale, (FSolverReal)0., (FSolverReal)1.);
	if (Damping > (FSolverReal)1. - (FSolverReal)UE_KINDA_SMALL_NUMBER)
	{
		OutDampingIntegrated = OutDampingPowDt = (FSolverReal)0.;
	}
	else if (Damping > (FSolverReal)UE_SMALL_NUMBER)
	{
		const FSolverReal LogValueByFrequency = FMath::Loge((FSolverReal)1. - Damping) * SolverFrequency;

		OutDampingPowDt = FMath::Exp(LogValueByFrequency * Dt);  // DampingPowDt = FMath::Pow(OneMinusDamping, Dt * SolverFrequency);
		OutDampingIntegrated = (OutDampingPowDt - (FSolverReal)1.) / LogValueByFrequency;
	}
	else
	{
		OutDampingPowDt = (FSolverReal)1.;
		OutDampingIntegrated = Dt;
	}
}

static void EulerStepPositionWithGlobalDamping(FSolverParticlesRange& Particles, const FSolverReal DampingScale, const FSolverReal SolverFrequency, const FSolverReal Dt)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_EulerStepPositionWithGlobalDamping);
	FSolverReal DampingPowDt;
	FSolverReal DampingIntegrated;
	CalculateGlobalDamping(DampingScale, SolverFrequency, Dt, DampingPowDt, DampingIntegrated);
	const FSolverVec3* const X = Particles.XArray().GetData();
	FSolverVec3* const Velocity = Particles.GetV().GetData();
	FPAndInvM* const PAndInvM = Particles.GetPAndInvM().GetData();
	for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
	{
		if (PAndInvM[Index].InvM != (FSolverReal)0.)
		{
			PAndInvM[Index].P = X[Index] + Velocity[Index] * DampingIntegrated;
			Velocity[Index] *= DampingPowDt;
		}
	}
}

static void EulerStepPositionWithGlobalDampingArray(FSolverParticlesRange& Particles, const TArrayCollectionArray<FSolverReal>& ParticleDampings, const FSolverReal SolverFrequency, const FSolverReal Dt)
{
	const FSolverVec3* const X = Particles.XArray().GetData();
	FSolverVec3* const Velocity = Particles.GetV().GetData();
	FPAndInvM* const PAndInvM = Particles.GetPAndInvM().GetData();
	const FSolverReal* const DampingScale = Particles.GetConstArrayView(ParticleDampings).GetData();
	for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
	{
		if (PAndInvM[Index].InvM != (FSolverReal)0.)
		{
			FSolverReal DampingPowDt;
			FSolverReal DampingIntegrated;
			CalculateGlobalDamping(DampingScale[Index], SolverFrequency, Dt, DampingPowDt, DampingIntegrated);
			PAndInvM[Index].P = X[Index] + Velocity[Index] * DampingIntegrated;
			Velocity[Index] *= DampingPowDt;
		}
	}
}

static void QuasistaticUpdate(FSolverParticlesRange& Particles)
{
	const FSolverVec3* const X = Particles.XArray().GetData();
	FPAndInvM* const PAndInvM = Particles.GetPAndInvM().GetData();
	for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
	{
		if (PAndInvM[Index].InvM != (FSolverReal)0.)
		{
			PAndInvM[Index].P = X[Index];
		}
	}
}

template<bool bUpdateX>
static void PostStepUpdate(FSolverParticlesRange& Particles, const FSolverReal Dt)
{
	const FPAndInvM* const PAndInvM = Particles.GetPAndInvM().GetData();
	FSolverVec3* const X = Particles.XArray().GetData();
	FSolverVec3* const V = Particles.GetV().GetData();
	FSolverVec3* const VPrev = Particles.GetVPrev().GetData();
	for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
	{
		VPrev[Index] = V[Index];
		V[Index] = (PAndInvM[Index].P - X[Index]) / Dt;
		if constexpr (bUpdateX)
		{
			X[Index] = PAndInvM[Index].P;
		}
	}
}

static void CopyVtoVPrev(FSolverParticlesRange& Particles)
{
	const FSolverVec3* const V = Particles.GetV().GetData();
	FSolverVec3* const VPrev = Particles.GetVPrev().GetData();
	for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
	{
		VPrev[Index] = V[Index];
	}
}

static void CopyPToX(FSolverParticlesRange& Particles)
{
	const FPAndInvM* const PAndInvM = Particles.GetPAndInvM().GetData();
	FSolverVec3* const X = Particles.XArray().GetData();
	for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
	{
		X[Index] = PAndInvM[Index].P;
	}
}

template<typename RuleType>
static void RemoveCrossSoftBodyRulesReferencing(TArray<RuleType>& Rules, const int32 SoftBodyId)
{
	Rules.RemoveAll([SoftBodyId](const RuleType& Rule)
		{
			return Rule.SourceSoftBodyId == SoftBodyId || Rule.TargetSoftBodyId == SoftBodyId;
		});
}
}

FEvolution::FEvolution(const FCollectionPropertyConstFacade& Properties)
	: Time((FSolverReal)0.f)
{
	SetSolverProperties(Properties);
	Particles.AddArray(&ParticleDampings);
}

void FEvolution::Reset(bool bResetGlobalRules)
{
	CollisionParticles.Resize(0);
	Particles.Resize(0);

	SoftBodies.Reset();
	CollisionRanges.Reset();

	Groups.Reset();

	ResetCrossSoftBodyRules();

	if (bResetGlobalRules)
	{
		KinematicUpdate.Reset();
		CollisionKinematicUpdate.Reset();
	}
}

TArray<uint32> FEvolution::GetActiveGroupsArray() const
{
	TArray<uint32> ActiveGroups;
	ActiveGroups.Reserve(Groups.Size());
	for (uint32 GroupId = 0; GroupId < Groups.Size(); ++GroupId)
	{
		if (!Groups.ActiveSoftBodies.IsEmpty())
		{
			ActiveGroups.Add(GroupId);
		}
	}
	return ActiveGroups;
}

int32 FEvolution::NumActiveParticles() const
{
	int32 Result = 0;
	for (const uint32 GroupId : GetActiveGroupsArray())
	{
		for (const int32 SoftBodyId : GetGroupActiveSoftBodies(GroupId))
		{
			Result += GetSoftBodyParticleNum(SoftBodyId);
		}
	}
	return Result;
}

int32 FEvolution::AddSoftBody(uint32 GroupId, int32 NumParticles, bool bEnable)
{
	if (GroupId >= Groups.Size())
	{
		Groups.AddGroupsToSize(GroupId + 1);
	}

	int32 SoftBodyId = INDEX_NONE;
	TArray<int32>* const FreeList = SoftBodyFreeList.Find(NumParticles);
	if (FreeList && FreeList->Num())
	{
		SoftBodyId = FreeList->Pop();
		check(SoftBodies.Status[SoftBodyId] == FSoftBodies::EStatus::Free);
	}
	else
	{
		SoftBodyId = SoftBodies.AddSoftBody();
		SoftBodies.ParticleRanges[SoftBodyId] = FSolverParticlesRange::AddParticleRange(Particles, NumParticles, SoftBodyId);
	}

	Groups.SoftBodies[GroupId].Emplace(SoftBodyId);

	// Set properties
	SoftBodies.Status[SoftBodyId] = FSoftBodies::EStatus::Inactive;
	SoftBodies.GroupId[SoftBodyId] = GroupId;
	SoftBodies.GlobalDampings[SoftBodyId] = Private::EvolutionSoftBodyDefault::GlobalDamping;
	SoftBodies.LocalDamping[SoftBodyId] = FPerParticleDampVelocity(Private::EvolutionSoftBodyDefault::LocalDamping);
	SoftBodies.UsePerParticleDamping[SoftBodyId] = Private::EvolutionSoftBodyDefault::bUsePerParticleDamping;
	SoftBodies.PreSubstepParallelInits[SoftBodyId].Reset();
	SoftBodies.PBDExternalForceRules[SoftBodyId].Reset();
	SoftBodies.PostInitialGuessParallelInits[SoftBodyId].Reset();
	SoftBodies.PreSubstepConstraintRules[SoftBodyId].Reset();
	SoftBodies.PerIterationPBDConstraintRules[SoftBodyId].Reset();
	SoftBodies.PerIterationCollisionPBDConstraintRules[SoftBodyId].Reset();
	SoftBodies.PerIterationPostCollisionsPBDConstraintRules[SoftBodyId].Reset();
	SoftBodies.UpdateLinearSystemRules[SoftBodyId].Reset();
	SoftBodies.UpdateLinearSystemCollisionsRules[SoftBodyId].Reset();
	SoftBodies.PostSubstepConstraintRules[SoftBodyId].Reset();
	ActivateSoftBody(SoftBodyId, bEnable);
	return SoftBodyId;
}

void FEvolution::RemoveSoftBody(int32 SoftBodyId)
{
	check(SoftBodies.Status[SoftBodyId] == FSoftBodies::EStatus::Active || SoftBodies.Status[SoftBodyId] == FSoftBodies::EStatus::Inactive);

	// Remove from active group if it was active.
	Groups.ActiveSoftBodies[SoftBodies.GroupId[SoftBodyId]].Remove(SoftBodyId);

	// Mark free
	SoftBodies.Status[SoftBodyId] = FSoftBodies::EStatus::Free;

	// Add to free list
	const int32 NumParticles = SoftBodies.ParticleRanges[SoftBodyId].GetRangeSize();
	TArray<int32>& FreeList = SoftBodyFreeList.FindOrAdd(NumParticles);
	FreeList.Add(SoftBodyId);

	// Drop the cross soft body rules that referenced it, the id will be recycled
	Private::RemoveCrossSoftBodyRulesReferencing(PostInitialGuessCrossSoftBodyInits, SoftBodyId);
	Private::RemoveCrossSoftBodyRulesReferencing(PerIterationPBDCrossSoftBodyConstraintRules, SoftBodyId);
}


void FEvolution::SetSoftBodyProperties(int32 SoftBodyId, const FCollectionPropertyConstFacade& PropertyCollection,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const FSolverVec3& ReferenceSpaceLocation,
	const FSolverVec3& ReferenceSpaceVelocity,
	const FSolverVec3& ReferenceSpaceAngularVelocity)
{
	SoftBodies.LocalDamping[SoftBodyId].SetProperties(PropertyCollection, ReferenceSpaceLocation, ReferenceSpaceVelocity, ReferenceSpaceAngularVelocity);

	const FSolverVec2 GlobalDamping = GetWeightedFloatDampingCoefficient(PropertyCollection, Private::EvolutionSoftBodyDefault::GlobalDamping);
	TConstArrayView<FRealSingle> WeightMap = WeightMaps.FindRef(GetDampingCoefficientString(PropertyCollection, DampingCoefficientName.ToString()));
	SoftBodies.UsePerParticleDamping[SoftBodyId] = WeightMap.Num() == GetSoftBodyParticleNum(SoftBodyId);
	if (SoftBodies.UsePerParticleDamping[SoftBodyId])
	{
		const FSolverParticlesRange& SoftBodyParticles = GetSoftBodyParticles(SoftBodyId);
		TArrayView<FSolverReal> PerParticleDamping = SoftBodyParticles.GetArrayView(ParticleDampings);
		check(PerParticleDamping.Num() == WeightMap.Num());
		const FPBDFlatWeightMapView GlobalDampingMap(GlobalDamping, WeightMap, PerParticleDamping.Num());
		for (int32 Index = 0; Index < PerParticleDamping.Num(); ++Index)
		{
			PerParticleDamping[Index] = GlobalDampingMap.GetValue(Index);
		}
	}
	else
	{
		SoftBodies.GlobalDampings[SoftBodyId] = GlobalDamping[0];
	}
}

void FEvolution::ActivateSoftBody(int32 SoftBodyId, bool bActivate)
{
	check(SoftBodies.Status[SoftBodyId] != FSoftBodies::EStatus::Free);
	SoftBodies.Status[SoftBodyId] = bActivate ? FSoftBodies::EStatus::Active : FSoftBodies::EStatus::Inactive;
	if (bActivate)
	{
		Groups.ActiveSoftBodies[SoftBodies.GroupId[SoftBodyId]].Add(SoftBodyId);
	}
	else
	{
		Groups.ActiveSoftBodies[SoftBodies.GroupId[SoftBodyId]].Remove(SoftBodyId);
	}
}

int32 FEvolution::AddCollisionParticleRange(uint32 GroupId, int32 NumParticles, bool bEnable)
{
	if (GroupId >= Groups.Size())
	{
		Groups.AddGroupsToSize(GroupId + 1);
	}

	int32 CollisionRangeId = INDEX_NONE;
	TArray<int32>* const FreeList = CollisionRangeFreeList.Find(NumParticles);
	if (FreeList && FreeList->Num())
	{
		CollisionRangeId = FreeList->Pop();
		check(CollisionRanges.Status[CollisionRangeId] == FCollisionBodyRanges::EStatus::Free);
	}
	else
	{
		CollisionRangeId = CollisionRanges.AddRange();
		CollisionRanges.ParticleRanges[CollisionRangeId] = FSolverCollisionParticlesRange::AddParticleRange(CollisionParticles, NumParticles, CollisionRangeId);
	}

	// Set properties
	CollisionRanges.Status[CollisionRangeId] = FCollisionBodyRanges::EStatus::Inactive;
	CollisionRanges.GroupId[CollisionRangeId] = GroupId;
	ActivateCollisionParticleRange(CollisionRangeId, bEnable);
	return CollisionRangeId;
}

void FEvolution::RemoveCollisionParticleRange(int32 CollisionRangeId)
{
	check(CollisionRanges.Status[CollisionRangeId] == FCollisionBodyRanges::EStatus::Active || CollisionRanges.Status[CollisionRangeId] == FCollisionBodyRanges::EStatus::Inactive);

	// Remove from active group if it was active.
	Groups.ActiveCollisionParticleRanges[CollisionRanges.GroupId[CollisionRangeId]].Remove(CollisionRangeId);

	// Mark free
	CollisionRanges.Status[CollisionRangeId] = FCollisionBodyRanges::EStatus::Free;

	// Add to free list
	const int32 NumParticles = CollisionRanges.ParticleRanges[CollisionRangeId].GetRangeSize();
	TArray<int32>& FreeList = CollisionRangeFreeList.FindOrAdd(NumParticles);
	FreeList.Add(CollisionRangeId);
}

void FEvolution::ActivateCollisionParticleRange(int32 CollisionRangeId, bool bEnable)
{
	check(CollisionRanges.Status[CollisionRangeId] != FCollisionBodyRanges::EStatus::Free);

	CollisionRanges.Status[CollisionRangeId] = bEnable ? FCollisionBodyRanges::EStatus::Active : FCollisionBodyRanges::EStatus::Inactive;
	if (bEnable)
	{
		Groups.ActiveCollisionParticleRanges[CollisionRanges.GroupId[CollisionRangeId]].Add(CollisionRangeId);
	}
	else
	{
		Groups.ActiveCollisionParticleRanges[CollisionRanges.GroupId[CollisionRangeId]].Remove(CollisionRangeId);
	}

}

TArray<FSolverCollisionParticlesRange> FEvolution::GetActiveCollisionParticles(uint32 GroupId) const
{
	TArray<FSolverCollisionParticlesRange> Ranges;
	Ranges.Reserve(Groups.ActiveCollisionParticleRanges[GroupId].Num());
	for (const int32 RangeId : Groups.ActiveCollisionParticleRanges[GroupId])
	{
		check(CollisionRanges.Status[RangeId] == FCollisionBodyRanges::EStatus::Active);
		check(CollisionRanges.GroupId[RangeId] == GroupId);
		Ranges.Emplace(CollisionRanges.ParticleRanges[RangeId]);
	}
	return Ranges;
}

void FEvolution::AddPostInitialGuessCrossSoftBodyInit(int32 SourceSoftBodyId, int32 TargetSoftBodyId, CrossSoftBodyInitFunc&& InitFunc)
{
	check(SoftBodies.Status[SourceSoftBodyId] != FSoftBodies::EStatus::Free && SoftBodies.Status[TargetSoftBodyId] != FSoftBodies::EStatus::Free);
	PostInitialGuessCrossSoftBodyInits.Emplace(TCrossSoftBodyRule<CrossSoftBodyInitFunc>{ SourceSoftBodyId, TargetSoftBodyId, MoveTemp(InitFunc) });
}

void FEvolution::AddPerIterationPBDCrossSoftBodyConstraintRule(int32 SourceSoftBodyId, int32 TargetSoftBodyId, PBDCrossSoftBodyConstraintRuleFunc&& RuleFunc)
{
	check(SoftBodies.Status[SourceSoftBodyId] != FSoftBodies::EStatus::Free && SoftBodies.Status[TargetSoftBodyId] != FSoftBodies::EStatus::Free);
	PerIterationPBDCrossSoftBodyConstraintRules.Emplace(TCrossSoftBodyRule<PBDCrossSoftBodyConstraintRuleFunc>{ SourceSoftBodyId, TargetSoftBodyId, MoveTemp(RuleFunc) });
}

void FEvolution::ResetCrossSoftBodyRules()
{
	PostInitialGuessCrossSoftBodyInits.Reset();
	PerIterationPBDCrossSoftBodyConstraintRules.Reset();
}

bool FEvolution::AreCrossSoftBodyRuleBodiesActive(int32 SourceSoftBodyId, int32 TargetSoftBodyId) const
{
	return SoftBodies.Status.IsValidIndex(SourceSoftBodyId) && SoftBodies.Status[SourceSoftBodyId] == FSoftBodies::EStatus::Active &&
		SoftBodies.Status.IsValidIndex(TargetSoftBodyId) && SoftBodies.Status[TargetSoftBodyId] == FSoftBodies::EStatus::Active;
}

void FEvolution::SetSolverProperties(const FCollectionPropertyConstFacade& Properties)
{
	bEnableForceBasedSolver = GetEnableForceBasedSolver(Properties, Private::EvolutionSolverDefault::bEnableForceBasedSolver);
	MaxNumIterations = FMath::Max(GetMaxNumIterations(Properties, Private::EvolutionSolverDefault::MaxNumIterations), Private::EvolutionSolverDefault::MinNumIterations);
	NumIterations = FMath::Clamp(GetNumIterations(Properties, Private::EvolutionSolverDefault::NumIterations), Private::EvolutionSolverDefault::MinNumIterations, MaxNumIterations);
	bDoQuasistatics = GetDoQuasistatics(Properties, Private::EvolutionSolverDefault::bDoQuasistatics);
	SolverFrequency = GetSolverFrequency(Properties, Private::EvolutionSolverDefault::SolverFrequency);
	NumNewtonIterations = GetNumNewtonIterations(Properties, Private::EvolutionSolverDefault::NumNewtonIterations);
	LinearSystemParameters.SetProperties(Properties, NumIterations > 0);
}

void FEvolution::AdvanceOneTimeStep(const FSolverReal Dt, const FSolverReal TimeDependentIterationMultiplier)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStep);

	// Advance time
	Time += Dt;

	// Keep NumIterations == 0 as zero, but otherwise, clamp to at least 1.
	const int32 TimeDependentNumIterations = (bDisableTimeDependentNumIterations || NumIterations == 0) ? NumIterations :
		FMath::Clamp(FMath::RoundToInt32(SolverFrequency * Dt * TimeDependentIterationMultiplier * (Softs::FSolverReal)NumIterations),
			Private::EvolutionSolverDefault::MinNumIterations, MaxNumIterations);
	NumUsedIterations = TimeDependentNumIterations;

	const TArray<uint32> ActiveGroupsArray = GetActiveGroupsArray();

	if (HasCrossSoftBodyRules())
	{
		AdvanceOneTimeStepCrossSoftBodies(Dt, TimeDependentNumIterations, ActiveGroupsArray);
	}
	else
	{
		PhysicsParallelFor(ActiveGroupsArray.Num(),
			[this, &ActiveGroupsArray, Dt, TimeDependentNumIterations](int32 ActiveGroupIndex)
		{
			AdvanceOneTimeStepInternal(Dt, TimeDependentNumIterations, ActiveGroupsArray[ActiveGroupIndex]);
		});
	}
}

FEvolution::FSoftBodyStepParams FEvolution::GetSoftBodyStepParams(int32 SoftBodyId, const int32 TimeDependentNumIterations) const
{
	FSoftBodyStepParams StepParams;
	StepParams.bDoNewtonUpdate = bEnableForceBasedSolver && NumNewtonIterations > 0 && LinearSystemParameters.MaxNumCGIterations > 0 && !SoftBodies.UpdateLinearSystemRules[SoftBodyId].IsEmpty();

	// Do at least one PBD iteration if not doing a newton update.
	StepParams.NumPBDIterations = StepParams.bDoNewtonUpdate ? TimeDependentNumIterations : FMath::Max(1, TimeDependentNumIterations);

	StepParams.SolverMode =
		(StepParams.NumPBDIterations > 0 ? ESolverMode::PBD : ESolverMode::None) |
		(StepParams.bDoNewtonUpdate ? ESolverMode::ForceBased : ESolverMode::None);
	check(StepParams.SolverMode != ESolverMode::None);
	return StepParams;
}

void FEvolution::PreIterationStep(uint32 GroupId, int32 SoftBodyId, const FSoftBodyStepParams& StepParams, const FSolverReal Dt)
{
	check(SoftBodies.Status[SoftBodyId] == FSoftBodies::EStatus::Active);
	FEvolutionGroupContext& Context = Groups.SolverContexts[GroupId];
	Context.Init(StepParams.SolverMode, Dt, StepParams.NumPBDIterations, StepParams.bDoNewtonUpdate ? NumNewtonIterations : 0);
	const ESolverMode SolverMode = StepParams.SolverMode;

	// PreSubstepParallelInits + LocalDamping
	FPerParticleDampVelocity& DampVelocityRule = SoftBodies.LocalDamping[SoftBodyId];
	const bool bDoLocalDampingPositionUpdate = DampVelocityRule.RequiresUpdatePositionBasedState();
	const bool bDoLocalDamping = DampVelocityRule.IsEnabled();
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_PreSubstepParallelInits);

		TConstArrayView<ParallelInitFunc> PreSubstepParallelInits(SoftBodies.PreSubstepParallelInits[SoftBodyId]);
		const int32 NumPreSubstepInits = PreSubstepParallelInits.Num() + (bDoLocalDampingPositionUpdate ? 1 : 0);
		PhysicsParallelFor(NumPreSubstepInits,
			[this, &PreSubstepParallelInits, &DampVelocityRule, Dt, SoftBodyId, SolverMode](int32 FuncIdx)
		{
			if (FuncIdx == PreSubstepParallelInits.Num())
			{
				DampVelocityRule.UpdatePositionBasedState(SoftBodies.ParticleRanges[SoftBodyId]);
			}
			else
			{
				PreSubstepParallelInits[FuncIdx](SoftBodies.ParticleRanges[SoftBodyId], Dt, SolverMode);
			}
		}
		);
	}

	// TODO: hypothetically, kinematic, dynamic, and collision kinematic updates can run concurrently
	{
		// Kinematic update
		check(KinematicUpdate);
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_KinematicUpdates);
		KinematicUpdate(SoftBodies.ParticleRanges[SoftBodyId], Dt, Time);
	}

	// PBD initial guess
	if (StepParams.NumPBDIterations > 0)
	{
		{
			// Dynamic initial guess (Euler step external forces and apply damping)
			TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_InitialGuess);
			if (bDoQuasistatics)
			{
				Private::QuasistaticUpdate(SoftBodies.ParticleRanges[SoftBodyId]);
			}
			else
			{
				// ExternalForceRules
				TConstArrayView<PBDConstraintRuleFunc> ExternalForceRules(SoftBodies.PBDExternalForceRules[SoftBodyId]);
				for (const PBDConstraintRuleFunc& ExternalForceRule : ExternalForceRules)
				{
					ExternalForceRule(SoftBodies.ParticleRanges[SoftBodyId], Dt);
				}

				// Euler Step Velocity
				Private::EulerStepVelocity(SoftBodies.ParticleRanges[SoftBodyId], Dt);

				if (bDoLocalDamping)
				{
					Private::DampLocalVelocity(SoftBodies.ParticleRanges[SoftBodyId], DampVelocityRule);
				}

				if (SoftBodies.UsePerParticleDamping[SoftBodyId])
				{
					Private::EulerStepPositionWithGlobalDampingArray(SoftBodies.ParticleRanges[SoftBodyId], ParticleDampings, SolverFrequency, Dt);
				}
				else
				{
					Private::EulerStepPositionWithGlobalDamping(SoftBodies.ParticleRanges[SoftBodyId], SoftBodies.GlobalDampings[SoftBodyId], SolverFrequency, Dt);
				}
			}
		}
	}

	{
		// Parallel Inits
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_PostInitialGuessParallelInits);
		TConstArrayView<ParallelInitFunc> ConstraintParallelInits(SoftBodies.PostInitialGuessParallelInits[SoftBodyId]);
		PhysicsParallelFor(ConstraintParallelInits.Num(),
			[this, &ConstraintParallelInits, Dt, SoftBodyId, SolverMode](int32 Index)
		{
			ConstraintParallelInits[Index](SoftBodies.ParticleRanges[SoftBodyId], Dt, SolverMode);
		});
	}
	{
		// PreSubstep rules
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_PreSubstepConstraintRules);
		TConstArrayView<ConstraintRuleFunc> PreSubstepConstraintRules(SoftBodies.PreSubstepConstraintRules[SoftBodyId]);
		for (const ConstraintRuleFunc& ConstraintRule : PreSubstepConstraintRules)
		{
			ConstraintRule(SoftBodies.ParticleRanges[SoftBodyId], Dt, SolverMode);
		}
	}
}

void FEvolution::IterationStep(uint32 GroupId, int32 SoftBodyId, int32 Iteration, EPBDIterationBucket Bucket, const FSolverReal Dt, const TArray<FSolverCollisionParticlesRange>& ActiveCollisionRanges)
{
	// Rules read the current iteration from the group context
	Groups.SolverContexts[GroupId].CurrentPBDIteration = Iteration;

	switch (Bucket)
	{
	case EPBDIterationBucket::Constraints:
	{
		TConstArrayView<PBDConstraintRuleFunc> PerIterationConstraintRules(SoftBodies.PerIterationPBDConstraintRules[SoftBodyId]);
		for (const PBDConstraintRuleFunc& ConstraintRule : PerIterationConstraintRules)
		{
			ConstraintRule(SoftBodies.ParticleRanges[SoftBodyId], Dt);
		}
		break;
	}
	case EPBDIterationBucket::Collisions:
	{
		TConstArrayView<PBDCollisionConstraintRuleFunc> PerIterationCollisionConstraintRules(SoftBodies.PerIterationCollisionPBDConstraintRules[SoftBodyId]);
		for (const PBDCollisionConstraintRuleFunc& ConstraintRule : PerIterationCollisionConstraintRules)
		{
			ConstraintRule(SoftBodies.ParticleRanges[SoftBodyId], Dt, ActiveCollisionRanges);
		}
		break;
	}
	case EPBDIterationBucket::PostCollisions:
	{
		TConstArrayView<PBDConstraintRuleFunc> PerIterationPostCollisionsConstraintRules(SoftBodies.PerIterationPostCollisionsPBDConstraintRules[SoftBodyId]);
		for (const PBDConstraintRuleFunc& ConstraintRule : PerIterationPostCollisionsConstraintRules)
		{
			ConstraintRule(SoftBodies.ParticleRanges[SoftBodyId], Dt);
		}
		break;
	}
	default:
		checkNoEntry();
	}
}

void FEvolution::PostIterationStep(uint32 GroupId, int32 SoftBodyId, const FSoftBodyStepParams& StepParams, const FSolverReal Dt, const TArray<FSolverCollisionParticlesRange>& ActiveCollisionRanges)
{
	FEvolutionGroupContext& Context = Groups.SolverContexts[GroupId];

	if (StepParams.NumPBDIterations > 0)
	{
		// Post Step Update
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_PostStepUpdate);
		if (StepParams.bDoNewtonUpdate)
		{
			Private::PostStepUpdate<false>(SoftBodies.ParticleRanges[SoftBodyId], Dt);
		}
		else
		{
			Private::PostStepUpdate<true>(SoftBodies.ParticleRanges[SoftBodyId], Dt);
		}
	}
	else
	{
		Private::CopyVtoVPrev(SoftBodies.ParticleRanges[SoftBodyId]);
	}

	// Linear system update... cross soft body constraints are PBD only.
	// If they were to become force based, the linear system would need to live at the group level.
	if (StepParams.bDoNewtonUpdate)
	{
		TConstArrayView<UpdateLinearSystemFunc> LinearSystemRules(SoftBodies.UpdateLinearSystemRules[SoftBodyId]);
		check(LinearSystemRules.Num());
		TConstArrayView<UpdateLinearSystemCollisionsFunc> LinearSystemCollisionRules(SoftBodies.UpdateLinearSystemCollisionsRules[SoftBodyId]);
		check(NumNewtonIterations > 0);
		for (Context.CurrentNewtonIteration = 0; Context.CurrentNewtonIteration < NumNewtonIterations; ++Context.CurrentNewtonIteration)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_NewtonIteration);
			SoftBodies.LinearSystems[SoftBodyId].Init(SoftBodies.ParticleRanges[SoftBodyId], Dt, Context.CurrentNewtonIteration == 0, LinearSystemParameters);

			for (const UpdateLinearSystemFunc& LinearSystemRule : LinearSystemRules)
			{
				LinearSystemRule(SoftBodies.ParticleRanges[SoftBodyId], Dt, SoftBodies.LinearSystems[SoftBodyId]);
			}

			for (const UpdateLinearSystemCollisionsFunc& LinearSystemCollisionRule : LinearSystemCollisionRules)
			{
				LinearSystemCollisionRule(SoftBodies.ParticleRanges[SoftBodyId], Dt, ActiveCollisionRanges, SoftBodies.LinearSystems[SoftBodyId]);
			}

			if (!SoftBodies.LinearSystems[SoftBodyId].Solve(SoftBodies.ParticleRanges[SoftBodyId], Dt))
			{
				// Linear system update failed... just bail for now
				break;
			}
		}
		Private::CopyPToX(SoftBodies.ParticleRanges[SoftBodyId]);
	}

	{
		// Post Substep Rules
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_PostSubstep);
		TConstArrayView<ConstraintRuleFunc> PostSubstepConstraintRules(SoftBodies.PostSubstepConstraintRules[SoftBodyId]);
		for (const ConstraintRuleFunc& ConstraintRule : PostSubstepConstraintRules)
		{
			ConstraintRule(SoftBodies.ParticleRanges[SoftBodyId], Dt, StepParams.SolverMode);
		}
	}
}

void FEvolution::BeginGroupStep(uint32 GroupId, const FSolverReal Dt, TArray<FSolverCollisionParticlesRange>& OutActiveCollisionRanges)
{
	Groups.SolverContexts[GroupId].Reset();

	OutActiveCollisionRanges = GetActiveCollisionParticles(GroupId);
	{
		// Collision kinematic update
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_CollisionKinematicUpdate);
		check(CollisionKinematicUpdate);
		for (FSolverCollisionParticlesRange& ActiveRange : OutActiveCollisionRanges)
		{
			CollisionKinematicUpdate(ActiveRange, Dt, Time);
		}
	}
}

void FEvolution::AdvanceOneTimeStepInternal(const FSolverReal Dt, const int32 TimeDependentNumIterations, uint32 GroupId)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal);

	TArray<FSolverCollisionParticlesRange> ActiveCollisionRanges;
	BeginGroupStep(GroupId, Dt, ActiveCollisionRanges);

	// Right now, typically groups only have one active softbody in them, so don't parallelize softbodies
	for (const int32 SoftBodyId : Groups.ActiveSoftBodies[GroupId])
	{
		const FSoftBodyStepParams StepParams = GetSoftBodyStepParams(SoftBodyId, TimeDependentNumIterations);

		PreIterationStep(GroupId, SoftBodyId, StepParams, Dt);

		{
			// Iteration loop
			TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_IterationLoop);
			for (int32 Iteration = 0; Iteration < StepParams.NumPBDIterations; ++Iteration)
			{
				IterationStep(GroupId, SoftBodyId, Iteration, EPBDIterationBucket::Constraints, Dt, ActiveCollisionRanges);
				IterationStep(GroupId, SoftBodyId, Iteration, EPBDIterationBucket::Collisions, Dt, ActiveCollisionRanges);
				IterationStep(GroupId, SoftBodyId, Iteration, EPBDIterationBucket::PostCollisions, Dt, ActiveCollisionRanges);
			}
		}

		PostIterationStep(GroupId, SoftBodyId, StepParams, Dt, ActiveCollisionRanges);
	}
}

void FEvolution::AdvanceOneTimeStepCrossSoftBodies(const FSolverReal Dt, const int32 TimeDependentNumIterations, const TArray<uint32>& ActiveGroupsArray)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepCrossSoftBodies);

	// Step settings can differ per soft body, so the shared iteration loop runs to the longest one and bodies drop out as they finish
	TArray<FSoftBodyStepParams> StepParams;
	StepParams.SetNum((int32)SoftBodies.Size());
	int32 MaxNumPBDIterations = 0;
	for (const uint32 GroupId : ActiveGroupsArray)
	{
		for (const int32 SoftBodyId : Groups.ActiveSoftBodies[GroupId])
		{
			StepParams[SoftBodyId] = GetSoftBodyStepParams(SoftBodyId, TimeDependentNumIterations);
			MaxNumPBDIterations = FMath::Max(MaxNumPBDIterations, StepParams[SoftBodyId].NumPBDIterations);
		}
	}

	TArray<TArray<FSolverCollisionParticlesRange>> GroupsActiveCollisionRanges;
	GroupsActiveCollisionRanges.SetNum(ActiveGroupsArray.Num());

	PhysicsParallelFor(ActiveGroupsArray.Num(),
		[this, &ActiveGroupsArray, &StepParams, &GroupsActiveCollisionRanges, Dt](int32 ActiveGroupIndex)
	{
		const uint32 GroupId = ActiveGroupsArray[ActiveGroupIndex];
		BeginGroupStep(GroupId, Dt, GroupsActiveCollisionRanges[ActiveGroupIndex]);

		for (const int32 SoftBodyId : Groups.ActiveSoftBodies[GroupId])
		{
			PreIterationStep(GroupId, SoftBodyId, StepParams[SoftBodyId], Dt);
		}
	});

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepCrossSoftBodies_Inits);
		for (const TCrossSoftBodyRule<CrossSoftBodyInitFunc>& CrossSoftBodyInit : PostInitialGuessCrossSoftBodyInits)
		{
			if (AreCrossSoftBodyRuleBodiesActive(CrossSoftBodyInit.SourceSoftBodyId, CrossSoftBodyInit.TargetSoftBodyId))
			{
				CrossSoftBodyInit.Rule(SoftBodies.ParticleRanges[CrossSoftBodyInit.SourceSoftBodyId], SoftBodies.ParticleRanges[CrossSoftBodyInit.TargetSoftBodyId], Dt);
			}
		}
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepCrossSoftBodies_IterationLoop);
		for (int32 Iteration = 0; Iteration < MaxNumPBDIterations; ++Iteration)
		{
			auto RunBucketsForIteratingBodies = [this, &ActiveGroupsArray, &StepParams, &GroupsActiveCollisionRanges, Dt, Iteration](TConstArrayView<EPBDIterationBucket> Buckets)
				{
					PhysicsParallelFor(ActiveGroupsArray.Num(),
						[this, &ActiveGroupsArray, &StepParams, &GroupsActiveCollisionRanges, Dt, Iteration, Buckets](int32 ActiveGroupIndex)
					{
						const uint32 GroupId = ActiveGroupsArray[ActiveGroupIndex];
						for (const int32 SoftBodyId : Groups.ActiveSoftBodies[GroupId])
						{
							if (Iteration < StepParams[SoftBodyId].NumPBDIterations)
							{
								for (const EPBDIterationBucket Bucket : Buckets)
								{
									IterationStep(GroupId, SoftBodyId, Iteration, Bucket, Dt, GroupsActiveCollisionRanges[ActiveGroupIndex]);
								}
							}
						}
					});
				};

			static constexpr EPBDIterationBucket ConstraintBuckets[] = { EPBDIterationBucket::Constraints };
			static constexpr EPBDIterationBucket CollisionBuckets[] = { EPBDIterationBucket::Collisions, EPBDIterationBucket::PostCollisions };

			RunBucketsForIteratingBodies(ConstraintBuckets);

			// Cross soft body constraints, once every soft body's own constraints have been applied and before collisions get the last word
			// TODO: Run in parallel by coloring the rules so that no two rules of a color share a soft body
			for (const TCrossSoftBodyRule<PBDCrossSoftBodyConstraintRuleFunc>& CrossSoftBodyRule : PerIterationPBDCrossSoftBodyConstraintRules)
			{
				if (AreCrossSoftBodyRuleBodiesActive(CrossSoftBodyRule.SourceSoftBodyId, CrossSoftBodyRule.TargetSoftBodyId) &&
					Iteration < StepParams[CrossSoftBodyRule.SourceSoftBodyId].NumPBDIterations &&
					Iteration < StepParams[CrossSoftBodyRule.TargetSoftBodyId].NumPBDIterations)
				{
					CrossSoftBodyRule.Rule(SoftBodies.ParticleRanges[CrossSoftBodyRule.SourceSoftBodyId], SoftBodies.ParticleRanges[CrossSoftBodyRule.TargetSoftBodyId], Dt);
				}
			}

			RunBucketsForIteratingBodies(CollisionBuckets);
		}
	}

	PhysicsParallelFor(ActiveGroupsArray.Num(),
		[this, &ActiveGroupsArray, &StepParams, &GroupsActiveCollisionRanges, Dt](int32 ActiveGroupIndex)
	{
		const uint32 GroupId = ActiveGroupsArray[ActiveGroupIndex];
		for (const int32 SoftBodyId : Groups.ActiveSoftBodies[GroupId])
		{
			PostIterationStep(GroupId, SoftBodyId, StepParams[SoftBodyId], Dt, GroupsActiveCollisionRanges[ActiveGroupIndex]);
		}
	});
}

}
