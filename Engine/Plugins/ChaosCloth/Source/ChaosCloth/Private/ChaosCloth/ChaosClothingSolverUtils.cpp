// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosCloth/ChaosClothingSolverUtils.h"
#include "ChaosCloth/ChaosClothingSimulationAccessoryMesh.h"
#include "ChaosCloth/ChaosClothingSimulationSolver.h"
#include "Chaos/SoftsSolverCollisionParticlesRange.h"
#include "Chaos/SoftsSolverParticlesRange.h"
#include "Chaos/Framework/Parallel.h"
#include "Algo/MaxElement.h"
#include "Async/ParallelFor.h"
#include "ClothVertBoneData.h"
#include "HAL/IConsoleManager.h"
#if INTEL_ISPC
#include "ChaosClothingSimulationSolver.ispc.generated.h"
#include "ChaosClothingSimulationMesh.ispc.generated.h"
#endif

namespace Chaos::ClothingSolverUtils
{
namespace Private
{
	static float MaxVelocity = 0.f;
	FAutoConsoleVariableRef CVarMaxVelocity(TEXT("p.ChaosCloth.Solver.MaxVelocity"), MaxVelocity, TEXT("Maximum relative velocity of the cloth particles relatively to their animated positions equivalent. 0 to disable."));

	// The rotation reference bone velocity is reference frame motion, not cloth motion, so the pre-simulation rotation should leave it alone
	static float RemoveFakeCentripetalAcceleration = 0.f;
	FAutoConsoleVariableRef CVarRemoveFakeCentripetalAcceleration(TEXT("p.ChaosCloth.Solver.RemoveFakeCentripetalAcceleration"), RemoveFakeCentripetalAcceleration, TEXT("Fraction of the rotation reference bone velocity kept out of the pre-simulation rotation of the cloth velocities. 0 (default) rotates all of it as before. 1 removes the fake centripetal acceleration that appears when the rotation reference bone turns while its translation direction does not, but also changes the result whenever it turns while translating. Values in between blend."));

	static bool bUseVelocityScale = true;
	FAutoConsoleVariableRef CVarUseVelocityScale(TEXT("p.ChaosCloth.Solver.UseVelocityScale"), bUseVelocityScale, TEXT("Use the velocity scale to compensate for clamping to MaxPhysicsDelta, in order to avoid miscalculating velocities during hitches."));

