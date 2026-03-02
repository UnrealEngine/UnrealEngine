// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EvaluationVM/Tasks/PushAnimSequenceKeyframe.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodes/IUAFAnimNodeDataHasAsset.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "Animation/AnimSequence.h"
#include "Factory/AnimAssetParams.h" // for EAnimAssetLoopMode

#include "UAFSequencePlayer.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Anim node shared data for playing an AnimSequence
	USTRUCT(DisplayName = "Sequence Player")
	struct FUAFSequencePlayerData : public FUAFAnimNodeData
#if CPP
	, public IUAFAnimNodeDataHasAsset
#endif
	{
		GENERATED_BODY()

		UPROPERTY(EditAnywhere, Category="Data")
		TObjectPtr<UAnimSequence> Sequence;

		/** Whether to use the asset's default looping behavior or force an override. */
		UPROPERTY(EditAnywhere, Category = "Data")
		EAnimAssetLoopMode LoopMode = EAnimAssetLoopMode::Auto;

		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		UE_API virtual void* GetInterface(FUAFAnimNodeDataInterfaceId Id) override;

		// IAnimNodeDataHasAsset impl
		UE_API virtual UObject* GetAsset() const override { return Sequence; }
	};

	// Anim node instance for playing an AnimSequence 
	struct FUAFSequencePlayer : public FUAFAnimNode, public IUAFAnimNodeTimeline
	{
		UE_API explicit FUAFSequencePlayer(FUAFAnimGraphUpdateContext& Context, const FUAFSequencePlayerData* InData);
		UE_API explicit FUAFSequencePlayer(FUAFAnimGraphUpdateContext& Context, const UAnimSequence* Sequence, EAnimAssetLoopMode LoopMode = EAnimAssetLoopMode::Auto);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

		// IUAFAnimNodeTimeline
		UE_API virtual float GetCurrentTime() const override;
		UE_API virtual void SetCurrentTime(float InCurrentTime) override;
		UE_API virtual bool IsLooping() const override;
		UE_API virtual float GetLength() const override;
		UE_API virtual ETypeAdvanceAnim GetTimeAdvanceResult() const override;

	private:
		/** Delta time range required for root motion extraction **/
		FDeltaTimeRecord DeltaTimeRecord;
		float CurrentTime = 0.0f;

		TObjectPtr<const UAnimSequence> Sequence;
		ETypeAdvanceAnim TimeAdvanceResult = ETAA_Default;
		bool bIsLooping;

		TSharedPtr<FAnimNextAnimSequenceKeyframeTask> ExtractAnimOp;
	};
}

#undef UE_API
