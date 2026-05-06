// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IUAFRootMotionProvider.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodes/IUAFAnimNodeDataHasAsset.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimOps/UAFDecompressAnimSequenceAnimOp.h"
#include "UAF/Synchronization/UAFSynchronizationData.h"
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
		
		// Start offset in Seconds (this property could perhaps be replaced by a modifier that sets init data, or a "Trim" modifier that also allows modifying the end time)
		UPROPERTY(EditAnywhere, Category = "Data")
		float StartTime = 0.0f;

		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		UE_API virtual void* GetInterface(FUAFAnimNodeDataInterfaceId Id) override;

		// IAnimNodeDataHasAsset impl
		virtual UObject* GetAsset() const override { return Sequence; }
	};

	// Anim node instance for playing an AnimSequence 
	struct FUAFSequencePlayer : public FUAFAnimNode, public IUAFAnimNodeTimeline, public IUAFRootMotionProvider
	{
		UE_API explicit FUAFSequencePlayer(FUAFAnimGraphUpdateContext& Context, const FUAFSequencePlayerData* InData);
		UE_API explicit FUAFSequencePlayer(FUAFAnimGraphUpdateContext& Context, const UAnimSequence* Sequence, EAnimAssetLoopMode LoopMode = EAnimAssetLoopMode::Auto);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
		
		// IUAFAnimNodeTimeline
		UE_API virtual float ComputePhaseVelocity(float DeltaTime) override;
		UE_API virtual void GetTimelineState(FUAFAnimNodeTimelineState& OutTimelineState) const override;
		UE_API virtual void SetTimelineInitParams(const FUAFAnimNodeTimelineInitParams& InitParams) override;
		
		// IUAFRootMotionProvider
		UE_API virtual FTransform ExtractRootMotion(float StartTime, float DeltaTime, bool AllowLooping) const override;
		
	private:
		const UUAFSynchronizationData* SyncData = nullptr;
		FUAFPhaseTrackCache SyncCache;
		
		FUAFDecompressAnimSequenceAnimOp DecompressAnimOp;
		float CurrentPhase = 0.0f;
		float PhaseVelocity = 1.0f;
	};
}

#undef UE_API