	// Inline function used to force the unrolling of the skinning loop, LWC: note skinning is all done in float to match the asset data type
	FORCEINLINE static void AddInfluence(FVector3f& OutPosition, FVector3f& OutNormal, const FVector3f& RefParticle, const FVector3f& RefNormal, const FMatrix44f& BoneMatrix, const float Weight)
	{
		OutPosition += BoneMatrix.TransformPosition(RefParticle) * Weight;
		OutNormal += BoneMatrix.TransformVector(RefNormal) * Weight;
	}
}

Softs::FSolverReal GetMaxVelocitySquared()
{
	return (Private::MaxVelocity > 0.f) ? FMath::Square((Softs::FSolverReal)Private::MaxVelocity) : TNumericLimits<Softs::FSolverReal>::Max();
}

Softs::FSolverReal GetReferenceVelocityScale()
{
	return FMath::Clamp((Softs::FSolverReal)Private::RemoveFakeCentripetalAcceleration, (Softs::FSolverReal)0.f, (Softs::FSolverReal)1.f);
}

FReal GetSolverVelocityScale(const FReal VelocityScale)
{
	return Private::bUseVelocityScale ? VelocityScale : (FReal)1.;
}

void SkinPhysicsMesh(
	const TArrayView<Softs::FSolverVec3>& OutPositions,
	const TArrayView<Softs::FSolverVec3>& OutNormals,
	const TConstArrayView<FVector3f>& Positions,
	const TConstArrayView<FVector3f>& Normals,
	const TConstArrayView<FClothVertBoneData>& BoneData,
	const TConstArrayView<int32>& BoneMapView,
	const TConstArrayView<FMatrix44f>& SourceRefToLocalMatrices,
	const FTransform3f& ComponentToLocalSpace,
	const TCHAR* DebugName)
{
	using Softs::FSolverVec3;

	// A bone map built against another skeleton than the one providing the matrices reads past them, so pad with identity (bind pose) instead
	TArray<FMatrix44f> PaddedRefToLocalMatrices;
	const int32 MaxBoneMatrixIndex = BoneMapView.IsEmpty() ? INDEX_NONE : *Algo::MaxElement(BoneMapView);
	if (!ensureMsgf(MaxBoneMatrixIndex < SourceRefToLocalMatrices.Num(),
		TEXT("Simulation mesh [%s] needs %d bone matrices but only %d are provided, likely a skeleton mismatch. Missing bones are skinned in bind pose."),
		DebugName, MaxBoneMatrixIndex + 1, SourceRefToLocalMatrices.Num()))
	{
		PaddedRefToLocalMatrices.Init(FMatrix44f::Identity, MaxBoneMatrixIndex + 1);
		for (int32 MatrixIndex = 0; MatrixIndex < SourceRefToLocalMatrices.Num(); ++MatrixIndex)
		{
			PaddedRefToLocalMatrices[MatrixIndex] = SourceRefToLocalMatrices[MatrixIndex];
		}
	}

	const int32* const RESTRICT BoneMap = BoneMapView.GetData();
	const FMatrix44f* const RESTRICT RefToLocalMatrices = PaddedRefToLocalMatrices.IsEmpty() ? SourceRefToLocalMatrices.GetData() : PaddedRefToLocalMatrices.GetData();

	const uint32 NumPoints = Positions.Num();
	check(NumPoints == OutPositions.Num());
	check(NumPoints == OutNormals.Num());

#if INTEL_ISPC
	if (bChaos_SkinPhysicsMesh_ISPC_Enabled)
	{
		ispc::SkinPhysicsMesh(
			(ispc::FVector3f*)OutPositions.GetData(),
			(ispc::FVector3f*)OutNormals.GetData(),
			(ispc::FVector3f*)Positions.GetData(),
			(ispc::FVector3f*)Normals.GetData(),
			(ispc::FClothVertBoneData*)BoneData.GetData(),
			BoneMap,
			(ispc::FMatrix44f*)RefToLocalMatrices,
			(ispc::FTransform3f&)ComponentToLocalSpace,
			NumPoints);
	}
	else
#endif
	{
		static const uint32 MinParallelVertices = 500;  // 500 seems to be the lowest threshold still giving gains even on profiled assets that are only using a small number of influences

		ParallelFor(NumPoints, [&BoneData, &Positions, &Normals, &ComponentToLocalSpace, BoneMap, RefToLocalMatrices, &OutPositions, &OutNormals](uint32 VertIndex)
		{
			const uint16* const RESTRICT BoneIndices = BoneData[VertIndex].BoneIndices;
			const float* const RESTRICT BoneWeights = BoneData[VertIndex].BoneWeights;

			// WARNING - HORRIBLE UNROLLED LOOP + JUMP TABLE BELOW
			// done this way because this is a pretty tight and performance critical loop. essentially
			// rather than checking each influence we can just jump into this switch and fall through
			// everything to compose the final skinned data
			const FVector3f& RefParticle = Positions[VertIndex];
			const FVector3f& RefNormal = Normals[VertIndex];

			FVector3f Position(ForceInitToZero);
			FVector3f Normal(ForceInitToZero);
			switch (BoneData[VertIndex].NumInfluences)
			{
			default:  // Intentional fall through
			case 12: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[11]]], BoneWeights[11]);  // Intentional fall through
			case 11: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[10]]], BoneWeights[10]);  // Intentional fall through
			case 10: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 9]]], BoneWeights[ 9]);  // Intentional fall through
			case  9: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 8]]], BoneWeights[ 8]);  // Intentional fall through
			case  8: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 7]]], BoneWeights[ 7]);  // Intentional fall through
			case  7: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 6]]], BoneWeights[ 6]);  // Intentional fall through
			case  6: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 5]]], BoneWeights[ 5]);  // Intentional fall through
			case  5: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 4]]], BoneWeights[ 4]);  // Intentional fall through
			case  4: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 3]]], BoneWeights[ 3]);  // Intentional fall through
			case  3: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 2]]], BoneWeights[ 2]);  // Intentional fall through
			case  2: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 1]]], BoneWeights[ 1]);  // Intentional fall through
			case  1: Private::AddInfluence(Position, Normal, RefParticle, RefNormal, RefToLocalMatrices[BoneMap[BoneIndices[ 0]]], BoneWeights[ 0]);  // Intentional fall through
			case  0: break;
			}

			OutPositions[VertIndex] = FSolverVec3(ComponentToLocalSpace.TransformPosition(Position));
			OutNormals[VertIndex] = FSolverVec3(ComponentToLocalSpace.TransformVector(Normal).GetSafeNormal());

		}, NumPoints > MinParallelVertices ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);
	}
}

