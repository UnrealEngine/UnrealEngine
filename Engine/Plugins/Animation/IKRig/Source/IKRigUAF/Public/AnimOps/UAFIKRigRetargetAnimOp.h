// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOps/UAFRetargetMethodDesc.h"
#include "UAF/Attributes/AttributeNamedSet.h"
#include "UAF/Attributes/AttributeTypedSet.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/IKRetargetProfile.h"

#include "UAFIKRigRetargetAnimOp.generated.h"

#define UE_API IKRIGUAF_API

class UIKRetargeter;
class USkeleton;
class USkeletalMesh;
struct FReferenceSkeleton;

namespace UE::UAF
{
	/**
	 * FUAFIKRigRetargetAnimOp
	 *
	 * IK rig retargets a pose value bundle using FIKRetargetProcessor. The processor works on
	 * full-skeleton component-space poses, so the op scatters bundle bones into a full source pose
	 * and gathers the result back into the target named set, joined by name through FJoinCache.
	 *
	 * Source topology comes from the source mesh via the owning node's refreshed LODPose ref
	 * pose, the target from the evaluation context. When the input already uses the target named
	 * set in local space, bones are overwritten in place (CoW when shared) and curves, attributes
	 * and unjoined bones pass through untouched. A foreign named set goes through a fresh bundle
	 * in the target set instead, keeping input values by name.
	 */
	USTRUCT()
	struct FUAFIKRigRetargetAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFIKRigRetargetAnimOp)

		UE_API FUAFIKRigRetargetAnimOp();
		UE_API FUAFIKRigRetargetAnimOp(const FReferencePose* const* InSourceRefPose, const UIKRetargeter* InRetargeter);

		// FUAFAnimOp impl
		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

	private:
		// Name joins between the bundle sets and the two reference skeletons, rebuilt when the
		// pairing changes. Entries are ref-skeleton bone indices, INDEX_NONE when unjoined.
		struct FJoinCache
		{
			TArray<int32> SourceSetToBone;
			TArray<int32> TargetSetToBone;
			TArray<int32> TargetSetParentToBone; // INDEX_NONE = no set parent. Only read for joined bones. Bones whose set parent is missing from the target skeleton are skipped.

			TWeakObjectPtr<const USkeletalMesh> SourceMesh;
			TWeakObjectPtr<const USkeletalMesh> TargetMesh;
			// Named sets are schema-owned and never null, pointer identity is the comparison
			const FAttributeNamedSet* SourceNamedSet = nullptr;
			const FAttributeNamedSet* TargetNamedSet = nullptr;

			// Set when the last build for the stamped pairing failed, so an unusable pairing is not
			// rebuilt every frame
			bool bBuildFailed = false;

			[[nodiscard]] bool IsBuiltFor(const USkeletalMesh* InSourceMesh, const USkeletalMesh* InTargetMesh,
				const FAttributeNamedSet& InSourceNamedSet, const FAttributeNamedSet& InTargetNamedSet) const
			{
				// Callers guarantee non-null meshes, so a stale weak pointer resolves to null and never matches
				return SourceMesh.Get() == InSourceMesh && TargetMesh.Get() == InTargetMesh
					&& SourceNamedSet == &InSourceNamedSet && TargetNamedSet == &InTargetNamedSet;
			}
		};

		bool RefreshJoinCache(const USkeletalMesh* InSourceMesh, const FReferenceSkeleton& InSourceRefSkeleton,
			const USkeletalMesh* InTargetMesh, const FAttributeNamedSet& InSourceNamedSet,
			const FAttributeNamedSet& InTargetNamedSet);
		void GatherSourcePose(const FReferenceSkeleton& InSourceRefSkeleton, const FPoseValueBundle& InInputPose);
		void WriteRetargetedPose(const TArray<FTransform>& InTargetGlobalPose, FPoseValueBundle& OutPose) const;

		// Address of the owning node's ref-pose slot. The node writes the slot during its update,
		// before evaluation. Evaluation only reads through it.
		const FReferencePose* const* SourceRefPosePtr = nullptr;

		TStrongObjectPtr<const UIKRetargeter> Retargeter;

		FIKRetargetProcessor Processor;
		FRetargetProfile Profile;
		FJoinCache JoinCache;

		// Pairing that failed processor initialization, retried only when it changes. Prevents
		// a broken setup from paying for a full init and a warning burst every frame.
		TWeakObjectPtr<const USkeletalMesh> FailedInitSourceMesh;
		TWeakObjectPtr<const USkeletalMesh> FailedInitTargetMesh;
		TWeakObjectPtr<const UIKRetargeter> FailedInitRetargeter;
		int32 FailedInitRetargeterVersion = INDEX_NONE;

		// Full source skeleton poses. SourceLocalPose is refilled from bind pose every evaluation
		// so bones outside the current bundle read as bind pose.
		TArray<FTransform> SourceLocalPose;
		TArray<FTransform> SourceGlobalPose;

		// Curve values handed to the processor each evaluation (override-bound curves)
		TMap<FName, float> InputCurveValues;
	};

	/**
	 * FUAFIKRigRetargetMethodDesc
	 *
	 * Retargets a pose using an IK Retargeter asset.
	 *
	 * TODO: Runtime variables (UIKRetargeter::GetVariables) are not bound yet, ops run unbound.
	 * TODO: RunRetargeter returns bones only, so IKRig curve-remap settings are not applied;
	 * curves are copied through by name instead.
	 * TODO: The value evaluator exposes no delta time, so temporal ops (speed planting, filtered
	 * constraints) currently receive zero. Stateless ops are unaffected.
	 */
	USTRUCT(DisplayName = "IK Rig Retarget")
	struct FUAFIKRigRetargetMethodDesc : public FUAFRetargetMethodDesc
	{
		GENERATED_BODY()

		// The IK Retargeter asset to retarget with. Soft so graphs never force-load it,
		// CreateOp resolves it on the game thread.
		UPROPERTY(EditAnywhere, Category = Retarget, meta = (AllowedClasses = "/Script/IKRig.IKRetargeter"))
		TSoftObjectPtr<UObject> IKRetargeter;

		UE_API virtual TUniquePtr<FUAFAnimOp> CreateOp(const FReferencePose* const* InSourceRefPose) const override;
	};
}

#undef UE_API
