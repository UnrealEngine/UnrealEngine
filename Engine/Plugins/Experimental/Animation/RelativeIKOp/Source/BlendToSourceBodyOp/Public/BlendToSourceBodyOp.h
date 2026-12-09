// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Retargeter/IKRetargetOps.h"
#include "UObject/ObjectPtr.h"

#include "BlendToSourceBodyOp.generated.h"

#define UE_API BLENDTOSOURCEBODYOP_API

class UPhysicsAsset;
struct FIKRigGoalContainer;
struct FResolvedBoneChain;

USTRUCT(BlueprintType)
struct FIKRetargetBlendToSourceBodyChainSettings
{
	GENERATED_BODY()

	FIKRetargetBlendToSourceBodyChainSettings() = default;
	FIKRetargetBlendToSourceBodyChainSettings(const FName InTargetChainName) : TargetChainName(InTargetChainName) {}
	FName GetName() const { return TargetChainName; }
	void SetName(const FName InName) { TargetChainName = InName; }

	/** The name of the TARGET chain. Its IK goal is moved so the target body on the goal bone lands on the source body on the source chain's end bone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Chain Settings", meta = (ReinitializeOnEdit, NotOverrideable))
	FName TargetChainName;

	/** Range 0 to 1. Default 0. Blend the goal from its input position to where the target body centre matches the source body centre. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Chain Settings", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	double BlendToSource = 0.0;

	/** Range 0 to 1. Default 0. Blend the goal rotation toward the source end bone rotation (as the stock Blend to Source op).
	 *  The body offset is applied with the blended rotation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Chain Settings", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	double RotationAlpha = 0.0;
};

USTRUCT(BlueprintType, meta = (DisplayName = "Blend to Source Body Settings"))
struct FIKRetargetBlendToSourceBodyOpSettings : public FIKRetargetOpSettingsBase
{
	GENERATED_BODY()

	/** Physics asset with the source hand bodies (body on the source chain end bone). Required. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Volumes", meta = (ReinitializeOnEdit, NotOverrideable))
	TObjectPtr<UPhysicsAsset> SourcePhysicsAsset;

	/** Physics asset with the target hand bodies (body on the target IK goal bone). Required. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Volumes", meta = (ReinitializeOnEdit, NotOverrideable))
	TObjectPtr<UPhysicsAsset> TargetPhysicsAsset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Chains, meta = (ReinitializeOnEdit, TitleProperty = "TargetChainName"))
	TArray<FIKRetargetBlendToSourceBodyChainSettings> Chains;

	/** Range 0 to 1. Default 1. Scales BlendToSource on every chain. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Op Settings", meta = (ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	double Alpha = 1.0;

	/** Draw the source body, the target body at the output goal, and the line between their centres. */
	UPROPERTY(EditAnywhere, Category = Debug)
	bool bDrawDebug = true;

	/** Size of the goal / body centre markers. */
	UPROPERTY(EditAnywhere, Category = Debug)
	double DebugDrawSize = 2.0;

	UE_API virtual const UClass* GetControllerType() const override;

	UE_API virtual void CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom) override;
};

/** One chain resolved at Initialize. */
struct FIKBlendToSourceBodyChain
{
	const FIKRetargetBlendToSourceBodyChainSettings* Settings = nullptr;
	FName GoalName;
	FName SourceBoneName;
	FName TargetBoneName;
	int32 SourceBoneIndex = INDEX_NONE;
	FTransform InitialSourceEndGlobal;
	FTransform InitialTargetEndGlobal;
	FVector SourceBodyCentre = FVector::ZeroVector;	// source body centre in source bone space
	FVector TargetBodyCentre = FVector::ZeroVector;	// target body centre in target goal bone space

#if WITH_EDITOR
	mutable FTransform DebugSourceBone = FTransform::Identity;
	mutable FTransform DebugOutputGoal = FTransform::Identity;
	mutable bool bDebugValid = false;
#endif
};

/** Blend to Source on physics body points: moves each IK goal so the target body on the goal bone lands on the source body
 *  on the source chain's end bone, instead of putting the target bone on the source bone. */
USTRUCT(BlueprintType, meta = (DisplayName = "Blend to Source (Body Points)"))
struct FIKRetargetBlendToSourceBodyOp : public FIKRetargetOpBase
{
	GENERATED_BODY()

	UE_API virtual bool Initialize(
		const FIKRetargetProcessor& InProcessor,
		const FRetargetSkeleton& InSourceSkeleton,
		const FTargetSkeleton& InTargetSkeleton,
		const FIKRetargetOpBase* InParentOp,
		FIKRigLogger& InLog) override;

	UE_API virtual void Run(
		FIKRetargetProcessor& InProcessor,
		const double InDeltaTime,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;

	UE_API virtual void OnAddedToStack(const UIKRetargeter* InRetargetAsset, const FIKRetargetOpBase* InParentOp) override;
	UE_API virtual void OnAssignIKRig(const ERetargetSourceOrTarget SourceOrTarget, const UIKRigDefinition* InIKRig, const FIKRetargetOpBase* InParentOp) override;
	UE_API virtual void OnParentReinitPropertyEdited(const FIKRetargetOpBase& InParentOp, const FPropertyChangedEvent* InPropertyChangedEvent) override;
	UE_API virtual void OnTargetChainRenamed(const FName InOldChainName, const FName InNewChainName) override;

	UE_API virtual FIKRetargetOpSettingsBase* GetSettings() override;
	UE_API virtual const UScriptStruct* GetSettingsType() const override;
	UE_API virtual const UScriptStruct* GetType() const override;
	UE_API virtual const UScriptStruct* GetParentOpType() const override;

#if WITH_EDITOR
	virtual void DebugDraw(
		FPrimitiveDrawInterface* InPDI,
		const FTransform& InSourceTransform,
		const FTransform& InComponentTransform,
		const double InComponentScale,
		const FIKRetargetDebugDrawState& InEditorState) const override;
	virtual bool HasDebugDrawing() override { return true; }
#endif

	UPROPERTY()
	FIKRetargetBlendToSourceBodyOpSettings Settings;

private:

	void RegenerateChainSettings(const FIKRetargetOpBase* InParentOp);

	TArray<FIKBlendToSourceBodyChain> ChainsToBlend;
};

/* The blueprint/python API for editing a Blend to Source (Body Points) op */
UCLASS(MinimalAPI, BlueprintType)
class UIKRetargetBlendToSourceBodyController : public UIKRetargetOpControllerBase
{
	GENERATED_BODY()

public:
	/* Get the current op settings. */
	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API FIKRetargetBlendToSourceBodyOpSettings GetSettings();

	/* Set the op settings (chain entries are matched by name). */
	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API void SetSettings(FIKRetargetBlendToSourceBodyOpSettings InSettings);
};

#undef UE_API
