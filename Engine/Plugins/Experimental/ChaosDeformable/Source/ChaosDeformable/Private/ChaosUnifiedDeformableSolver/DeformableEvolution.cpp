// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "ChaosDeformable/ChaosDeformablePrivate.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "Chaos/PBDFlatWeightMap.h"
#if INTEL_ISPC
#include "DeformableEvolution.ispc.generated.h"

static_assert(sizeof(ispc::FVector3f) == sizeof(Chaos::Softs::FSolverVec3), "sizeof(ispc::FVector3f) != sizeof(Chaos::Softs::FSolverVec3)");
static_assert(sizeof(ispc::FVector4f) == sizeof(Chaos::Softs::FPAndInvM), "sizeof(ispc::FVector4f) != sizeof(Chaos::Softs::FPAndInvM)");
#endif

namespace Chaos::Softs {

namespace Private
{
#if !defined(CHAOS_DEFORMABLE_EVOLUTION_ISPC_ENABLED_DEFAULT)
#define CHAOS_DEFORMABLE_EVOLUTION_ISPC_ENABLED_DEFAULT 1
#endif

#if !defined(USE_ISPC_KERNEL_CONSOLE_VARIABLES_IN_SHIPPING)
#define USE_ISPC_KERNEL_CONSOLE_VARIABLES_IN_SHIPPING 0
#endif

// Support run-time toggling on supported platforms in non-shipping configurations
#if INTEL_ISPC && (!UE_BUILD_SHIPPING || USE_ISPC_KERNEL_CONSOLE_VARIABLES_IN_SHIPPING)
static bool bDeformableEvolution_ISPC_Enabled = CHAOS_DEFORMABLE_EVOLUTION_ISPC_ENABLED_DEFAULT;
static FAutoConsoleVariableRef CVarDeformableEvolutionISPCEnabled(TEXT("p.Chaos.Deformable.Evolution.ISPC"), bDeformableEvolution_ISPC_Enabled, TEXT("Whether to use ISPC optimizations in the deformable evolution particle updates."));
#else
static constexpr bool bDeformableEvolution_ISPC_Enabled = INTEL_ISPC && CHAOS_DEFORMABLE_EVOLUTION_ISPC_ENABLED_DEFAULT;
#endif

namespace EvolutionSolverDefault
{
constexpr FSolverReal SolverFrequency = (FSolverReal)60.;
constexpr int32 NumIterations = 1;
constexpr int32 MinNumIterations = 1;
constexpr int32 MaxNumIterations = 10;
constexpr bool bDoQuasistatics = DeformableEvolutionDefault::bDoQuasistatics;
constexpr bool bUseGaussSeidelConstraints = DeformableEvolutionDefault::bUseGaussSeidelConstraints;
constexpr bool bAccelerateSolverUsingSOR = FGaussSeidelMainConstraints::DefaultAccelerateSolverUsingSOR;
constexpr FSolverReal OmegaSOR = FGaussSeidelMainConstraints::DefaultOmegaSOR;
}
namespace EvolutionSoftBodyDefault
{
constexpr FSolverReal GlobalDamping = (FSolverReal)0.;
constexpr FSolverReal LocalDamping = (FSolverReal)0.;
constexpr EChaosSoftsLocalDampingSpace LocalDampingSpace = EChaosSoftsLocalDampingSpace::CenterOfMass;
constexpr bool bUsePerParticleDamping = false;
}

float ParticleConservativeBoundRatio = 0.45f;
FAutoConsoleVariableRef CVarDeformableParticleConservativeBoundRatio(TEXT("p.Chaos.Deformable.ParticleConservativeBoundRatio"), ParticleConservativeBoundRatio, TEXT("Particle conservative bound ratio for offset geometric contact. [def: .45]"));

static bool IsOffsetGeometricContactEnabled()
{
	static const IConsoleVariable* CVar =
		IConsoleManager::Get().FindConsoleVariable(
			TEXT("p.Chaos.Deformable.UseOffsetGeometricContact")
		);

	return CVar && CVar->GetBool();
}

static void EulerStepVelocity(FSolverParticlesRange& Particles, const FSolverReal Dt)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_EulerStepVelocity);
	FSolverVec3* const Velocity = Particles.GetV().GetData();
	const FSolverVec3* const Acceleration = Particles.GetAcceleration().GetData();
	const FSolverReal* const InvM = Particles.GetInvM().GetData();
#if INTEL_ISPC
	if (bRealTypeCompatibleWithISPC && bDeformableEvolution_ISPC_Enabled)
	{
		ispc::EulerStepVelocity((ispc::FVector3f*)Velocity, (const ispc::FVector3f*)Acceleration, InvM, Dt, Particles.GetRangeSize());
		return;
	}
#endif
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
#if INTEL_ISPC
	if (bRealTypeCompatibleWithISPC && bDeformableEvolution_ISPC_Enabled)
	{
		ispc::EulerStepPositionWithGlobalDamping((ispc::FVector4f*)PAndInvM, (ispc::FVector3f*)Velocity, (const ispc::FVector3f*)X, DampingIntegrated, DampingPowDt, Particles.GetRangeSize());
		return;
	}
#endif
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
#if INTEL_ISPC
	if (bRealTypeCompatibleWithISPC && bDeformableEvolution_ISPC_Enabled)
	{
		ispc::PostStepUpdate((ispc::FVector3f*)X, (ispc::FVector3f*)V, (ispc::FVector3f*)VPrev, (const ispc::FVector4f*)PAndInvM, Dt, bUpdateX, Particles.GetRangeSize());
		return;
	}
#endif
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
}

