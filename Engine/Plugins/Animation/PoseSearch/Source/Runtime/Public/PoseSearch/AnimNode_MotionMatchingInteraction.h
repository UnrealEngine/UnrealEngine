// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BlendStack/AnimNode_BlendStack.h"
#include "PoseSearch/PoseSearchInteractionLibrary.h"
#include "AnimNode_MotionMatchingInteraction.generated.h"

struct FNodeDebugData;

USTRUCT(Experimental, BlueprintInternalUseOnly)
struct POSESEARCH_API FAnimNode_MotionMatchingInteraction : public FAnimNode_BlendStack_Standalone
{
	GENERATED_BODY();

	UPROPERTY(EditAnywhere, Category = Search, meta = (PinHiddenByDefault))
	TArray<FPoseSearchInteractionAvailability> Availabilities;

	UPROPERTY(EditAnywhere, Category = Search, meta = (PinHiddenByDefault))
	bool bValidateResultAgainstAvailabilities = true;

	// amount or translation warping to apply
	UPROPERTY(EditAnywhere, Category = Warping, meta = (PinHiddenByDefault, ClampMin = "0", ClampMax = "1"))
	float WarpingTranslationRatio = 1.f;

	// Controls how fast the warp translation offset is blended in
	// Values closer to 0 make it faster. if 0 the warp translation is applied in full
	UPROPERTY(EditAnywhere, Category = Warping, meta = (PinHiddenByDefault))
	float WarpingTranslationHalflife = 0.05f;

	// amount or rotation warping to apply
	UPROPERTY(EditAnywhere, Category = Warping, meta = (PinHiddenByDefault, ClampMin = "0", ClampMax = "1"))
	float WarpingRotationRatio = 1.f;

	// Controls how fast the warp rotation offset is blended in
	// Values closer to 0 make it faster. if 0 the warp rotation is applied in full
	UPROPERTY(EditAnywhere, Category = Warping, meta = (PinHiddenByDefault))
	float WarpingRotationHalfLife = 0.05f;

	// enable / disable the usage of UAnimNotifyState_PoseSearchWarping(s) to change the WarpingAlignmentExtractionTime (time we sample the full alignment transforms at)
	UPROPERTY(EditAnywhere, Category = Warping, meta = (PinHiddenByDefault))
	bool bUsePoseSearchWarpingNotifyStates = true;

	// enable / disable the usage of UAnimNotifyState_PoseSearchIKWindow(s) to calculate IK constraints and feed them to the related Goals
	UPROPERTY(EditAnywhere, Category = Warping, meta = (PinHiddenByDefault))
	bool bUsePoseSearchIKWindowNotifyStates = true;

	// Reset the blend stack if it has become relevant to the graph after not being updated on previous frames.
	UPROPERTY(EditAnywhere, Category = Settings)
	bool bResetOnBecomingRelevant = true;

	// tunable animation transition blend time 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PinHiddenByDefault, ClampMin = "0"))
	float BlendTime = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PinHiddenByDefault, UseAsBlendProfile = true))
	TObjectPtr<UBlendProfile> BlendProfile;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings, meta = (PinHiddenByDefault))
	EAlphaBlendOption BlendOption = EAlphaBlendOption::Linear;

	// How we should update individual blend space parameters. See dropdown options tooltips.
	UPROPERTY(EditAnywhere, Category = Settings)
	EBlendStack_BlendspaceUpdateMode BlendspaceUpdateMode = EBlendStack_BlendspaceUpdateMode::InitialOnly;

	// tunable animation transition blend time 
	UPROPERTY(EditAnywhere, Category = Settings)
	bool bUseInertialBlend = false;

	// FAnimNode_Base interface
	virtual void Evaluate_AnyThread(FPoseContext& Output) override;

	virtual void UpdateAssetPlayer(const FAnimationUpdateContext& Context) override;
	// End of FAnimNode_Base interface

	virtual void Reset() override;

	bool IsInteracting() const { return CurrentResult.SelectedAnimation != nullptr; }

protected:
	bool NeedsReset(const FAnimationUpdateContext& Context) const;

	FPoseSearchInteractionBlueprintResult CurrentResult;

	// Update Counter for detecting being relevant
	FGraphTraversalCounter UpdateCounter;
	float CachedDeltaTime = 0.f;
};