void ApplyPreSimulationTransform(
	Softs::FSolverParticlesRange& Particles,
	const TArrayView<Softs::FSolverVec3>& OldAnimationPositions,
	const TArrayView<Softs::FSolverVec3>& AnimationVelocities,
	const TConstArrayView<Softs::FSolverVec3>& AnimationPositions,
	const Softs::FSolverRigidTransform3& GroupSpaceTransform,
	const Softs::FSolverVec3& ReferenceVelocity,
	const Softs::FSolverVec3& DeltaLocalSpaceLocation,
	const Softs::FSolverReal DeltaTime,
	const Softs::FSolverReal MaxVelocitySquared,
	const int32 MinParallelBatchSize)
{
	using Softs::FSolverReal;
	using Softs::FSolverVec3;

#if INTEL_ISPC
	// The kernels divide by the delta time, zero delta time steps take the scalar path
	if (bRealTypeCompatibleWithISPC && bChaos_PreSimulationTransforms_ISPC_Enabled && DeltaTime > (FSolverReal)0.)  // TODO: Make the ISPC works with both Single and Double depending on the FSolverReal type
	{
		if (MaxVelocitySquared == TNumericLimits<FSolverReal>::Max())
		{
			ispc::ApplyPreSimulationTransform(
				(ispc::FVector4f*)Particles.GetPAndInvM().GetData(),
				(ispc::FVector3f*)Particles.GetV().GetData(),
				(ispc::FVector3f*)Particles.XArray().GetData(),
				(ispc::FVector3f*)OldAnimationPositions.GetData(),
				(ispc::FVector3f*)AnimationVelocities.GetData(),
				Particles.GetInvM().GetData(),
				(const ispc::FVector3f*)AnimationPositions.GetData(),
				(const ispc::FTransform3f&)GroupSpaceTransform,
				(const ispc::FVector3f&)ReferenceVelocity,
				(const ispc::FVector3f&)DeltaLocalSpaceLocation,
				DeltaTime,
				Particles.GetRangeSize());
		}
		else
		{
			ispc::ApplyPreSimulationTransformAndClampVelocity(
				(ispc::FVector4f*)Particles.GetPAndInvM().GetData(),
				(ispc::FVector3f*)Particles.GetV().GetData(),
				(ispc::FVector3f*)Particles.XArray().GetData(),
				(ispc::FVector3f*)OldAnimationPositions.GetData(),
				(ispc::FVector3f*)AnimationVelocities.GetData(),
				Particles.GetInvM().GetData(),
				(const ispc::FVector3f*)AnimationPositions.GetData(),
				(const ispc::FTransform3f&)GroupSpaceTransform,
				(const ispc::FVector3f&)ReferenceVelocity,
				(ispc::FVector3f&)DeltaLocalSpaceLocation,
				DeltaTime,
				Particles.GetRangeSize(),
				MaxVelocitySquared);
		}
	}
	else
#endif
	{
		PhysicsParallelFor(Particles.GetRangeSize(),
			[&Particles, &GroupSpaceTransform, &ReferenceVelocity, &OldAnimationPositions, &AnimationVelocities, &AnimationPositions, &DeltaLocalSpaceLocation, DeltaTime, MaxVelocitySquared](int32 Index)
			{
				// Update initial state for particles
				Particles.P(Index) = Particles.X(Index) = GroupSpaceTransform.TransformPositionNoScale(Particles.X(Index)) - DeltaLocalSpaceLocation;
				Particles.V(Index) = GroupSpaceTransform.TransformVector(Particles.V(Index) - ReferenceVelocity) + ReferenceVelocity;

				// Copy InvM over to PAndInvM
				Particles.PAndInvM(Index).InvM = Particles.InvM(Index);

				// Update anim initial state (target updated by skinning)
				OldAnimationPositions[Index] = GroupSpaceTransform.TransformPositionNoScale(OldAnimationPositions[Index]) - DeltaLocalSpaceLocation;

				// Update Animation velocities
				AnimationVelocities[Index] = DeltaTime > (FSolverReal)0. ? (AnimationPositions[Index] - OldAnimationPositions[Index]) / DeltaTime : FSolverVec3(0.);

				// Clamp relative velocity
				const FSolverVec3 RelVelocity = Particles.V(Index) - AnimationVelocities[Index];
				const FSolverReal RelVelocitySquaredLength = RelVelocity.SquaredLength();
				if (RelVelocitySquaredLength > MaxVelocitySquared)
				{
					Particles.V(Index) = AnimationVelocities[Index] + RelVelocity * FMath::Sqrt(MaxVelocitySquared / RelVelocitySquaredLength);
				}
			}, Particles.GetRangeSize() < MinParallelBatchSize);
	}
}