const FName FDeformableEvolution::FSoftBodyCollection::ParticlesAttribute("Particles");
const FName FDeformableEvolution::FSoftBodyCollection::ParticlesGroup("ParticlesGroup");

FDeformableEvolution::FDeformableEvolution(const FCollectionPropertyConstFacade& Properties)
	: Time((FSolverReal)0.f)
{
	// Constructed with the LOD 0 properties, which also hold the LOD-invariant keys
	SetSolverProperties(/*LODProperties =*/ Properties, /*LODInvariantProperties =*/ Properties);
}

void FDeformableEvolution::Reset()
{
	CollisionParticles.Resize(0);

	SoftBodies.Reset();
	SoftBodyFreeList.Reset();
	CollisionRanges.Reset();
	CollisionRangeFreeList.Reset();

	Groups.Reset();

	// The owning solver restarts its clock on reset, and the kinematic updates interpolate between both clocks
	Time = (FSolverReal)0.;

	// Cross asset rules are keyed by soft body ids, which are reassigned when the soft bodies are added again
	ClearCrossAssetRules();

	// The kinematic update functions are set once by the owner and outlive a reset of the simulation state
}

void FDeformableEvolution::ClearCrossAssetRules()
{
	PerIterationPBDCrossAssetConstraintRules.Reset();
	PerIterationPBDCrossAssetDynamicConstraintRules.Reset();
	PostInitialGuessCrossAssetInits.Reset();
	OffsetGeometricContactCollisionDetectionInits.Reset();
}

TArray<uint32> FDeformableEvolution::GetAllGroupsArray() const
{
	TArray<uint32> GroupIds;
	GroupIds.Reserve(Groups.Size());
	for (uint32 GroupId = 0; GroupId < Groups.Size(); ++GroupId)
	{
		GroupIds.Add(GroupId);
	}
	return GroupIds;
}

int32 FDeformableEvolution::NumActiveParticles() const
{
	int32 Result = 0;
	for (const uint32 GroupId : GetAllGroupsArray())
	{
		for (const int32 SoftBodyId : GetGroupActiveSoftBodies(GroupId))
		{
			Result += GetSoftBodyParticleNum(SoftBodyId);
		}
	}
	return Result;
}

int32 FDeformableEvolution::AddSoftBody(uint32 GroupId, int32 NumParticles, bool bEnable)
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
		check(SoftBodies[SoftBodyId].Status == FSoftBodyCollection::EStatus::Free);
	}
	else
	{
		SoftBodyId = SoftBodies.Emplace();
		SoftBodies[SoftBodyId].Particles.AddParticles(NumParticles);
	}

	Groups.SoftBodies[GroupId].Emplace(SoftBodyId);

	// Set properties
	SoftBodies[SoftBodyId].Status = FSoftBodyCollection::EStatus::Inactive;
	SoftBodies[SoftBodyId].GroupId = GroupId;
	SoftBodies[SoftBodyId].GlobalDampings = Private::EvolutionSoftBodyDefault::GlobalDamping;
	SoftBodies[SoftBodyId].LocalDamping = FPerParticleDampVelocity(Private::EvolutionSoftBodyDefault::LocalDamping);
	SoftBodies[SoftBodyId].UsePerParticleDamping = Private::EvolutionSoftBodyDefault::bUsePerParticleDamping;
	SoftBodies[SoftBodyId].PreSubstepParallelInits.Reset();
	SoftBodies[SoftBodyId].PBDExternalForceRules.Reset();
	SoftBodies[SoftBodyId].PostInitialGuessParallelInits.Reset();
	SoftBodies[SoftBodyId].PreSubstepConstraintRules.Reset();
	SoftBodies[SoftBodyId].PerIterationPBDConstraintRules.Reset();
	SoftBodies[SoftBodyId].PerIterationCollisionPBDConstraintRules.Reset();
	SoftBodies[SoftBodyId].PerIterationPostCollisionsPBDConstraintRules.Reset();
	SoftBodies[SoftBodyId].PostSubstepConstraintRules.Reset();
	ActivateSoftBody(SoftBodyId, bEnable);
	return SoftBodyId;
}

