// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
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

		// Returns whether or not this instance is looping
		bool IsLooping() const;

		// FUAFAnimNodeData impl
		virtual TSharedPtr<FUAFAnimNode> CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		virtual void* GetInterface(FUAFAnimNodeDataInterfaceId Id) override;

		// IAnimNodeDataHasAsset impl
		virtual UObject* GetAsset() const override { return Sequence; }
	};

	// Anim node instance for playing an AnimSequence 
	struct FUAFSequencePlayer : public FUAFAnimNode, public IUAFAnimNodeTimeline
	{
		explicit FUAFSequencePlayer(const FUAFSequencePlayerData* InData);

		// FUAFAnimNode impl
		virtual void Update(FUAFAnimGraphUpdateContext& Context, float DeltaTime) override;
		virtual void* GetInterface(FUAFAnimNodeInterfaceId Id) override;

		// IUAFAnimNodeTimeline
		virtual float GetCurrentTime() const override;
		virtual void SetCurrentTime(float InCurrentTime) override;
		virtual bool IsLooping() const override;
		virtual float GetLength() const override;
		virtual ETypeAdvanceAnim GetTimeAdvanceResult() const override;

	private:
		/** Delta time range required for root motion extraction **/
		FDeltaTimeRecord DeltaTimeRecord;
		float CurrentTime = 0.0f;

		const UAnimSequence* Sequence = nullptr;
		ETypeAdvanceAnim TimeAdvanceResult;
		bool bIsLooping;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline bool FUAFSequencePlayerData::IsLooping() const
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
}

#undef UE_API
