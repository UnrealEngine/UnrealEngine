// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

struct FManagedArrayCollection;

CHAOSDEFORMABLE_API DECLARE_LOG_CATEGORY_EXTERN(LogInverseMuscleActivation, Log, All);

namespace Chaos
{
	/**
	 * Collection schema written by the inverse muscle activation bake and read (optionally) by FInverseMuscleActivationRig::BuildFromCollection.
	 * The bake only has to write data that matches these names; when absent, the rig leaves the matching fields empty.
	 *
	 * Per streamline point (StreamlinePointGroupName, one element per FMuscleActivationFacade::StreamlinePointGroupName element, same order):
	 *   PointBoneIndicesAttributeName  TArray<int32>  TransformGroup bone indices influencing the point.
	 *   PointBoneWeightsAttributeName  TArray<float>  Matching linear blend skinning weights (expected to sum to 1).
	 * Per bone (FTransformCollection::TransformGroup):
	 *   BoneMassAttributeName          float          Dynamic (non-kinematic) mass attached to the bone. 0 for bones carrying no mass.
	 *   BoneRestCOMAttributeName       FVector3f      Rest-pose center of mass of that mass, in the same space as the rest "Vertex" positions.
	 * Per muscle (FMuscleActivationFacade::GroupName), authored by the InverseMuscleActivationJoints node:
	 *   MuscleOriginBoneAttributeName     int32  TransformGroup bone the muscle originates on; INDEX_NONE picks the origin vertex's dominant bone.
	 *   MuscleInsertionBoneAttributeName  int32  TransformGroup bone the muscle inserts on; INDEX_NONE picks the insertion vertex's dominant bone.
	 */
	struct FInverseMuscleActivationBakeSchema
	{
		inline static const FName StreamlinePointGroupName = FName("InverseMuscleActivationBakePoint");
		inline static const FName PointBoneIndicesAttributeName = FName("BoneIndices");
		inline static const FName PointBoneWeightsAttributeName = FName("BoneWeights");
		inline static const FName BoneMassAttributeName = FName("InverseMuscleActivationBoneMass");
		inline static const FName BoneRestCOMAttributeName = FName("InverseMuscleActivationBoneRestCOM");
		inline static const FName MuscleOriginBoneAttributeName = FName("InverseMuscleActivationOriginBone");
		inline static const FName MuscleInsertionBoneAttributeName = FName("InverseMuscleActivationInsertionBone");

		/**
		 * Adds the bake group and attributes to the collection (existing data is kept). The streamline point group is resized to match the
		 * muscle streamline point group so the bake can write one entry per streamline point.
		 */
		static CHAOSDEFORMABLE_API void DefineSchema(FManagedArrayCollection& Collection);

		/** Returns true when per streamline point skinning data is present and sized to the muscle streamline point group. */
		static CHAOSDEFORMABLE_API bool HasStreamlinePointSkinning(const FManagedArrayCollection& Collection);

		/** Returns true when per bone mass and rest center of mass are present on the TransformGroup. */
		static CHAOSDEFORMABLE_API bool HasBoneMass(const FManagedArrayCollection& Collection);
	};

	/**
	 * Immutable, thread-shareable topology for the inverse muscle activation solve (Han et al. 2024, section 6).
	 * Built once from a flesh rest collection; per-frame inputs (positions, pivots, torques) are supplied through FInverseMuscleActivationInput.
	 * All bone indices are collection TransformGroup indices.
	 */
	struct FInverseMuscleActivationRig
	{
		/** Largest torque-equilibrium system solved directly. 3 rows per joint, so 64 rows ~= 21 three-DOF joints. */
		static constexpr int32 MaxJointRows = 64;

		/** Bone with the strictly highest skin weight (first wins), shared by the rig build and the bone mass bake so both attribute a vertex to the same bone. */
		static int32 FindDominantBone(const TArray<int32>& BoneIndices, const TArray<float>& BoneWeights)
		{
			int32 DominantBone = INDEX_NONE;
			float BestWeight = -1.f;
			for (int32 LocalIdx = 0; LocalIdx < BoneIndices.Num(); ++LocalIdx)
			{
				const float Weight = BoneWeights.IsValidIndex(LocalIdx) ? BoneWeights[LocalIdx] : 0.f;
				if (Weight > BestWeight)
				{
					BestWeight = Weight;
					DominantBone = BoneIndices[LocalIdx];
				}
			}
			return DominantBone;
		}