void FDeformableEvolution::RemoveSoftBody(int32 SoftBodyId)
{
	check(SoftBodies[SoftBodyId].Status == FSoftBodyCollection::EStatus::Active || SoftBodies[SoftBodyId].Status == FSoftBodyCollection::EStatus::Inactive);

	// Remove from its group, a recycled id can join another group
	Groups.ActiveSoftBodies[SoftBodies[SoftBodyId].GroupId].Remove(SoftBodyId);
	Groups.SoftBodies[SoftBodies[SoftBodyId].GroupId].Remove(SoftBodyId);

	// Mark free and release the rules, which reference the removed constraints
	SoftBodies[SoftBodyId].Status = FSoftBodyCollection::EStatus::Free;
	SoftBodies[SoftBodyId].PreSubstepParallelInits.Reset();
	SoftBodies[SoftBodyId].PBDExternalForceRules.Reset();
	SoftBodies[SoftBodyId].PostInitialGuessParallelInits.Reset();
	SoftBodies[SoftBodyId].PreSubstepConstraintRules.Reset();
	SoftBodies[SoftBodyId].PerIterationPBDConstraintRules.Reset();
	SoftBodies[SoftBodyId].PerIterationCollisionPBDConstraintRules.Reset();
	SoftBodies[SoftBodyId].PerIterationPostCollisionsPBDConstraintRules.Reset();
	SoftBodies[SoftBodyId].PostSubstepConstraintRules.Reset();

	// Add to free list
	const int32 NumParticles = SoftBodies[SoftBodyId].Particles.Size();
	TArray<int32>& FreeList = SoftBodyFreeList.FindOrAdd(NumParticles);
	FreeList.Add(SoftBodyId);
}


void FDeformableEvolution::SetSoftBodyProperties(int32 SoftBodyId, const FCollectionPropertyConstFacade& PropertyCollection,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const FSolverVec3& ReferenceSpaceLocation,
	const FSolverVec3& ReferenceSpaceVelocity,
	const FSolverVec3& ReferenceSpaceAngularVelocity,
	const FSolverReal DefaultDampingCoefficient)
{
	SoftBodies[SoftBodyId].LocalDamping.SetProperties(PropertyCollection, ReferenceSpaceLocation, ReferenceSpaceVelocity, ReferenceSpaceAngularVelocity);

	const FSolverVec2 GlobalDamping = GetWeightedFloatDampingCoefficient(PropertyCollection, DefaultDampingCoefficient);
	TConstArrayView<FRealSingle> WeightMap = WeightMaps.FindRef(GetDampingCoefficientString(PropertyCollection, DampingCoefficientName.ToString()));
	SoftBodies[SoftBodyId].UsePerParticleDamping = WeightMap.Num() == GetSoftBodyParticleNum(SoftBodyId);
	if (SoftBodies[SoftBodyId].UsePerParticleDamping)
	{
		TArrayView<FSolverReal> PerParticleDamping = SoftBodies[SoftBodyId].ParticleDampings;
		check(PerParticleDamping.Num() == WeightMap.Num());
		const FPBDFlatWeightMapView GlobalDampingMap(GlobalDamping, WeightMap, PerParticleDamping.Num());
		for (int32 Index = 0; Index < PerParticleDamping.Num(); ++Index)
		{
			PerParticleDamping[Index] = GlobalDampingMap.GetValue(Index);
		}
	}
	else
	{
		SoftBodies[SoftBodyId].GlobalDampings = GlobalDamping[0];
	}
}

void FDeformableEvolution::ActivateSoftBody(int32 SoftBodyId, bool bActivate)
{
	check(SoftBodies[SoftBodyId].Status != FSoftBodyCollection::EStatus::Free);
	SoftBodies[SoftBodyId].Status = bActivate ? FSoftBodyCollection::EStatus::Active : FSoftBodyCollection::EStatus::Inactive;
}

void FDeformableEvolution::UpdateActiveSoftBodies()
{
	for (uint32 GroupId = 0; GroupId < Groups.Size(); ++GroupId)
	{
		Groups.ActiveSoftBodies[GroupId].Reset();
	}
	for (int32 SoftBodyId = 0; SoftBodyId < SoftBodies.Num(); ++SoftBodyId)
	{
		if (SoftBodies[SoftBodyId].Status == FSoftBodyCollection::EStatus::Active)
		{
			Groups.ActiveSoftBodies[SoftBodies[SoftBodyId].GroupId].Add(SoftBodyId);
		}
	}
}

void FDeformableEvolution::SwapSoftBodyAnimationData()
{
	for (int32 SoftBodyId = 0; SoftBodyId < SoftBodies.Num(); ++SoftBodyId)
	{
		SoftBodies[SoftBodyId].SwapAnimationData();
	}
}

