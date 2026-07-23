// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimSequence.h"
#include "BindableValue/UAFBindableTypes.h"
#include "CoreMinimal.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/Attributes/AttributeTypedSet.h"
#include "Animation/AnimNotifies/AnimNotifyState.h"

#include "UAFAlignSequenceAnimNode.generated.h"

namespace UE::UAF
{

// @todo: this is a temporary UAnimNotifyState used by FUAFAlignSequenceAnimNode to perform warp alignment until we natively support notify states spawning nodes in UAF
UCLASS(Experimental, MinimalAPI, meta = (DisplayName = "UAFWarping: Align Sequence (Experimental)"))
class UNotifyState_UAFAlignSequence : public UAnimNotifyState
{
	GENERATED_BODY()
	
public:

	UPROPERTY(EditAnywhere, Category = TargetTransform)
	FBoneReference AlignBone;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform RootBoneTransform;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform AlignBoneTransform;

	UPROPERTY(EditAnywhere, Category = Properties)
	FBindableTransform AlignBoneTransformOffset;
};

// @todo: this is a temporary FUAFAnimOp used by FUAFAlignSequenceAnimNode to perform warp alignment until we natively support notify states spawning nodes in UAF
USTRUCT(Experimental)
struct FUAFAlignSequencePostAnimOp : public FUAFAnimOp
{
	GENERATED_BODY()
	UAF_DECLARE_ANIMOP(FUAFAlignSequencePostAnimOp)

	FUAFAlignSequencePostAnimOp();

	virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

	FBoneReference AlignBone;

	FTransform RootBoneTransform = FTransform::Identity;
	FTransform AlignBoneTransform = FTransform::Identity;

	float AccumulatedTime = 0.f;
	float StartTime = 0.f;
	float EndTime = 0.f;

	// @todo: we currently don't have a way to retrieve a Sequence from the child node of this FUAFAnimOp
	//        (as we currenty do for root motion via IUAFRootMotionProvider). So for the time being we'll keep a sequence handler here.
	//        Alternatively we could have embedded the player in this node, after promoting it to be a FUAFAnimNode via 
	//        TUAFInlineAnimNode<FUAFSequencePlayerNode> SequencePlayerNode, but since it's a temporary solution this will work for now
	UPROPERTY()
	TObjectPtr<UAnimSequence> Sequence;
};

// @todo: this is a temporary FUAFModifierAnimNodeDesc used to create a FUAFAlignSequenceAnimNode until we natively support notify states spawning nodes in UAF
USTRUCT(Experimental, DisplayName = "Align Sequence")
struct FUAFAlignSequenceAnimNodeDesc : public FUAFModifierAnimNodeDesc
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Layer|BlendSettings")
	FBindableObject Sequence = FBindableObject(UAnimSequence::StaticClass());

	// FUAFAnimNodeData impl
	virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
};

// @todo: temporary FUAFModifierAnimNode used to perform warp alignment until we natively support notify states spawning nodes in UAF
struct FUAFAlignSequenceAnimNode : FUAFModifierAnimNode
{
	FUAFAlignSequenceAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFAlignSequenceAnimNodeDesc& InData);

	virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
	virtual FString GetDebugName() const override;
	virtual UStruct* GetDebugStruct() const override;
#endif
private:
	FUAFAlignSequencePostAnimOp PostAnimOp;
	const FUAFAlignSequenceAnimNodeDesc* Data = nullptr;
};

} // namespace UE::UAF
