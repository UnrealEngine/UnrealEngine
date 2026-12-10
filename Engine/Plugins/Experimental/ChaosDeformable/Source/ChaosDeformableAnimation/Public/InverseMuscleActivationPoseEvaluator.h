// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoneIndices.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationPose.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Matrix.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class UDeformableAsset;
struct FBoneContainer;
struct FCompactPose;
struct FInverseMuscleActivationExternalForce;
struct FManagedArrayCollection;

namespace UE::Chaos::Deformable
{
	/**
	 * Turns a compact pose into inverse muscle activation solver inputs and solves them: rig acquisition (shared across users of the same
	 * collection), collection to pose bone mapping, rest-to-pose skinning matrices, joint pivots, gravity and external forces, all in
	 * component space. FAnimNode_InverseMuscleActivation and the offline editor evaluation both run through this, so they produce the same numbers.
	 * Keeps per-instance scratch buffers and the solver warm start: use one instance per evaluating context.
	 */
	class FInverseMuscleActivationPoseEvaluator
	{
	public:
		/**
		 * Acquires the rig of a flesh model collection and resolves the output curve names (override, else prefix + collection curve name).
		 * Does nothing when the rig settings are unchanged; otherwise the bone mapping must be cached again.
		 */
		CHAOSDEFORMABLEANIMATION_API void RefreshRig(
			const UDeformableAsset* DeformableAsset,
			int32 ModelIndex,
			int32 CollectionLODIndex,
			bool bClampActivationToOne,
			bool bBakeIfMissing,
			const FString& CurveNamePrefix,
			const TMap<FName, FName>& CurveNameOverrides);

		/** Same as above for a flesh collection given directly; a null collection clears the rig. */
		CHAOSDEFORMABLEANIMATION_API void RefreshRig(
			const TSharedPtr<const FManagedArrayCollection>& Collection,
			bool bClampActivationToOne,
			bool bBakeIfMissing,
			const FString& CurveNamePrefix,
			const TMap<FName, FName>& CurveNameOverrides);

		/** Maps the collection bones onto the compact pose bones and caches their inverse reference pose component-space matrices. */
		CHAOSDEFORMABLEANIMATION_API void CacheBoneMapping(const FBoneContainer& RequiredBones);

		/** Returns true when the rig is valid and every enabled joint bone maps onto the pose. */
		bool IsReady() const
		{
			return Rig.IsValid() && bBonesValid;
		}

		/**
		 * Solves the activations holding Pose. Gravity and the World space external forces are rotated into component space by ComponentTransform.
		 * BoneMassScale scales the baked body weight only (not held masses). Returns false, with a one-time warning, when the solve fails.
		 */
		CHAOSDEFORMABLEANIMATION_API bool Evaluate(
			const FCompactPose& Pose,
			const FTransform& ComponentTransform,
			const FVector& Gravity,
			TConstArrayView<FInverseMuscleActivationExternalForce> ExternalForces,
			float BoneMassScale = 1.f,
			const ::Chaos::FInverseMuscleActivationSolveOptions& SolveOptions = ::Chaos::FInverseMuscleActivationSolveOptions(),
			::Chaos::FInverseMuscleActivationDiagnostics* OutDiagnostics = nullptr);

		/** Joints (by bone name) balanced as hinges about the normal of the parent-joint-distal plane, keyed to the distal bone (e.g. ulna_l -> hand_l). */
		void SetHingeJoints(const TMap<FName, FName>& InJointToDistalBone)
		{
			HingeJointDistalBone = InJointToDistalBone;
		}

		/** Drops the solver warm start, so the next Evaluate starts cold. */
		void ResetWarmStart()
		{
			PoseSolver.ResetWarmStart();
		}

		const ::Chaos::FInverseMuscleActivationRig* GetRig() const
		{
			return Rig.Get();
		}

		/** Output curve name per muscle, NAME_None when the muscle is not written. */
		TConstArrayView<FName> GetMuscleOutputCurveNames() const
		{
			return MuscleOutputCurveNames;
		}

		/** Raw per-muscle activations of the last Evaluate. */
		TConstArrayView<float> GetMuscleActivations() const
		{
			return PoseSolver.GetMuscleActivations();
		}

		/** Activation of the last Evaluate as written to the curve: clamped to [0, 1], or to [0, inf) when the rig is not clamped to one. */
		float GetCurveValue(int32 MuscleIndex) const
		{
			const float Activation = PoseSolver.GetMuscleActivations()[MuscleIndex];
			return bRigClampToOne ? FMath::Clamp(Activation, 0.f, 1.f) : FMath::Max(Activation, 0.f);
		}

		/** Solver inputs of the last Evaluate. */
		TConstArrayView<FMatrix44f> GetBoneRefToComponent() const
		{
			return BoneRefToComponent;
		}
		TConstArrayView<FVector3f> GetJointPivots() const
		{
			return JointPivots;
		}
		TConstArrayView<::Chaos::FInverseMuscleActivationPointForce> GetPointForces() const
		{
			return PointForces;
		}
		const FVector& GetComponentGravity() const
		{
			return ComponentGravity;
		}

	private:
		struct FResolvedForceBone
		{
			FName BoneName;
			FCompactPoseBoneIndex CompactIndex = FCompactPoseBoneIndex(INDEX_NONE);
			int32 CollectionBoneIndex = INDEX_NONE;
		};

		/** Resolves the external force bones when the force array or its bone names changed. */
		void ResolveExternalForceBones(const FBoneContainer& RequiredBones, TConstArrayView<FInverseMuscleActivationExternalForce> ExternalForces);

		TSharedPtr<const ::Chaos::FInverseMuscleActivationRig> Rig;
		TWeakPtr<const FManagedArrayCollection> RigSourceCollection;
		bool bRigClampToOne = true;
		bool bRigBakeIfMissing = true;

		TArray<FName> MuscleOutputCurveNames;
		// Muscles without an output curve are left out of the solve.
		TArray<bool> MuscleEnabled;
		TMap<FName, FName> HingeJointDistalBone;
		TArray<FVector3f> JointHingeAxis;

		/** Per collection bone: compact pose bone driving it (itself, or its closest mapped ancestor) and that bone's inverse reference pose component-space matrix. */
		TArray<FCompactPoseBoneIndex> CollectionBoneCompactIndex;
		TArray<FMatrix> CollectionBoneInvRefComponentMatrix;
		/** Per compact pose bone: collection bone it maps to directly, INDEX_NONE otherwise. */
		TArray<int32> CompactToCollectionBone;
		TArray<FResolvedForceBone> ResolvedForceBones;
		bool bBonesValid = false;

		// Per-frame scratch, reused across evaluations.
		TArray<FMatrix44f> BoneRefToComponent;
		TArray<FVector3f> JointPivots;
		TArray<::Chaos::FInverseMuscleActivationPointForce> PointForces;
		FVector ComponentGravity = FVector::ZeroVector;
		::Chaos::FInverseMuscleActivationPoseSolver PoseSolver;

		bool bWarnedMissingBones = false;
		bool bWarnedUnresolvedForceBone = false;
		bool bWarnedSolveFailed = false;
	};
} // namespace UE::Chaos::Deformable