int32 FDeformableEvolution::AddCollisionParticleRange(uint32 GroupId, int32 NumParticles, bool bEnable)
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

void FDeformableEvolution::RemoveCollisionParticleRange(int32 CollisionRangeId)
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

TArray<int32> FDeformableEvolution::RemoveGroupCollisionParticleRanges(uint32 GroupId)
{
	TArray<int32> RemovedCollisionRangeIds;
	for (int32 CollisionRangeId = 0; CollisionRangeId < (int32)CollisionRanges.Size(); ++CollisionRangeId)
	{
		if (CollisionRanges.GroupId[CollisionRangeId] == GroupId && CollisionRanges.Status[CollisionRangeId] != FCollisionBodyRanges::EStatus::Free)
		{
			RemoveCollisionParticleRange(CollisionRangeId);
			RemovedCollisionRangeIds.Add(CollisionRangeId);
		}
	}
	return RemovedCollisionRangeIds;
}

void FDeformableEvolution::ActivateCollisionParticleRange(int32 CollisionRangeId, bool bEnable)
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

TArray<FSolverCollisionParticlesRange> FDeformableEvolution::GetActiveCollisionParticles(uint32 GroupId) const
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

void FDeformableEvolution::SetSolverProperties(const FCollectionPropertyConstFacade& LODProperties, const FCollectionPropertyConstFacade& LODInvariantProperties)
{
	const bool bWasXPBDQuasistatics = bDoQuasistatics && !bUseGaussSeidelConstraints;
	MaxNumIterations = FMath::Max(GetMaxNumIterations(LODProperties, Private::EvolutionSolverDefault::MaxNumIterations), Private::EvolutionSolverDefault::MinNumIterations);
	// Clamped like FEvolution::SetSolverProperties, keeping 0 as 0
	NumIterations = FMath::Min(GetNumIterations(LODProperties, Private::EvolutionSolverDefault::NumIterations), MaxNumIterations);
	bDoQuasistatics = GetDoQuasistatics(LODInvariantProperties, Private::EvolutionSolverDefault::bDoQuasistatics);
	SolverFrequency = GetSolverFrequency(LODInvariantProperties, Private::EvolutionSolverDefault::SolverFrequency);
	bUseGaussSeidelConstraints = GetUseGaussSeidelConstraints(LODInvariantProperties, Private::EvolutionSolverDefault::bUseGaussSeidelConstraints);
	bAccelerateSolverUsingSOR = GetAccelerateSolverUsingSOR(LODInvariantProperties, Private::EvolutionSolverDefault::bAccelerateSolverUsingSOR);
	OmegaSOR = GetOmegaSOR(LODInvariantProperties, Private::EvolutionSolverDefault::OmegaSOR);

	// Warn when entering the state rather than every frame
	if (bDoQuasistatics && !bUseGaussSeidelConstraints && !bWasXPBDQuasistatics)
	{
		WarnDeformableAuthoringIssue(TEXT("Quasistatics without the Gauss-Seidel solver ignores gravity and external forces."));
	}
}

void FDeformableEvolution::AdvanceOneTimeStep(const FSolverReal Dt, const FSolverReal TimeDependentIterationMultiplier)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStep);

	// Advance time
	Time += Dt;

	// Keep NumIterations == 0 as zero, but otherwise, clamp to at least 1.
	const int32 TimeDependentNumIterations = (bDisableTimeDependentNumIterations || NumIterations == 0) ? NumIterations :
		FMath::Clamp(FMath::RoundToInt32(SolverFrequency * Dt * TimeDependentIterationMultiplier * (Softs::FSolverReal)NumIterations),
			Private::EvolutionSolverDefault::MinNumIterations, MaxNumIterations);
	NumUsedIterations = TimeDependentNumIterations;

	UpdateActiveSoftBodies();
	const TArray<uint32> ActiveGroupsArray = GetAllGroupsArray();

	TArray<FSolverParticlesRange> SoftBodyParticlesRanges;
	TArray<TArrayView<FSolverReal>> ParticleConservativeBounds; 	// records one single contact point per particle (TODO: support multiple contact points)
	TArray<TArrayView<bool>> IsParticleInContact; 	// takes union of all collisions
	SoftBodyParticlesRanges.SetNumUninitialized(SoftBodies.Num());
	ParticleConservativeBounds.SetNumUninitialized(SoftBodies.Num());
	IsParticleInContact.SetNumUninitialized(SoftBodies.Num());
	for (int32 SoftBodyId = 0; SoftBodyId < SoftBodies.Num(); ++SoftBodyId)
	{
		SoftBodyParticlesRanges[SoftBodyId] = GetSoftBodyParticlesRange(SoftBodyId);
		ParticleConservativeBounds[SoftBodyId] = SoftBodies[SoftBodyId].ParticleConservativeBounds;
		IsParticleInContact[SoftBodyId] = SoftBodies[SoftBodyId].IsParticleInContact;
	}
	bRequiresCollisionDetection = true;
	OffsetGeometricContactCollisionDetection(SoftBodyParticlesRanges, ParticleConservativeBounds, IsParticleInContact, ActiveGroupsArray);

	PhysicsParallelFor(ActiveGroupsArray.Num(),
		[this, &ActiveGroupsArray, Dt, TimeDependentNumIterations](int32 ActiveGroupIndex)
	{
		AdvanceOneTimeStepInternalProcessInitialGuess(Dt, TimeDependentNumIterations, ActiveGroupsArray[ActiveGroupIndex]);
	});

	OffsetGeometricContactClampParticlePositions(ActiveGroupsArray, /*bUpdateRequiresCollisionDetection = */ false); // only update collision detection flag when clamping at the end of each iteration

	AdvanceOneTimeStepInternalPostInitialGuess(Dt, TimeDependentNumIterations, ActiveGroupsArray, SoftBodyParticlesRanges, ParticleConservativeBounds, IsParticleInContact);

	PhysicsParallelFor(ActiveGroupsArray.Num(),
		[this, &ActiveGroupsArray, Dt, TimeDependentNumIterations](int32 ActiveGroupIndex)
	{
		PostStepUpdate(Dt, TimeDependentNumIterations, ActiveGroupsArray[ActiveGroupIndex]);
		PostSubstepProcess(Dt, TimeDependentNumIterations, ActiveGroupsArray[ActiveGroupIndex]);
	});
}

