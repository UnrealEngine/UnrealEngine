// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Animation/AnimTypes.h"
#include "Animation/AnimNodeBase.h"
#include "HierarchyTableBlendProfile.h"
#include "AnimNode_BlendProfileLayeredBlend.generated.h"


class UHierarchyTable;
enum class EHierarchyTableEntryType : uint8;

USTRUCT(BlueprintInternalUseOnly)
struct HIERARCHYTABLEANIMATIONRUNTIME_API FAnimNode_BlendProfileLayeredBlend : public FAnimNode_Base
{
	GENERATED_BODY()

public:
	/** The source pose */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Links)
	FPoseLink BasePose;

	/** The target pose */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Links, meta = (BlueprintCompilerGeneratedDefaults))
	FPoseLink BlendPose;

	/**
	 * The mask hierarchy table to use to control layering of the pose, curves, and attributes
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Config, meta = (PinHiddenByDefault))
	TObjectPtr<UHierarchyTable> MaskTable;

	/** Whether to blend bone rotations in mesh space or in local space */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Config, meta = (PinHiddenByDefault))
	bool bMeshSpaceRotationBlend = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Config)
	bool bCustomCurveBlending;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Config, meta = (EditCondition = "bCustomCurveBlending"))
	TEnumAsByte<enum ECurveBlendOption::Type> CurveBlendingOption;

protected:
	// Guids for skeleton used to determine whether the HierarchyTableBlendProfile need rebuilding
	UPROPERTY()
	FGuid SkeletonGuid;

	// Guid for virtual bones used to determine whether the HierarchyTableBlendProfile need rebuilding
	UPROPERTY()
	FGuid VirtualBoneGuid;

	// Guid for mask table used to determine whether the HierarchyTableBlendProfile need rebuilding
	UPROPERTY()
	FGuid MaskTableGuid;

	// Serial number of the required bones container
	uint16 RequiredBonesSerialNumber = 0;

	/** The weight of target pose */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Runtime, meta = (BlueprintCompilerGeneratedDefaults, PinShownByDefault))
	float BlendWeight;

	/** Whether to incorporate the per-bone blend weight of the root bone when lending root motion */
	UPROPERTY(EditAnywhere, Category = Config)
	bool bBlendRootMotionBasedOnRootBone;

public:
	FAnimNode_BlendProfileLayeredBlend()
		: bCustomCurveBlending(false)
		, CurveBlendingOption(ECurveBlendOption::Override)
		, BlendWeight(1.0f)
		, bBlendRootMotionBasedOnRootBone(true)
	{
	}

	// FAnimNode_Base interface
	virtual void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	virtual void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
	virtual void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	virtual void Evaluate_AnyThread(FPoseContext& Output) override;
	virtual void GatherDebugData(FNodeDebugData& DebugData) override;
	// End of FAnimNode_Base interface

private:
	// Check whether per-bone blend weights are valid according to the skeleton (GUID check)
	bool ArePerBoneBlendWeightsValid(const USkeleton* InSkeleton) const;

	// Update cached data if required
	void UpdateCachedBoneData(const FBoneContainer& RequiredBones, USkeleton* Skeleton);

	friend class UAnimGraphNode_BlendProfileLayeredBlend;

	void UpdateDesiredBoneWeight();

	FHierarchyTableBlendProfile HierarchyTableBlendProfile;

	TArray<float> DesiredBoneBlendWeights;
	TArray<float> CurrentBoneBlendWeights;

	UPROPERTY()
	TObjectPtr<UHierarchyTable> CachedMaskTable;
};