		/** Static fiber to joint coupling: a joint the fiber transmits torque about. */
		struct FFiberJointCoupling
		{
			int32 JointIndex = INDEX_NONE;
			/** First of the fiber's FiberPointCount entries in FiberJointPointShares. */
			int32 ShareStart = INDEX_NONE;
		};

		int32 NumMuscles = 0;
		int32 NumFibers = 0;
		int32 NumJoints = 0;
		int32 NumBones = 0;
		int32 NumVertices = 0;
		/** Number of elements in the muscle streamline point group (the size of the posed point buffer the solve expects). */
		int32 NumStreamlinePoints = 0;
		/** Number of streamline points covered by the contiguous fiber point ranges (FiberPointStart/FiberPointCount). */
		int32 NumFiberPoints = 0;
		/** When true activations are bounded to [0,1], otherwise to [0,inf). */
		bool bClampToOne = true;

		// Per fiber streamline (flat across all muscles).
		TArray<int32> FiberMuscleIndex;     // Owning muscle per fiber.
		TArray<int32> FiberPointStart;      // Start index into the flat streamline point order (running cursor over contiguous fibers).
		TArray<int32> FiberPointCount;      // Number of points in the fiber polyline.
		TArray<float> FiberRestLength;      // A-pose streamline length per fiber.
		TArray<float> FiberWeight;          // Number of original streamlines this fiber stands for (1 unless the streamlines were reduced).
		TArray<float> FiberSigmaMax;        // Peak isometric tension per fiber (muscle tension * fiber weight / muscle weight).
		TArray<TArray<FFiberJointCoupling>> FiberJointCouplings;  // [fiber] -> coupled joints.
		/**
		 * Per coupling and fiber point: the share of the point that moves with the joint, i.e. its baked skinning weight on bones in the joint's
		 * subtree. When that skinning does not move the fiber ends like the muscle's origin/insertion bones (or is absent), the origin half of
		 * the fiber (by arc length) has the origin bone's share (0 or 1) and the insertion half the insertion bone's.
		 */
		TArray<float> FiberJointPointShares;

		// Per muscle.
		TArray<float> MuscleFiberWeight;    // Sum of the muscle's fiber weights.
		TArray<int32> MuscleOriginBone;     // Authored origin bone, else the dominant bone of the origin vertex. Limits the muscle to the joints it crosses.
		TArray<int32> MuscleInsertionBone;  // Authored insertion bone, else the dominant bone of the insertion vertex.
		TArray<FName> MuscleCurveName;      // Animation curve name per muscle (from MuscleActivationCurveName), NAME_None when unassigned.

		// Per enabled joint.
		TArray<int32> JointBoneIndices;             // TransformGroup bone index per enabled joint.
		TArray<TArray<int32>> JointDistalBones;     // Sorted TransformGroup bones in the joint's subtree (the joint bone included).
		TArray<TArray<int32>> JointDistalVertices;  // Vertices whose dominant bone is in the joint's subtree (vertex gravity path).

		// Per TransformGroup bone.
		TArray<FName> BoneName;
		TArray<int32> BoneParent;
		TArray<float> BoneMass;             // Baked; empty when the bake data is absent.
		TArray<FVector3f> BoneRestCOM;      // Baked; empty when the bake data is absent.

		// Per vertex.
		TArray<int32> VertexDominantBone;   // Dominant TransformGroup bone per vertex (INDEX_NONE if unbound).

		// Per streamline point.
		TArray<FVector3f> RestStreamlinePoints;               // Rest-space streamline points (MuscleStreamlinePoint group order).
		TArray<TArray<int32>> StreamlinePointBoneIndices;     // Baked; empty when the bake data is absent.
		TArray<TArray<float>> StreamlinePointBoneWeights;     // Baked; empty when the bake data is absent.

		/** Returns true when the rig has muscles, fibers and at least one joint within the solver cap. */
		bool IsValid() const
		{
			return NumMuscles > 0 && NumFibers > 0 && NumJoints > 0 && 3 * NumJoints <= MaxJointRows;
		}

