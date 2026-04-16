// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Animation/BlendSpace.h"
#include "BindableValue/UAFBindableTypes.h"
#include "Factory/AnimAssetParams.h" // for EAnimAssetLoopMode
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "UAF/AnimNodes/IUAFAnimNodeDataHasAsset.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"
#include "UAF/AnimOps/UAFBlendAccumulateAnimOp.h"
#include "UAF/AnimOps/UAFBlendOverwriteAnimOp.h"
#include "UAF/AnimOps/UAFSanitizeAnimOp.h"

#include "UAFBlendSpacePlayer.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	USTRUCT(DisplayName = "Blend Space Player")
	struct FUAFBlendSpacePlayerData : public FUAFAnimNodeData
#if CPP
		, public IUAFAnimNodeDataHasAsset
#endif
	{
		GENERATED_BODY()

		/** The blend space to play. */
		UPROPERTY(EditAnywhere, Category = "Data")
		FBindableObject BlendSpace = FBindableObject(UBlendSpace::StaticClass());

		/** The location on the x-axis to sample. */
		UPROPERTY(EditAnywhere, Category = "Data", DisplayName = "X")
		FBindableFloat XAxisSamplePoint = 0.0f;

		/** The location on the y-axis to sample. */
		UPROPERTY(EditAnywhere, Category = "Data", DisplayName = "Y")
		FBindableFloat YAxisSamplePoint = 0.0f;

		/** The play rate multiplier at which this blend space plays. */
		UPROPERTY(EditAnywhere, Category = "Data")
		FBindableFloat PlayRate = 1.0f;

		/** The time at which we should start playing this blend space. This is normalized in the [0,1] range. */
		UPROPERTY(EditAnywhere, Category = "Data")
		FBindableFloat StartPosition = 0.0f;

		/** Whether to use the asset's default looping behavior or force an override. */
		UPROPERTY(EditAnywhere, Category = "Data")
		FBindableEnum LoopMode = FBindableEnum(EAnimAssetLoopMode::Auto);

		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		UE_API virtual void* GetInterface(FUAFAnimNodeDataInterfaceId Id) override;

		// IAnimNodeDataHasAsset impl
		UE_API virtual UObject* GetAsset() const override;
	};

	class FUAFBlendSpacePlayer : public FUAFAnimNode, public IUAFAnimNodeTimeline
	{
	public:
		UE_API FUAFBlendSpacePlayer(FUAFAnimGraphUpdateContext& Context, const FUAFBlendSpacePlayerData& Data);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

		// IUAFAnimNodeTimeline
		UE_API virtual float GetCurrentTime() const override;
		UE_API virtual bool IsLooping() const override;
		UE_API virtual float GetLength() const override;
		UE_API virtual ETypeAdvanceAnim GetTimeAdvanceResult() const override;
		UE_API virtual void SetCurrentTime(float CurrentTime) override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:
		int32 FindHighestWeightedChildIndex() const;

		struct FSampleState
		{
			// The sub-graph root node data for this sample
			TInstancedStruct<FUAFAnimNodeData> RootNodeData;

			// Sub-graph root node for this sample
			FUAFAnimNodePtr RootNode;

			// Used to track when a node becomes newly relevant
			uint32 UpdateCounter = 0;
		};

		const FUAFBlendSpacePlayerData* Data = nullptr;

		// Cached value of the blend space we are playing
		TObjectPtr<const UBlendSpace> BlendSpace;

		// List of sub-graphs that represent each sample in the blend space
		TArray<FSampleState> SampleStates;

		// Cached blend samples updated by task and used to interpolate between points over time
		TArray<FBlendSampleData> BlendSamplesData;

		// Previous position in the triangulation/segmentation
		int32 CachedTriangulationIndex = INDEX_NONE;

		// An update counter to track which samples are newly relevant
		uint32 UpdateCounter = 0;

		// Filter used to dampen coordinate changes
		FBlendFilter BlendFilter;

		// Our AnimOps
		FUAFAnimOpArrayView BlendAnimOpsView;
		TArray<FUAFAnimOp*> BlendAnimOps;
		FUAFBlendOverwriteAnimOp BlendOverwriteAnimOp;
		TArray<FUAFBlendAccumulateAnimOp> BlendAccumulateAnimOps;
		FUAFSanitizeAnimOp SanitizeAnimOp;
	};
}

#undef UE_API