void ApplyPreSimulationTransform(
	Softs::FSolverCollisionParticlesRange& CollisionParticles,
	const TArrayView<Softs::FSolverRigidTransform3>& OldCollisionTransforms,
	const Softs::FSolverRigidTransform3& GroupSpaceTransform,
	const Softs::FSolverVec3& DeltaLocalSpaceLocation)
{
	for (int32 Index = 0; Index < CollisionParticles.GetRangeSize(); ++Index)
	{
		// Update initial state for collisions
		OldCollisionTransforms[Index] = OldCollisionTransforms[Index] * GroupSpaceTransform;
		OldCollisionTransforms[Index].AddToTranslation(-DeltaLocalSpaceLocation);
		CollisionParticles.X(Index) = OldCollisionTransforms[Index].GetTranslation();
		CollisionParticles.SetR(Index, OldCollisionTransforms[Index].GetRotation());
	}
}

void PreSubstepInterpolation(
	const TArrayView<Softs::FSolverVec3>& InterpolatedAnimationPositions,
	const TArrayView<Softs::FSolverVec3>& InterpolatedAnimationNormals,
	const TConstArrayView<Softs::FSolverVec3>& AnimationPositions,
	const TConstArrayView<Softs::FSolverVec3>& OldAnimationPositions,
	const TConstArrayView<Softs::FSolverVec3>& AnimationNormals,
	const TConstArrayView<Softs::FSolverVec3>& OldAnimationNormals,
	const Softs::FSolverReal InterpolationAlpha,
	const int32 MinParallelBatchSize)
{
	const int32 NumParticles = InterpolatedAnimationPositions.Num();
#if INTEL_ISPC
	if (bRealTypeCompatibleWithISPC && bChaos_PreSubstepInterpolation_ISPC_Enabled)  // TODO: Make the ISPC works with both Single and Double depending on the FSolverReal type
	{
		ispc::PreSubstepInterpolation(
			(ispc::FVector3f*)InterpolatedAnimationPositions.GetData(),
			(ispc::FVector3f*)InterpolatedAnimationNormals.GetData(),
			(const ispc::FVector3f*)AnimationPositions.GetData(),
			(const ispc::FVector3f*)OldAnimationPositions.GetData(),
			(const ispc::FVector3f*)AnimationNormals.GetData(),
			(const ispc::FVector3f*)OldAnimationNormals.GetData(),
			InterpolationAlpha,
			0,
			NumParticles);
	}
	else
#endif
	{
		PhysicsParallelFor(NumParticles,
			[&InterpolatedAnimationPositions, &InterpolatedAnimationNormals, &AnimationPositions,
			&OldAnimationPositions, &AnimationNormals, &OldAnimationNormals, InterpolationAlpha](int32 Index)
			{
				InterpolatedAnimationPositions[Index] = InterpolationAlpha * AnimationPositions[Index] + ((Softs::FSolverReal)1. - InterpolationAlpha) * OldAnimationPositions[Index];
				InterpolatedAnimationNormals[Index] = (InterpolationAlpha * AnimationNormals[Index] + ((Softs::FSolverReal)1. - InterpolationAlpha) * OldAnimationNormals[Index]).GetSafeNormal();
			}, NumParticles < MinParallelBatchSize);
	}
}