		/** Returns true when the baked per bone mass/COM is available (required by ComputeGravityTorqueFromBones). */
		bool HasBoneMass() const
		{
			return NumBones > 0 && BoneMass.Num() == NumBones && BoneRestCOM.Num() == NumBones;
		}

		/** Returns true when the baked per streamline point skinning weights are available (required by SkinStreamlinePoints). */
		bool HasStreamlinePointSkinning() const
		{
			return NumStreamlinePoints > 0 && StreamlinePointBoneIndices.Num() == NumStreamlinePoints && StreamlinePointBoneWeights.Num() == NumStreamlinePoints;
		}

		/**
		 * Builds the rig from a flesh rest collection: muscle streamlines, fiber to muscle map, per fiber sigma_max and rest length,
		 * enabled joints (InverseDynamicsJointEnabled) and their distal bone/vertex sets, and the vertex dominant bone map.
		 * Optional bake data (FInverseMuscleActivationBakeSchema) is read when present. Returns false if the setup is incomplete.
		 */
		static CHAOSDEFORMABLE_API bool BuildFromCollection(const FManagedArrayCollection& Collection, bool bInClampToOne, FInverseMuscleActivationRig& OutRig);
	};

	/** Solver state carried between SolveInverseMuscleActivation calls of one evaluating context to warm start the next solve. */
	struct FInverseMuscleActivationWarmStart
	{
		/** Per fiber active set of the active set method: 0 = free, -1 = at 0, +1 = at the upper bound. */
		TArray<int8> FiberPinState;
		/** Per joint row multipliers of the dual Newton method. */
		TArray<double> JointLambda;
	};

	/** Per-frame inputs of the solve. All positions must be in the same space. */
	struct FInverseMuscleActivationInput
	{
		/** Posed streamline points, [Rig.NumStreamlinePoints] (at least Rig.NumFiberPoints). */
		TConstArrayView<FVector3f> StreamlinePoints;
		/** Joint pivots, [Rig.NumJoints]. */
		TConstArrayView<FVector3f> JointPivots;
		/** External torque (gravity plus any external loads) about each joint pivot that the muscles must cancel, [Rig.NumJoints]. */
		TConstArrayView<FVector3f> JointExternalTorque;
	};

	/** Experiment knobs of the solve. The defaults reproduce the authored rig exactly. */
	struct FInverseMuscleActivationSolveOptions
	{
		/** Scales the passive force-length tension of every fiber. */
		float PassiveScale = 1.f;
		/** Scales the peak isometric tension of every fiber (active and passive tension, and the activation cost). */
		float PeakTensionScale = 1.f;
		/** [Rig.NumMuscles] or empty (all enabled). Disabled muscles add neither active nor passive torque and get zero activation. */
		TConstArrayView<bool> MuscleEnabled;
		/** [Rig.NumJoints] or empty. A nonzero axis (pose space) makes the joint a hinge: only the torque about it is balanced. */
		TConstArrayView<FVector3f> JointHingeAxis;
	};

	/**
	 * Optional per-solve diagnostics, computed from the assembled system. Joint rows are 3 * Rig.NumJoints, joint major then axis.
	 * The torque-equilibrium constraint is ActiveTorque + PassiveTorque + ExternalTorque = 0, so Residual is what the muscles could not hold.
	 */
	struct FInverseMuscleActivationDiagnostics
	{
		TArray<double> ExternalTorque;
		TArray<double> PassiveTorque;
		/** W a. */
		TArray<double> ActiveTorque;
		/** Active torque with every fiber that pushes the row positive (negative) at activation 1, the others at 0. */
		TArray<double> MaxPositiveActiveTorque;
		TArray<double> MaxNegativeActiveTorque;
		TArray<double> Residual;
		/** [Rig.NumMuscles][rows] active torque of each muscle at activation 1, muscle major. */
		TArray<double> MuscleTorqueAtOne;
		/** Per fiber activation before the per muscle averaging. */
		TArray<double> FiberActivation;
		/** Per fiber current length over rest length (0 for degenerate fibers). */
		TArray<double> FiberNormalizedLength;
	};

	/**
	 * Gravity torque about each joint pivot from per vertex masses: sum over distal vertices with InvM > UE_SMALL_NUMBER of (X - Pivot) x (Gravity / InvM).
	 * Kinematic vertices (InvM == 0) are skipped. Matches the in-solver quasistatic RHS bit for bit.
	 */
	CHAOSDEFORMABLE_API void ComputeGravityTorqueFromVertices(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FVector3f> JointPivots,
		TConstArrayView<FVector3f> X,
		TConstArrayView<float> InvM,
		const FVector3f& Gravity,
		TArray<FVector3f>& OutJointTorque);

