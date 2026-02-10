// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationRuntime.h"
#include "Animation/AnimSequence.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "AnimNode/UAFAnimNode.h"
#include "Factory/AnimAssetParams.h" // for EAnimAssetLoopMode

#include "UAFSequencePlayerNode.generated.h"

namespace UE::UAF
{
	
// AnimNode Instance for playing an AnimSequence 
struct FUAFSequencePlayerNodeData;
struct FUAFSequencePlayerNodeInstance : public FUAFAnimNodeInstance, public IUAFAnimNodeTimeline
{
	FUAFSequencePlayerNodeInstance(const FUAFSequencePlayerNodeData* InData);

	virtual void Update(FUAFAnimNodeUpdateContext& Context, float DeltaTime) override;

	virtual void* GetInterface(FAnimNodeInterfaceId Id) override;

	// IUAFAnimNodeTimeline
	virtual float GetCurrentTime() override;
	virtual void SetCurrentTime(float InCurrentTime) override;
	virtual bool IsLooping() override;
	virtual float GetLength() override;

private:
	/** Delta time range required for root motion extraction **/
	FDeltaTimeRecord DeltaTimeRecord;
	float CurrentTime = 0.0f;

	TObjectPtr<const UAnimSequence> Sequence;
	bool bIsLooping;
};


// AnimNode Data for playing an AnimSequence
USTRUCT()
struct FUAFSequencePlayerNodeData : public FUAFAnimNodeData
#if CPP
, public IUAFAnimNodeDataHasAsset
#endif
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Data")
	TObjectPtr<UAnimSequence> Sequence;

	// HasAsset interface
	virtual UObject* GetAsset() const override { return Sequence; } 

	/** Whether to use the asset's default looping behavior or force an override. */
	UPROPERTY(EditAnywhere, Category = "Data")
	EAnimAssetLoopMode LoopMode = EAnimAssetLoopMode::Auto;

	bool IsLooping() const
	{
		switch (LoopMode)
		{
		case EAnimAssetLoopMode::Auto:
			return Sequence ? Sequence->bLoop : false;
		case EAnimAssetLoopMode::ForceLoop:
			return true;
		case EAnimAssetLoopMode::ForceNonLoop:
			return false;
		default:
			return false;
		}
	}

	virtual TSharedPtr<FUAFAnimNodeInstance> CreateInstance(FUAFAnimNodeUpdateContext& Context) const override;
	virtual void* GetInterface(FAnimNodeInterfaceId Id) override;
};
	
}