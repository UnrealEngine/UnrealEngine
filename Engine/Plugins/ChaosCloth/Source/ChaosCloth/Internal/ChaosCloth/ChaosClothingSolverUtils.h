// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/Core.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Chaos/SoftsSimulationSpace.h"
#include "Containers/ArrayView.h"

#define UE_API CHAOSCLOTH_API

enum class EChaosClothingSimulationSolverFictitiousForcesModel : uint8;
struct FClothVertBoneData;

// Solver step code shared by the cloth solver and the unified deformable solver
namespace Chaos::ClothingSolverUtils
{
	/**
	 * Linear blend skinning of rest positions and normals into the solver local space.
	 * Bone map entries past the provided matrices are skinned in bind pose (skeleton mismatch).
	 */
	UE_API void SkinPhysicsMesh(
		const TArrayView<Softs::FSolverVec3>& OutPositions,
		const TArrayView<Softs::FSolverVec3>& OutNormals,
		const TConstArrayView<FVector3f>& Positions,
		const TConstArrayView<FVector3f>& Normals,
		const TConstArrayView<FClothVertBoneData>& BoneData,
		const TConstArrayView<int32>& BoneMap,
		const TConstArrayView<FMatrix44f>& RefToLocalMatrices,
		const FTransform3f& ComponentToLocalSpace,
		const TCHAR* DebugName);

	/** Square of p.ChaosCloth.Solver.MaxVelocity, or the numeric max when disabled. */
	UE_API Softs::FSolverReal GetMaxVelocitySquared();

	/** Fraction of the rotation reference bone velocity kept out of the pre-simulation rotation, from p.ChaosCloth.Solver.RemoveFakeCentripetalAcceleration. */
	UE_API Softs::FSolverReal GetReferenceVelocityScale();

	/** The solver's hitch compensating velocity scale, or 1 when p.ChaosCloth.Solver.UseVelocityScale is disabled. */
	UE_API FReal GetSolverVelocityScale(const FReal VelocityScale);

	/**
	 * Move a particle range into the new reference space and update its animation velocities.
	 * Velocities are rotated relative to ReferenceVelocity, and clamped relative to the animation when MaxVelocitySquared is not the numeric max.
	 */
	UE_API void ApplyPreSimulationTransform(
		Softs::FSolverParticlesRange& Particles,
		const TArrayView<Softs::FSolverVec3>& OldAnimationPositions,
		const TArrayView<Softs::FSolverVec3>& AnimationVelocities,
		const TConstArrayView<Softs::FSolverVec3>& AnimationPositions,
		const Softs::FSolverRigidTransform3& GroupSpaceTransform,
		const Softs::FSolverVec3& ReferenceVelocity,
		const Softs::FSolverVec3& DeltaLocalSpaceLocation,
		const Softs::FSolverReal DeltaTime,
		const Softs::FSolverReal MaxVelocitySquared,
		const int32 MinParallelBatchSize);

	/** Move a collision particle range into the new reference space. */
	UE_API void ApplyPreSimulationTransform(
		Softs::FSolverCollisionParticlesRange& CollisionParticles,
		const TArrayView<Softs::FSolverRigidTransform3>& OldCollisionTransforms,
		const Softs::FSolverRigidTransform3& GroupSpaceTransform,
		const Softs::FSolverVec3& DeltaLocalSpaceLocation);

	/** Interpolate the animation positions and normals for the current substep. */
	UE_API void PreSubstepInterpolation(
		const TArrayView<Softs::FSolverVec3>& InterpolatedAnimationPositions,
		const TArrayView<Softs::FSolverVec3>& InterpolatedAnimationNormals,
		const TConstArrayView<Softs::FSolverVec3>& AnimationPositions,
		const TConstArrayView<Softs::FSolverVec3>& OldAnimationPositions,
		const TConstArrayView<Softs::FSolverVec3>& AnimationNormals,
		const TConstArrayView<Softs::FSolverVec3>& OldAnimationNormals,
		const Softs::FSolverReal InterpolationAlpha,
		const int32 MinParallelBatchSize);

	/** Solver state read by CalculateReferenceVelocityScale. */
	struct FReferenceVelocityScaleSolverState
	{
		FVec3 OldLocalSpaceLocation = FVec3(0.);
		FReal OldLocalSpaceScale = 1.;
		FVec3 LocalSpaceLocation = FVec3(0.);
		FReal LocalSpaceScale = 1.;
		FRotation3 LocalSpaceRotation = FRotation3::Identity;
		Softs::FSolverReal DeltaTime = 0.f;
		FReal SolverVelocityScale = 1.;  // Delta time smoothing velocity scale, or 1 when disabled
		bool bBrokenAccelerationClampingToZero = false;
		bool bClampFictitiousAngularScale = false;  // PBD evolution applies the fictitious angular scale here, clamped to 2
	};

	/** Per group results of CalculateReferenceVelocityScale, in solver precision. */
	struct FReferenceVelocityScaleResult
	{
		Softs::FSolverRigidTransform3 PreSimulationTransform;
		Softs::FSolverVec3 FictitiousAngularVelocity;
		Softs::FSolverVec3 ReferenceSpaceLocation;
		Softs::FSolverVec3 AppliedReferenceSpaceVelocity;
		Softs::FSolverVec3 AppliedRotationBoneVelocity;
		Softs::FSolverVec3 AppliedReferenceSpaceAngularVelocity;
		Softs::FSolverVec3 OriginalReferenceSpaceVelocity;
		Softs::FSolverVec3 OriginalReferenceSpaceAngularVelocity;
	};

	/**
	 * Filter the change in reference space between two steps by the velocity scales and clamps.
	 * The reference bone provides the translation and pivot, the rotation reference bone the rotation and the velocity left out of the pre-simulation rotation.
	 */
	UE_API FReferenceVelocityScaleResult CalculateReferenceVelocityScale(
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
		EChaosClothingSimulationSolverFictitiousForcesModel FictitiousForcesModel);
} // namespace Chaos::ClothingSolverUtils

#undef UE_API