FReferenceVelocityScaleResult CalculateReferenceVelocityScale(
	const FReferenceVelocityScaleSolverState& SolverState,
	const FRigidTransform3& OldReferenceBoneTransform,
	const FRigidTransform3& OldRotationReferenceBoneTransform,
	const FRigidTransform3& ReferenceBoneTransform,
	const FRigidTransform3& RotationReferenceBoneTransform,
	TVec3<FReal>& InOutAppliedReferenceVelocity,
	TVec3<FReal>& InOutAppliedRotationBoneVelocity,
	TVec3<FReal>& InOutAppliedReferenceAngularVelocity,
	const EChaosSoftsSimulationSpace VelocityScaleSpace,
	const TVec3<FRealSingle>& LinearVelocityScale,
	const TVec3<FRealSingle>& MaxLinearVelocity,
	const TVec3<FRealSingle>& MaxLinearAcceleration,
	FRealSingle AngularVelocityScale,
	FRealSingle MaxAngularVelocity,
	FRealSingle MaxAngularAcceleration,
	FRealSingle FictitiousAngularScale,
	FRealSingle MaxVelocityScale,
	EChaosClothingSimulationSolverFictitiousForcesModel FictitiousForcesModel)
{
	using EFictitiousForcesModel = EChaosClothingSimulationSolverFictitiousForcesModel;
	using Softs::FSolverReal;
	using Softs::FSolverVec3;

	const Softs::FSolverReal DeltaTime = SolverState.DeltaTime;
	const FReal LocalSpaceScale = SolverState.LocalSpaceScale;
	const FRotation3& LocalSpaceRotation = SolverState.LocalSpaceRotation;

	const FRigidTransform3 OldReferenceSpaceTransform(OldReferenceBoneTransform.GetTranslation(), OldRotationReferenceBoneTransform.GetRotation());
	const FRigidTransform3 ReferenceSpaceTransform(ReferenceBoneTransform.GetTranslation(), RotationReferenceBoneTransform.GetRotation());

	FRigidTransform3 OldRootBoneLocalTransform = OldReferenceSpaceTransform;
	OldRootBoneLocalTransform.AddToTranslation(-SolverState.OldLocalSpaceLocation);
	check(SolverState.OldLocalSpaceScale > UE_SMALL_NUMBER);
	const FReal OldLocalSpaceScaleInv = 1. / SolverState.OldLocalSpaceScale;
	OldRootBoneLocalTransform.ScaleTranslation(OldLocalSpaceScaleInv);

	const FVec3 OldAppliedReferenceVelocity(InOutAppliedReferenceVelocity); // In world space
	const FVec3 OldAppliedReferenceAngularVelocity(InOutAppliedReferenceAngularVelocity); // In world space

	const FReal SolverVelocityScale = SolverState.SolverVelocityScale;

	auto CalculateClampedVelocityScale = [MaxVelocityScale, SolverVelocityScale](FRealSingle InVelocityScale)
	{
		FReal CombinedVelocityScale = SolverVelocityScale * InVelocityScale;
		if (CombinedVelocityScale <= FMath::Min((FReal)1., (FReal)MaxVelocityScale))
		{
			// When combined velocity scale is <= 1 (or smaller max velocity scale), just use it.
			return CombinedVelocityScale;
		}
		// Otherwise, clamp SolverVelocityScale (what's calculated when doing delta time smoothing) to 1, and apply MaxVelocityScale clamp on the user supplied value.
		return FMath::Clamp(SolverVelocityScale, (FReal)0., (FReal)1.) * FMath::Clamp(InVelocityScale, (FReal)0., (FReal)MaxVelocityScale);
	};

	// Calculate deltas
	const FRotation3 OldReferenceSpaceRotationInverse = OldReferenceSpaceTransform.GetRotation().Inverse();
	const FVec3 WorldDeltaTranslation = FRigidTransform3::SubtractTranslations(ReferenceSpaceTransform, OldReferenceSpaceTransform);
	const FRotation3 FullDeltaRotationQ = OldReferenceSpaceRotationInverse * ReferenceSpaceTransform.GetRotation();
	FReal FullDeltaAngle = FullDeltaRotationQ.GetAngle();
	const FVec3 FullAxis = FullDeltaRotationQ.GetRotationAxis();
	if (FullDeltaAngle > (FReal)PI)
	{
		FullDeltaAngle -= (FReal)2. * (FReal)PI;
	}
	const FVec3 FullDeltaRotation = FullDeltaAngle * FullAxis;

	// Choose which space to do linear velocity scale and clamp calculations based on VelocityScaleSpace
	FRotation3 VelocityScaleSpaceToOldRefSpace;
	FRotation3 WorldToVelocityScaleSpace;
	switch (VelocityScaleSpace)
	{
	case EChaosSoftsSimulationSpace::WorldSpace:
		VelocityScaleSpaceToOldRefSpace = OldReferenceSpaceRotationInverse;
		WorldToVelocityScaleSpace = FRotation3::Identity;
		break;
	case EChaosSoftsSimulationSpace::ComponentSpace:
		VelocityScaleSpaceToOldRefSpace = OldReferenceSpaceRotationInverse * LocalSpaceRotation;
		WorldToVelocityScaleSpace = LocalSpaceRotation.Inverse();
		break;
	case EChaosSoftsSimulationSpace::ReferenceBoneSpace:
	default:
		VelocityScaleSpaceToOldRefSpace = FRotation3::Identity;
		WorldToVelocityScaleSpace = OldReferenceSpaceRotationInverse;
		break;
	}
	const FVec3 VelocityScaleSpaceDeltaTranslation = WorldToVelocityScaleSpace * WorldDeltaTranslation;

	// Apply linear velocity scale.
	const FVec3 LinearRatio = FVec3(
		CalculateClampedVelocityScale(LinearVelocityScale[0]),
		CalculateClampedVelocityScale(LinearVelocityScale[1]),
		CalculateClampedVelocityScale(LinearVelocityScale[2]));

	FVec3 AppliedDeltaTranslation = LinearRatio * VelocityScaleSpaceDeltaTranslation;

	const FVec3 WorldDeltaRotationBoneTranslation = FRigidTransform3::SubtractTranslations(RotationReferenceBoneTransform, OldRotationReferenceBoneTransform);
	const FVec3 VelocityScaleSpaceDeltaRotationBoneTranslation = WorldToVelocityScaleSpace * WorldDeltaRotationBoneTranslation;

	// Apply angular velocity scale
	const FReal AngularRatio = CalculateClampedVelocityScale(AngularVelocityScale);
	FVec3 AppliedDeltaRotation = AngularRatio * FullDeltaRotation;

	// Apply clamps (since we're ultimately just modifying a single transform, remove accelerations from the velocity first, then clamp velocities).
	if (DeltaTime > 0.f)
	{
		FVec3 AppliedAngularVelocity = AppliedDeltaRotation / DeltaTime;

		// Clamp a velocity scale space velocity by the linear acceleration and velocity limits, against its previous world space value
		auto ClampAppliedLinearVelocity = [DeltaTime, LocalSpaceScale, &MaxLinearAcceleration, &MaxLinearVelocity, &WorldToVelocityScaleSpace](FVec3 AppliedVelocity, const FVec3& OldAppliedWorldVelocity)
		{
			if (MaxLinearAcceleration != TVec3<FRealSingle>(TNumericLimits<FRealSingle>::Max()))
			{
				const FVec3 OldScaledVelocity = WorldToVelocityScaleSpace * OldAppliedWorldVelocity;
				const FVec3 ScaledAccelerationTimesDt = AppliedVelocity - OldScaledVelocity;
				for (int32 Index = 0; Index < 3; ++Index)
				{
					if (MaxLinearAcceleration[Index] != TNumericLimits<FRealSingle>::Max() && MaxLinearAcceleration[Index] >= 0.f
						&& FMath::Abs(ScaledAccelerationTimesDt[Index]) > (FReal)(MaxLinearAcceleration[Index] * DeltaTime * LocalSpaceScale))
					{
						AppliedVelocity[Index] = OldScaledVelocity[Index] + FMath::Sign(ScaledAccelerationTimesDt[Index]) * (FReal)(MaxLinearAcceleration[Index] * DeltaTime * LocalSpaceScale);
					}
				}
			}
			if (MaxLinearVelocity != TVec3<FRealSingle>(TNumericLimits<FRealSingle>::Max()))
			{
				for (int32 Index = 0; Index < 3; ++Index)
				{
					if (MaxLinearVelocity[Index] != TNumericLimits<FRealSingle>::Max() && MaxLinearVelocity[Index] >= 0.f &&
						FMath::Abs(AppliedVelocity[Index]) > (FReal)MaxLinearVelocity[Index] * LocalSpaceScale)
					{
						AppliedVelocity[Index] = FMath::Sign(AppliedVelocity[Index]) * (FReal)MaxLinearVelocity[Index] * LocalSpaceScale;
					}
				}
			}
			return AppliedVelocity;
		};

		FVec3 AppliedLinearVelocity = ClampAppliedLinearVelocity(AppliedDeltaTranslation / DeltaTime, OldAppliedReferenceVelocity);

		// Same scale and clamps as the reference velocity, then never more than the reference velocity on any axis
		FVec3 ScaledRotationBoneVelocity = ClampAppliedLinearVelocity(LinearRatio * VelocityScaleSpaceDeltaRotationBoneTranslation / DeltaTime, InOutAppliedRotationBoneVelocity);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			ScaledRotationBoneVelocity[Index] = FMath::Clamp(ScaledRotationBoneVelocity[Index], FMath::Min((FReal)0., AppliedLinearVelocity[Index]), FMath::Max((FReal)0., AppliedLinearVelocity[Index]));
		}
		InOutAppliedRotationBoneVelocity = WorldToVelocityScaleSpace.Inverse() * ScaledRotationBoneVelocity;

		// Temporary cvar to return to previous broken behavior where previous reference velocity wasn't stored.
		if (!SolverState.bBrokenAccelerationClampingToZero)
		{
			// Only update old reference velocity when ticking.
			switch (VelocityScaleSpace)
			{
			case EChaosSoftsSimulationSpace::WorldSpace:
				InOutAppliedReferenceVelocity = AppliedLinearVelocity;
				break;
			case EChaosSoftsSimulationSpace::ComponentSpace:
				InOutAppliedReferenceVelocity = LocalSpaceRotation.RotateVector(AppliedLinearVelocity);
				break;
			case EChaosSoftsSimulationSpace::ReferenceBoneSpace:
			default:
				InOutAppliedReferenceVelocity = OldReferenceSpaceTransform.GetRotation().RotateVector(AppliedLinearVelocity);
				break;
			}
		}

		AppliedDeltaTranslation = AppliedLinearVelocity * DeltaTime;

		// Apply angular acceleration clamping
		if (MaxAngularAcceleration != TNumericLimits<FRealSingle>::Max() && MaxAngularAcceleration >= 0.f)
		{
			const FVec3 OldScaledAngularVelocity = OldAppliedReferenceAngularVelocity;
			const FVec3 ScaledReferenceSpaceAngularAccelerationTimesDt = AppliedAngularVelocity - OldScaledAngularVelocity;
			const FReal LenSq = ScaledReferenceSpaceAngularAccelerationTimesDt.SquaredLength();
			if (LenSq > FMath::Square(MaxAngularAcceleration * DeltaTime))
			{
				const FReal Scale = MaxAngularAcceleration * DeltaTime * FMath::InvSqrt(LenSq);
				AppliedAngularVelocity = OldScaledAngularVelocity + Scale * ScaledReferenceSpaceAngularAccelerationTimesDt;
			}
		}
		// Apply angular velocity clamping
		if (MaxAngularVelocity != TNumericLimits<FRealSingle>::Max() && MaxAngularVelocity >= 0.f)
		{
			const FReal LenSq = AppliedAngularVelocity.SquaredLength();
			if (LenSq > FMath::Square(MaxAngularVelocity))
			{
				const FReal Scale = MaxAngularVelocity * FMath::InvSqrt(LenSq);
				AppliedAngularVelocity *= Scale;
			}
		}
		// Only update old reference velocity when ticking.
		InOutAppliedReferenceAngularVelocity = AppliedAngularVelocity;

		AppliedDeltaRotation = AppliedAngularVelocity * DeltaTime;
	}

	check(LocalSpaceScale > UE_SMALL_NUMBER);
	const FReal LocalSpaceScaleInv = 1. / LocalSpaceScale;
	const FVec3 DeltaPosition = VelocityScaleSpaceToOldRefSpace * (LocalSpaceScaleInv * (VelocityScaleSpaceDeltaTranslation - AppliedDeltaTranslation));
	const FVec3 DeltaRotation = FullDeltaRotation - AppliedDeltaRotation;
	const FReal DeltaAngle = DeltaRotation.Length();
	const FVec3 Axis = DeltaAngle > UE_KINDA_SMALL_NUMBER ? DeltaRotation / DeltaAngle : FVec3::XAxisVector;

	const UE::Math::TQuat<FReal> DeltaRotationQuat(Axis, DeltaAngle);

	FReferenceVelocityScaleResult Result;

	// Transform points back into the previous frame of reference before applying the adjusted deltas
	const FRigidTransform3 PreSimulationTransform = OldRootBoneLocalTransform.Inverse() * FRigidTransform3(DeltaPosition, DeltaRotationQuat) * OldRootBoneLocalTransform;
	Result.PreSimulationTransform = Softs::FSolverRigidTransform3(  // Store the delta in solver precision, no need for LWC here
		Softs::FSolverVec3(PreSimulationTransform.GetTranslation()),
		Softs::FSolverRotation3(PreSimulationTransform.GetRotation()));

	// Fictitious angular scale only applied for PBDEvolution. It's applied by ExternalForces for Evolution.
	const FReal AppliedFictitiousAngularScale = (FictitiousForcesModel == EFictitiousForcesModel::None) ? (FReal)0.f : (SolverState.bClampFictitiousAngularScale ? FMath::Min((FReal)2., (FReal)FictitiousAngularScale) : (FReal)1.);

	FVec3 FictitiousAngularDisplacement;
	switch (FictitiousForcesModel)
	{
	default:
	case EFictitiousForcesModel::None:
		FictitiousAngularDisplacement = FVec3(0);
		break;
	case EFictitiousForcesModel::Legacy:
		FictitiousAngularDisplacement = ReferenceSpaceTransform.TransformVector(DeltaRotation) * AppliedFictitiousAngularScale;
		break;
	case EFictitiousForcesModel::AppliedScale:
		FictitiousAngularDisplacement = ReferenceSpaceTransform.TransformVector(AppliedDeltaRotation) * AppliedFictitiousAngularScale;
		break;
	case EFictitiousForcesModel::FullScale:
		FictitiousAngularDisplacement = ReferenceSpaceTransform.TransformVector(FullDeltaRotation) * AppliedFictitiousAngularScale;
		break;
	}

	// Save the reference bone relative angular velocity for calculating the fictitious forces
	const bool bHasNonZeroDeltaTime = (DeltaTime > (FSolverReal)0.f);
	Result.FictitiousAngularVelocity = bHasNonZeroDeltaTime ? FSolverVec3(FictitiousAngularDisplacement) / DeltaTime : FSolverVec3(0.f);
	Result.ReferenceSpaceLocation = LocalSpaceScaleInv * (ReferenceSpaceTransform.GetLocation() - SolverState.LocalSpaceLocation);
	Result.AppliedReferenceSpaceVelocity = bHasNonZeroDeltaTime ? FSolverVec3(LocalSpaceScaleInv * InOutAppliedReferenceVelocity) : FSolverVec3(0.f);
	Result.AppliedRotationBoneVelocity = bHasNonZeroDeltaTime ? FSolverVec3(LocalSpaceScaleInv * InOutAppliedRotationBoneVelocity) : FSolverVec3(0.f);
	Result.AppliedReferenceSpaceAngularVelocity = bHasNonZeroDeltaTime ? FSolverVec3(InOutAppliedReferenceAngularVelocity) : FSolverVec3(0.f);
	Result.OriginalReferenceSpaceVelocity = bHasNonZeroDeltaTime ? FSolverVec3(LocalSpaceScaleInv * WorldDeltaTranslation / DeltaTime) : FSolverVec3(0.f);
	Result.OriginalReferenceSpaceAngularVelocity = bHasNonZeroDeltaTime ? FSolverVec3(FullDeltaRotation / DeltaTime) : FSolverVec3(0.f);
	return Result;
}
} // namespace Chaos::ClothingSolverUtils
