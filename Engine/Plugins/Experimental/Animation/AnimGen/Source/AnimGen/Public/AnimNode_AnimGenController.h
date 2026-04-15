// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimNodeBase.h"
#include "Animation/AnimNotifies/AnimNotify.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"
#include "Misc/FrameRate.h"

#include "AnimDatabasePose.h"

#include "AnimGenController.h"

#include "AnimNode_AnimGenController.generated.h"

#define UE_API ANIMGEN_API


namespace UE::Learning
{
	struct FNeuralNetworkInference;
}

/**
 * AnimNode that can be used to generate animation using an AnimGenController.
 */
USTRUCT(BlueprintInternalUseOnly, Experimental)
struct FAnimNode_AnimGenController : public FAnimNode_Base
{
	GENERATED_BODY()

	/** Controller asset used by the node */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault))
	TObjectPtr<UAnimGenController> Controller;

	/** Control Object taken as input */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault))
	FAnimGenControlObject ControlObject;

	/** Control Object Element from Control Object to use as input */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault))
	FAnimGenControlObjectElement ControlObjectElement;

	/** Minimum Smoothing time to use - mixes the predicted pose with an integration of the predicted velocity. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault, ClampMin = "0.0", UIMin = "0.0"))
	float MinPoseSmoothingTime = 0.05f;

	/** Maximum Smoothing time to use - mixes the predicted pose with an integration of the predicted velocity. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault, ClampMin = "0.0", UIMin = "0.0"))
	float MaxPoseSmoothingTime = 0.25f;

	/** Which LOD level to use */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault, ClampMin = "0", UIMin = "0", ClampMax = "2", UIMax = "2"))
	int32 LODLevel = 0;

public:

	/** If to draw debug the pose state */
	UPROPERTY(EditAnywhere, Category = Settings)
	bool bDrawDebugPoseState = false;

	/** If to get the root bone from the pose history */
	UPROPERTY(EditAnywhere, Category = Settings)
	bool bRootFromPoseHistory = true;

	/** If to reset the node when it becomes relevant */
	UPROPERTY(EditAnywhere, Category = Settings)
	bool bResetOnBecomingRelevant = true;

public:

	/** Map of attribute names to anim notify states to produce */
	UPROPERTY(EditAnywhere, Instanced, Category = Notifies)
	TMap<FName, TObjectPtr<UAnimNotifyState>> AnimNotifyStateMap;

	/** Map of attribute names to anim notifies to produce */
	UPROPERTY(EditAnywhere, Instanced, Category = Notifies)
	TMap<FName, TObjectPtr<UAnimNotify>> AnimNotifyMap;

	/** Map of attribute names to curves to produce */
	UPROPERTY(EditAnywhere, Category = Curves)
	TMap<FName, FName> CurveMap;

	/** Map of attribute names to bone transforms to produce */
	UPROPERTY(EditAnywhere, Category = Curves)
	TMap<FName, FName> BoneTransformMap;

	/** Smoothing to apply to predicted attributes */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (ClampMin = "0.0", UIMin = "0.0"))
	float AttributeSmoothingTime = 0.0f;

private:

	/** Internal buffer of AnimNotifyEvents */
	UPROPERTY(Transient)
	TArray<FAnimNotifyEvent> AnimNotifyEvents;

	/** Internal buffer of AnimNotifyEventReferences */
	UPROPERTY(Transient)
	TArray<FAnimNotifyEventReference> AnimNotifyEventReferences;

public:

	// FAnimNode_Base interface
	virtual UE_API void Initialize_AnyThread(const FAnimationInitializeContext& Context) override;
	virtual UE_API void Update_AnyThread(const FAnimationUpdateContext& Context) override;
	virtual UE_API void CacheBones_AnyThread(const FAnimationCacheBonesContext& Context) override;
	virtual UE_API void Evaluate_AnyThread(FPoseContext& Output) override;
	// End of FAnimNode_Base interface

private:

	/** Update Counter for detecting being relevant */
	FGraphTraversalCounter UpdateCounter;

	/** Random state used for sampling initial noise */
	uint32 RandomState = 1234;

	/** Current active controller object */
	UPROPERTY(Transient)
	TObjectPtr<UAnimGenController> ActiveController = nullptr;

	// Control Variables

	bool bControlsValid = false;
	int32 ControlSchemaHash = 0;
	int32 ControlVectorSize = 0;
	int32 EncodedControlVectorSize = 0;
	int32 ControlDistributionVectorSize = 0;
	TLearningArray<2, float> ControlVector;
	TLearningArray<2, float> EncodedControlVector;

	// Pose Variables

	bool bPoseStateRequiresReset = true;
	FAnimDatabasePoseState PoseState;
	int32 EncodedPoseVectorSize = 0;
	int32 PoseVectorSize = 0;
	TLearningArray<2, float> EncodedPoseVector;
	TLearningArray<2, float> NextEncodedPoseVector;
	TLearningArray<2, float> UnnormalizedEncodedPoseVector;
	TLearningArray<2, float> PoseVector;
	UE::AnimDatabase::FPoseData OutputPoseData;
	TArray<TTuple<FName, float>> OutputCurves;

	// Network Instances

	TLearningArray<2, float> DenoiserInputVector;
	TLearningArray<2, float> DenoiserOutputVector;
	TSharedPtr<UE::Learning::FNeuralNetworkInference> ControlEncoderInference;
	TSharedPtr<UE::Learning::FNeuralNetworkInference> LOD0Inference;
	TSharedPtr<UE::Learning::FNeuralNetworkInference> LOD1Inference;
	TSharedPtr<UE::Learning::FNeuralNetworkInference> LOD2Inference;
	TSharedPtr<UE::Learning::FNeuralNetworkInference> EncoderInference;
	TSharedPtr<UE::Learning::FNeuralNetworkInference> DecoderInference;
};

#undef UE_API