void FDeformableEvolution::AdvanceOneTimeStepInternalProcessInitialGuess(const FSolverReal Dt, const int32 TimeDependentNumIterations, uint32 GroupId)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternalProcessInitialGuess);

	FDeformableEvolutionGroupContext& Context = Groups.SolverContexts[GroupId];
	Context.Reset();

	TArray<FSolverCollisionParticlesRange> ActiveCollisionRanges = GetActiveCollisionParticles(GroupId);
	{
		// Collision kinematic update
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_CollisionKinematicUpdate);
		check(CollisionKinematicUpdate);
		for (FSolverCollisionParticlesRange& ActiveRange : ActiveCollisionRanges)
		{
			CollisionKinematicUpdate(ActiveRange, Dt, Time);
		}
	}

	// Right now, typically groups only have one active softbody in them, so don't parallelize softbodies
	for (const int32 SoftBodyId : Groups.ActiveSoftBodies[GroupId])
	{
		check(SoftBodies[SoftBodyId].Status == FSoftBodyCollection::EStatus::Active);
		int32 NumPBDIterations;
		ESolverMode SolverMode;
		GetSolverStatistics(TimeDependentNumIterations, SoftBodyId, NumPBDIterations, SolverMode);
		check(SolverMode != ESolverMode::None);

		Context.Init(SolverMode, Dt, NumPBDIterations);

		// PreSubstepParallelInits + LocalDamping
		FPerParticleDampVelocity& DampVelocityRule = SoftBodies[SoftBodyId].LocalDamping;
		const bool bDoLocalDampingPositionUpdate = DampVelocityRule.RequiresUpdatePositionBasedState();
		const bool bDoLocalDamping = DampVelocityRule.IsEnabled();
		FSolverParticlesRange ParticlesRange = GetSoftBodyParticlesRange(SoftBodyId);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_PreSubstepParallelInits);

			TConstArrayView<ParallelInitFunc> PreSubstepParallelInits(SoftBodies[SoftBodyId].PreSubstepParallelInits);
			const int32 NumPreSubstepInits = PreSubstepParallelInits.Num() + (bDoLocalDampingPositionUpdate ? 1 : 0);
			PhysicsParallelFor(NumPreSubstepInits,
				[this, &PreSubstepParallelInits, &DampVelocityRule, Dt, SoftBodyId, SolverMode, &ParticlesRange](int32 FuncIdx)
			{
				if (FuncIdx == PreSubstepParallelInits.Num())
				{
					DampVelocityRule.UpdatePositionBasedState(ParticlesRange);
				}
				else
				{
					PreSubstepParallelInits[FuncIdx](ParticlesRange, Dt, SolverMode);
				}
			}
			);
		}

		// TODO: hypothetically, kinematic, dynamic, and collision kinematic updates can run concurrently
		{
			// Kinematic update
			check(KinematicUpdate);
			TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_KinematicUpdates);
			KinematicUpdate(SoftBodyId, Dt, Time);
		}

		// PBD initial guess
		if (NumPBDIterations > 0)
		{
			{
				// Dynamic initial guess (Euler step external forces and apply damping)
				TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_InitialGuess);
				if (bDoQuasistatics)
				{
					Private::QuasistaticUpdate(ParticlesRange);
				}
				else
				{
					// ExternalForceRules
					TConstArrayView<PBDConstraintRuleFunc> ExternalForceRules(SoftBodies[SoftBodyId].PBDExternalForceRules);
					for (const PBDConstraintRuleFunc& ExternalForceRule : ExternalForceRules)
					{
						ExternalForceRule(ParticlesRange, Dt);
					}

					// Euler Step Velocity
					Private::EulerStepVelocity(ParticlesRange, Dt);

					if (bDoLocalDamping)
					{
						Private::DampLocalVelocity(ParticlesRange, DampVelocityRule);
					}

					if (SoftBodies[SoftBodyId].UsePerParticleDamping)
					{
						Private::EulerStepPositionWithGlobalDampingArray(ParticlesRange, SoftBodies[SoftBodyId].ParticleDampings, SolverFrequency, Dt);
					}
					else
					{
						Private::EulerStepPositionWithGlobalDamping(ParticlesRange, SoftBodies[SoftBodyId].GlobalDampings, SolverFrequency, Dt);
					}
				}
			}

		}
	}
}