	/**
	 * Gravity torque about each joint pivot from baked per bone masses: sum over distal bones of (BoneCOM - Pivot) x (BoneMass * Gravity).
	 * BoneCOM is the posed center of mass per TransformGroup bone, [Rig.NumBones] (see ComputePosedBoneCOM). Outputs zeros without bake data.
	 */
	CHAOSDEFORMABLE_API void ComputeGravityTorqueFromBones(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FVector3f> JointPivots,
		TConstArrayView<FVector3f> BoneCOM,
		const FVector3f& Gravity,
		TArray<FVector3f>& OutJointTorque);

	/**
	 * Adds the torque of an external point force (e.g. a weight held in a hand) attached to BoneIndex to every joint whose subtree contains that bone:
	 * InOutJointTorque[j] += (ApplicationPoint - JointPivots[j]) x Force. Force and point are in the same space as the pivots.
	 */
	CHAOSDEFORMABLE_API void AddExternalPointForceTorque(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FVector3f> JointPivots,
		int32 BoneIndex,
		const FVector3f& Force,
		const FVector3f& ApplicationPoint,
		TArrayView<FVector3f> InOutJointTorque);

	/**
	 * Posed center of mass per bone from the baked rest COM: OutBoneCOM[b] = BoneRefToComponent[b].TransformPosition(BoneRestCOM[b]).
	 * BoneRefToComponent is indexed by TransformGroup bone (component-space bone transform * inverse ref-pose component-space transform,
	 * in UE row-vector order: InvRefPose * ComponentSpacePose). Bones without a matrix keep their rest COM.
	 */
	CHAOSDEFORMABLE_API void ComputePosedBoneCOM(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FMatrix44f> BoneRefToComponent,
		TArray<FVector3f>& OutBoneCOM);

	/**
	 * Linear blend skins rest streamline points with the baked per point weights:
	 * OutPoints[p] = sum_i w_i * BoneRefToComponent[b_i].TransformPosition(RestPoints[p]), normalized by the sum of the weights of valid influences.
	 * BoneRefToComponent is indexed by TransformGroup bone (see ComputePosedBoneCOM). Points without valid influences keep their rest position.
	 */
	CHAOSDEFORMABLE_API void SkinStreamlinePoints(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FVector3f> RestPoints,
		TConstArrayView<FMatrix44f> BoneRefToComponent,
		TArray<FVector3f>& OutPoints);

	/**
	 * Solves for the per-muscle activations that produce the joint torques needed to statically hold the pose:
	 * min 1/2 a^T Sigma_max a subject to W a + b = 0 and 0 <= a <= U (U = 1 when Rig.bClampToOne, else unbounded), via the Schur system plus a
	 * box-constrained active set; the per muscle activation is the mean of its fibers. OutMuscleActivations is [Rig.NumMuscles] and is not clamped.
	 * The method is picked by p.Chaos.Deformable.InverseMuscleActivation.Method. Thread-safe for distinct warm start states (the Schur matrix is a ~32 KB stack object).
	 * InOutWarmStart optionally keeps solver state between calls of one evaluating context, so the next solve starts from it
	 * (p.Chaos.Deformable.InverseMuscleActivation.WarmStart); mismatched sizes are reset, and it never changes the result.
	 * Options scales the passive and peak tensions; OutDiagnostics, when not null, receives the torque breakdown and per fiber state.
	 * Returns false, with OutMuscleActivations zeroed, when the rig is invalid or the inputs are undersized.
	 */
	CHAOSDEFORMABLE_API bool SolveInverseMuscleActivation(
		const FInverseMuscleActivationRig& Rig,
		const FInverseMuscleActivationInput& Input,
		TArray<float>& OutMuscleActivations,
		FInverseMuscleActivationWarmStart* InOutWarmStart = nullptr,
		const FInverseMuscleActivationSolveOptions& Options = FInverseMuscleActivationSolveOptions(),
		FInverseMuscleActivationDiagnostics* OutDiagnostics = nullptr);
} // namespace Chaos