void FDeformableEvolution::AdvanceOneTimeStepInternalPostInitialGuess(const FSolverReal Dt, const int32 TimeDependentNumIterations, const TArray<uint32>& ActiveGroupsArray,
	const TArray<FSolverParticlesRange>& SoftBodyParticlesRanges,
	TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds,
	TArray<TArrayView<bool>>& IsParticleInContact)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternalPostInitialGuess);

	PhysicsParallelFor(ActiveGroupsArray.Num(),
		[this, &ActiveGroupsArray, Dt, TimeDependentNumIterations](int32 ActiveGroupIndex)
		{
			const uint32 GroupId = ActiveGroupsArray[ActiveGroupIndex];
			FDeformableEvolutionGroupContext& Context = Groups.SolverContexts[GroupId]; // Already initialized in AdvanceOneTimeStepInternalProcessInitialGuess
			// Right now, typically groups only have one active softbody in them, so don't parallelize softbodies
			for (const int32 SoftBodyId : GetGroupActiveSoftBodies(GroupId))
			{
				check(SoftBodies[SoftBodyId].Status == FSoftBodyCollection::EStatus::Active);
				int32 NumPBDIterations;
				ESolverMode SolverMode;
				GetSolverStatistics(TimeDependentNumIterations, SoftBodyId, NumPBDIterations, SolverMode);
				check(SolverMode != ESolverMode::None);
				FSolverParticlesRange ParticlesRange = GetSoftBodyParticlesRange(SoftBodyId);
				{
					// Parallel Inits
					TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_PostInitialGuessParallelInits);
					TConstArrayView<ParallelInitFunc> ConstraintParallelInits(SoftBodies[SoftBodyId].PostInitialGuessParallelInits);
					PhysicsParallelFor(ConstraintParallelInits.Num(),
						[this, &ConstraintParallelInits, Dt, SoftBodyId, SolverMode, &ParticlesRange](int32 Index)
						{
							ConstraintParallelInits[Index](ParticlesRange, Dt, SolverMode);
						});
				}
				{
					// PreSubstep rules
					TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_PreSubstepConstraintRules);
					TConstArrayView<ConstraintRuleFunc> PreSubstepConstraintRules(SoftBodies[SoftBodyId].PreSubstepConstraintRules);
					for (const ConstraintRuleFunc& ConstraintRule : PreSubstepConstraintRules)
					{
						ConstraintRule(ParticlesRange, Dt, SolverMode);
					}
				}
			}
		});

	// Cross asset inits
	if (PostInitialGuessCrossAssetInits.Num())
	{
		for (const CrossAssetInitFunc& PostInitialGuessCrossAssetInit : PostInitialGuessCrossAssetInits)
		{
			PostInitialGuessCrossAssetInit(SoftBodyParticlesRanges, Dt);
		}
	}

	for (int32 CurrentPBDIteration = 0; CurrentPBDIteration < FMath::Max(1, TimeDependentNumIterations); ++CurrentPBDIteration)
	{
		OffsetGeometricContactCollisionDetection(SoftBodyParticlesRanges, ParticleConservativeBounds, IsParticleInContact, ActiveGroupsArray);
		PhysicsParallelFor(ActiveGroupsArray.Num(),
			[this, &ActiveGroupsArray, Dt, TimeDependentNumIterations, CurrentPBDIteration](int32 ActiveGroupIndex)
			{
				const uint32 GroupId = ActiveGroupsArray[ActiveGroupIndex];
				// Rules read the current iteration from the group context, as in FEvolution::IterationStep
				Groups.SolverContexts[GroupId].CurrentPBDIteration = CurrentPBDIteration;
				for (const int32 SoftBodyId : GetGroupActiveSoftBodies(GroupId))
				{
					// Iteration loop
					TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_AdvanceOneTimeStepInternal_IterationLoop);
					FSolverParticlesRange ParticlesRange = GetSoftBodyParticlesRange(SoftBodyId);
					TArray<FSolverCollisionParticlesRange> ActiveCollisionRanges = GetActiveCollisionParticles(GroupId);
					TConstArrayView<PBDConstraintRuleFunc> PerIterationConstraintRules(SoftBodies[SoftBodyId].PerIterationPBDConstraintRules);
					for (const PBDConstraintRuleFunc& ConstraintRule : PerIterationConstraintRules)
					{
						ConstraintRule(ParticlesRange, Dt);
					}

					TConstArrayView<PBDCollisionConstraintRuleFunc> PerIterationCollisionConstraintRules(SoftBodies[SoftBodyId].PerIterationCollisionPBDConstraintRules);
					for (const PBDCollisionConstraintRuleFunc& ConstraintRule : PerIterationCollisionConstraintRules)
					{
						ConstraintRule(ParticlesRange, Dt, ActiveCollisionRanges);
					}

					TConstArrayView<PBDConstraintRuleFunc> PerIterationPostCollisionsConstraintRules(SoftBodies[SoftBodyId].PerIterationPostCollisionsPBDConstraintRules);
					for (const PBDConstraintRuleFunc& ConstraintRule : PerIterationPostCollisionsConstraintRules)
					{
						ConstraintRule(ParticlesRange, Dt);
					}
				}
			}, /*bForceSingleThreaded*/ true); // Cross asset constraints depend on multiple assets at the same time

		// Process cross asset constraints between soft bodies from different groups
		for (const TPair<TPair<int32, int32>, TArray<PBDCrossAssetConstraintRuleFunc>>& KeyValuePair : PerIterationPBDCrossAssetConstraintRules)
		{
			const int32 SourceSoftBodyId = KeyValuePair.Key.Key;
			const int32 TargetSoftBodyId = KeyValuePair.Key.Value;
			// Rules exist for every LOD pair; only the active LOD's pairs run
			if (!IsSoftBodyActive(SourceSoftBodyId) || !IsSoftBodyActive(TargetSoftBodyId))
			{
				continue;
			}
			FSolverParticlesRange SourceParticlesRange = GetSoftBodyParticlesRange(SourceSoftBodyId);
			FSolverParticlesRange TargetParticlesRange = GetSoftBodyParticlesRange(TargetSoftBodyId);
			for (const PBDCrossAssetConstraintRuleFunc& ConstraintRule : KeyValuePair.Value)
			{
				ConstraintRule(SourceParticlesRange, TargetParticlesRange, Dt);
			}
		}

		// Cross asset dynamic constraint rules, e.g. dynamic collision constraints
		for (const TPair<TPair<int32, int32>, TArray<PBDCrossAssetConstraintRuleFunc>>& KeyValuePair : PerIterationPBDCrossAssetDynamicConstraintRules)
		{
			const int32 SourceSoftBodyId = KeyValuePair.Key.Key;
			const int32 TargetSoftBodyId = KeyValuePair.Key.Value;
			if (!IsSoftBodyActive(SourceSoftBodyId) || !IsSoftBodyActive(TargetSoftBodyId))
			{
				continue;
			}
			FSolverParticlesRange SourceParticlesRange = GetSoftBodyParticlesRange(SourceSoftBodyId);
			FSolverParticlesRange TargetParticlesRange = GetSoftBodyParticlesRange(TargetSoftBodyId);
			for (const PBDCrossAssetConstraintRuleFunc& ConstraintRule : KeyValuePair.Value)
			{
				ConstraintRule(SourceParticlesRange, TargetParticlesRange, Dt);
			}
		}
		OffsetGeometricContactClampParticlePositions(ActiveGroupsArray, /*bUpdateRequiresCollisionDetection = */ true);
	}
}

void FDeformableEvolution::PostSubstepProcess(const FSolverReal Dt, const int32 TimeDependentNumIterations, uint32 GroupId)
{
	for (const int32 SoftBodyId : Groups.ActiveSoftBodies[GroupId])
	{
		// Post Substep Rules
		TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_PostSubstepProcess);
		check(SoftBodies[SoftBodyId].Status == FSoftBodyCollection::EStatus::Active);

		int32 NumPBDIterations;
		ESolverMode SolverMode;
		GetSolverStatistics(TimeDependentNumIterations, SoftBodyId, NumPBDIterations, SolverMode);
		check(SolverMode != ESolverMode::None);

		FSolverParticlesRange ParticlesRange = GetSoftBodyParticlesRange(SoftBodyId);
		TConstArrayView<ConstraintRuleFunc> PostSubstepConstraintRules(SoftBodies[SoftBodyId].PostSubstepConstraintRules);
		for (const ConstraintRuleFunc& ConstraintRule : PostSubstepConstraintRules)
		{
			ConstraintRule(ParticlesRange, Dt, SolverMode);
		}
	}
}

void FDeformableEvolution::GetSolverStatistics(const int32 TimeDependentNumIterations, int32 SoftBodyId, int32& OutNumPBDIterations, ESolverMode& OutSolverMode) const
{
	// Always do at least one PBD iteration.
	OutNumPBDIterations = FMath::Max(1, TimeDependentNumIterations);
	OutSolverMode = ESolverMode::PBD;
}

void FDeformableEvolution::PostStepUpdate(const FSolverReal Dt, const int32 TimeDependentNumIterations, uint32 GroupId)
{
	for (const int32 SoftBodyId : Groups.ActiveSoftBodies[GroupId])
	{
		int32 NumPBDIterations;
		ESolverMode SolverMode;
		GetSolverStatistics(TimeDependentNumIterations, SoftBodyId, NumPBDIterations, SolverMode);
		FSolverParticlesRange ParticlesRange = GetSoftBodyParticlesRange(SoftBodyId);
		if (NumPBDIterations > 0)
		{
			// Post Step Update
			TRACE_CPUPROFILER_EVENT_SCOPE(FSoftsEvolution_PostStepUpdate);
			Private::PostStepUpdate<true>(ParticlesRange, Dt);
		}
		else
		{
			Private::CopyVtoVPrev(ParticlesRange);
		}
	}
}

void FDeformableEvolution::OffsetGeometricContactCollisionDetection(const TArray<FSolverParticlesRange>& SoftBodyParticlesRanges,
	TArray<TArrayView<FSolverReal>>& ParticleConservativeBounds, TArray<TArrayView<bool>>& IsParticleInContact, const TArray<uint32>& ActiveGroupsArray)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FDeformableEvolution_OffsetGeometricContactCollisionDetection);
	if (Private::IsOffsetGeometricContactEnabled() && bRequiresCollisionDetection)
	{
		PhysicsParallelFor(ActiveGroupsArray.Num(),
			[this, &ActiveGroupsArray](int32 ActiveGroupIndex)
			{
				const uint32 GroupId = ActiveGroupsArray[ActiveGroupIndex];
				for (const int32 SoftBodyId : GetGroupActiveSoftBodies(GroupId))
				{
					SoftBodies[SoftBodyId].UpdatePreviousPositionsAndResetContact();
					SoftBodies[SoftBodyId].UpdateBounds();
				}
			});
		TArray<FSolverAABB3> SoftBodyBounds;
		SoftBodyBounds.SetNumUninitialized(SoftBodies.Num());
		for (int32 SoftBodyId = 0; SoftBodyId < SoftBodies.Num(); ++SoftBodyId)
		{
			SoftBodyBounds[SoftBodyId] = SoftBodies[SoftBodyId].Bounds;
		}
		bCollisionDetectionSuccess = true;
		for (const OffsetGeometricContactCollisionDetectionInitFunc& InitFunc : OffsetGeometricContactCollisionDetectionInits)
		{
			bCollisionDetectionSuccess = bCollisionDetectionSuccess && InitFunc(SoftBodyParticlesRanges, SoftBodyBounds, ParticleConservativeBounds, IsParticleInContact, Private::ParticleConservativeBoundRatio);
		}
		bRequiresCollisionDetection = false;
	}
}

void FDeformableEvolution::OffsetGeometricContactClampParticlePositions(const TArray<uint32>& ActiveGroupsArray, bool bUpdateRequiresCollisionDetection)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FDeformableEvolution_OffsetGeometricContactClampParticlePositions);
	if (Private::IsOffsetGeometricContactEnabled() && bCollisionDetectionSuccess)
	{
		std::atomic<int32> NumTotalClampedParticles{0};
		std::atomic<int32> NumTotalParticles{0};
		PhysicsParallelFor(ActiveGroupsArray.Num(),
			[this, &ActiveGroupsArray, &NumTotalParticles, &NumTotalClampedParticles](int32 ActiveGroupIndex)
			{
				const uint32 GroupId = ActiveGroupsArray[ActiveGroupIndex];
				for (const int32 SoftBodyId : GetGroupActiveSoftBodies(GroupId))
				{
					NumTotalClampedParticles.fetch_add(SoftBodies[SoftBodyId].ClampParticlePositions());
					NumTotalParticles.fetch_add(GetSoftBodyParticleNum(SoftBodyId));
				}
			});
		if (bUpdateRequiresCollisionDetection)
		{
			bRequiresCollisionDetection = NumTotalClampedParticles > UpdateCollisionThreshold * NumTotalParticles;
		}
	}
}

}
