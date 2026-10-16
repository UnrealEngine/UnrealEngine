// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFBlendSpacePlayerNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFBlendSpacePlayerNode)

namespace UE::UAF
{
	FUAFBlendSpacePlayerNode::FUAFBlendSpacePlayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFBlendSpacePlayerNodeDesc& InData)
		: FUAFAnimNode(Context)
		, Data(InData)
	{
		InitializeAs<FUAFBlendSpacePlayerNode>(Context);

		// Cache the blend space we'll play during construction, we don't allow it to change afterwards
		BlendSpace = InData.BlendSpace.GetValue<UBlendSpace>(Context.GetVariablesOwner());

		// If we have a valid blend space
		if (BlendSpace && BlendSpace->GetSkeleton() != nullptr && !BlendSpace->GetBlendSamples().IsEmpty())
		{
			BlendSpace->InitializeFilter(&BlendFilter);

			FVector BlendParameters(InData.XAxisSamplePoint.GetValue(Context.GetVariablesOwner()), InData.YAxisSamplePoint.GetValue(Context.GetVariablesOwner()), 0.0f);

			// reset all the blend samples for the first frame
			if (BlendSpace->GetSamplesFromBlendInput(BlendParameters, BlendSamplesData, CachedTriangulationIndex, true))
			{
				// Get starting time for all samples.
				BlendSpace->ResetBlendSamples(BlendSamplesData, 0.0f, true, true);
			}

			// Create sub-graphs for each blend sample
			const TArray<FBlendSample>& BlendSamples = BlendSpace->GetBlendSamples();
			const int32 NumBlendSamples = BlendSamples.Num();
			SampleStates.Reserve(NumBlendSamples);
			SampleStates.SetNum(NumBlendSamples);

			for (int32 SampleIndex = 0; SampleIndex < NumBlendSamples; SampleIndex++)
			{
				if (UAnimSequence* Sequence = BlendSamples[SampleIndex].Animation)
				{
					EAnimAssetLoopMode LoopMode = InData.LoopMode.GetValue<EAnimAssetLoopMode>(Context.GetVariablesOwner());
					float StartPosition = InData.StartPosition.GetValue(Context.GetVariablesOwner());

					// Blendspace has authority over loopness, since non-looping and looping assets can't sync together.
					if (LoopMode == EAnimAssetLoopMode::Auto)
					{
						LoopMode = BlendSpace->bLoop ? EAnimAssetLoopMode::ForceLoop : EAnimAssetLoopMode::ForceNonLoop;
					}

					// Assume start position is normalized.
					StartPosition *= BlendSamples[SampleIndex].GetSamplePlayLength();

					// Our sample sub-graphs are cached and re-used
					FUAFScalePlayRateNodeDesc& ScalePlayRateNode = SampleStates[SampleIndex].RootNodeData.InitializeAs<FUAFScalePlayRateNodeDesc>();

					FUAFSequencePlayerNodeDesc& SequencePlayerNode = ScalePlayRateNode.Input.InitializeAs<FUAFSequencePlayerNodeDesc>();
					SequencePlayerNode.Sequence = Sequence;
					SequencePlayerNode.LoopMode = LoopMode;
					SequencePlayerNode.StartTime = StartPosition;

					SampleStates[SampleIndex].RootNode = ScalePlayRateNode.CreateInstance(Context);
				}
			}

			// Grid worst case is 12, but that is unlikely
			int32 NumChildrenEstimate = BlendSpace->bInterpolateUsingGrid ? 6 : 3;
			if (BlendSpace->bTargetWeightInterpolationEaseInOut)
			{
				// If smoothing is enabled, the number of children doubles
				NumChildrenEstimate *= 2;
			}

			ReserveChildren(NumChildrenEstimate);
			BlendAnimOps.Reserve(NumChildrenEstimate + 1);				// +1 for normalize
			BlendAccumulateAnimOps.Reserve(NumChildrenEstimate - 1);	// -1 since one child uses overwrite
		}
		else
		{
			// If the blend space is invalid, clear it
			BlendSpace = nullptr;
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void FUAFBlendSpacePlayerNode::BeginDestroy(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNode::BeginDestroy(Context);

		// Each sample sub-graph reads the desc we hold for it, release them so they are destroyed before we are
		for (FSampleState& SampleState : SampleStates)
		{
			SampleState.RootNode = nullptr;
		}
	}

	void FUAFBlendSpacePlayerNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		if (!BlendSpace)
		{
			return;
		}

		const float DeltaTime = Context.GetDeltaTime();

		FVector BlendParameters(Data.XAxisSamplePoint.GetValue(Context.GetVariablesOwner()), Data.YAxisSamplePoint.GetValue(Context.GetVariablesOwner()), 0.0f);

		const FVector FilteredBlendParams = BlendSpace->FilterInput(&BlendFilter, BlendParameters, DeltaTime);

		// Trace the asset on the node, and also add it to AssetInfo tracks
		UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset",
			FConstStructView::Make(FUAFBlendSpaceTraceInfo(BlendSpace, BlendParameters, FilteredBlendParams)));
		UAF_TRACE_ASSETINFO(Context, GetDebugInstanceId(), BlendSpace, Context.GetTotalWeight(), "Asset");

		if (BlendSpace->UpdateBlendSamples(FilteredBlendParams, DeltaTime, BlendSamplesData, CachedTriangulationIndex))
		{
			const float AxisScaleFactor = BlendSpace->ComputeAxisScaleFactor(BlendParameters, FilteredBlendParams);

			// The active samples often do not change between updates, gather them and submit them in bulk
			// so that we only pay for a topology change when they do
			TArray<FUAFAnimNodePtr, TInlineAllocator<12>> ActiveChildren;
			ActiveChildren.Reserve(BlendSamplesData.Num());

			// Update our weights based on the new samples
			for (const FBlendSampleData& Sample : BlendSamplesData)
			{
				FSampleState& SampleState = SampleStates[Sample.SampleDataIndex];
				checkf(SampleState.RootNode.IsValid(), TEXT("Blend space selected a sample without an animation sequence."));

				FUAFScalePlayRateNode* ScalePlayRateNode = static_cast<FUAFScalePlayRateNode*>(SampleState.RootNode.GetReference());
				ScalePlayRateNode->SetPlayRate(Sample.SamplePlayRate * AxisScaleFactor);

				ActiveChildren.Add(SampleState.RootNode);
			}

			ReplaceChildren(ActiveChildren);

			// Setup our AnimOps
			const int32 NumActiveSamples = BlendSamplesData.Num();
			if (NumActiveSamples >= 3)
			{
				BlendAnimOps.Reset();
				BlendAnimOps.AddUninitialized(NumActiveSamples + 1);		// +1 for normalize
				BlendAccumulateAnimOps.Reset();
				BlendAccumulateAnimOps.AddDefaulted(NumActiveSamples - 1);	// -1 since one child uses overwrite

				int32 AnimOpIndex = 0;
				int32 ChildIndex = NumActiveSamples - 1;

				BlendOverwriteAnimOp.SetScaleFactor(BlendSamplesData[ChildIndex].TotalWeight);
				BlendAnimOps[AnimOpIndex] = &BlendOverwriteAnimOp;

				ChildIndex--;
				AnimOpIndex++;
				for (; ChildIndex >= 0; --ChildIndex, ++AnimOpIndex)
				{
					BlendAccumulateAnimOps[ChildIndex].SetScaleFactor(BlendSamplesData[ChildIndex].TotalWeight);
					BlendAnimOps[AnimOpIndex] = &BlendAccumulateAnimOps[ChildIndex];
				}

				BlendAnimOps[AnimOpIndex] = &NormalizeAnimOp;
				AnimOpIndex++;

				BlendAnimOpsView = FUAFAnimOpArrayView::Make(BlendAnimOps, AnimOpIndex);

				SetPostAnimOp(&BlendAnimOpsView);
			}
			else if (NumActiveSamples == 2)
			{
				// Only two samples, interpolate them using our local AnimOps to re-use them
				BlendAnimOps.Reset();
				BlendAnimOps.AddUninitialized(NumActiveSamples + 1);		// +1 for normalize
				BlendAccumulateAnimOps.Reset();
				BlendAccumulateAnimOps.AddDefaulted(NumActiveSamples - 1);	// -1 since one child uses overwrite

				BlendOverwriteAnimOp.SetScaleFactor(BlendSamplesData[1].TotalWeight);
				BlendAccumulateAnimOps[0].SetScaleFactor(BlendSamplesData[0].TotalWeight);

				BlendAnimOps[0] = &BlendOverwriteAnimOp;
				BlendAnimOps[1] = &BlendAccumulateAnimOps[0];
				BlendAnimOps[2] = &NormalizeAnimOp;
				BlendAnimOpsView = FUAFAnimOpArrayView::Make(BlendAnimOps, 3);

				SetPostAnimOp(&BlendAnimOpsView);
			}
			else if (NumActiveSamples == 1)
			{
				// We have only one sample that is active, do nothing
				SetPostAnimOp(nullptr);
			}
			else
			{
				// No active samples
				SetPostAnimOp(FUAFNullAnimOp::Get());
			}
		}
		else
		{
			// No active samples
			ReplaceChildren(TConstArrayView<FUAFAnimNodePtr>());
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void* FUAFBlendSpacePlayerNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (FindHighestWeightedChildIndex() != INDEX_NONE)
		{
			if (Id == IUAFAnimNodeTimeline::InterfaceId)
			{
				return static_cast<IUAFAnimNodeTimeline*>(this);
			}
		}

		return FUAFAnimNode::GetInterface(Id, VisitorStack);
	}

	void FUAFBlendSpacePlayerNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFBlendSpacePlayerNode* That = static_cast<FUAFBlendSpacePlayerNode*>(This);
		Collector.AddReferencedObject(That->BlendSpace);
	}

	float FUAFBlendSpacePlayerNode::GetChildBlendWeight(int32 ChildIndex) const
	{
		return BlendSamplesData.IsValidIndex(ChildIndex) ? BlendSamplesData[ChildIndex].TotalWeight : 1.0f;
	}

	int32 FUAFBlendSpacePlayerNode::FindHighestWeightedChildIndex() const
	{
		int32 HighestWeightIndex = INDEX_NONE;
		float HighestWeight = 0.0f;

		if (GetNumChildren() > 0)
		{
			const int32 NumActiveSamples = BlendSamplesData.Num();
			for (int32 ActiveSampleIndex = 0; ActiveSampleIndex < NumActiveSamples; ++ActiveSampleIndex)
			{
				const FBlendSampleData& Sample = BlendSamplesData[ActiveSampleIndex];
				if (Sample.TotalWeight > HighestWeight)
				{
					HighestWeight = Sample.TotalWeight;
					HighestWeightIndex = ActiveSampleIndex;
				}
			}
		}

		return HighestWeightIndex;
	}
	
	void FUAFBlendSpacePlayerNode::GetTimelineState(FUAFAnimNodeTimelineState& OutTimelineState) const
	{
		// todo: implement properly
		const int32 HighestWeightIndex = FindHighestWeightedChildIndex();
		if (ensure(HighestWeightIndex != INDEX_NONE))
		{
			if (const IUAFAnimNodeTimeline* Timeline = GetChildAt(HighestWeightIndex)->FindInterface<IUAFAnimNodeTimeline>())
			{
				return Timeline->GetTimelineState(OutTimelineState);
			}
		}
	}
	
#if UAF_TRACE_ENABLED

	FString FUAFBlendSpacePlayerNode::GetDebugName() const
	{
		if (BlendSpace)
		{
			return BlendSpace->GetName();
		}
		else
		{
			return "Blend Space Player";
		}
	}

	UStruct* FUAFBlendSpacePlayerNode::GetDebugStruct() const
	{
		return FUAFBlendSpacePlayerNodeDesc::StaticStruct();
	}
#endif

	FUAFAnimNodePtr FUAFBlendSpacePlayerNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFBlendSpacePlayerNode>(Context, *this);
	}

	void* FUAFBlendSpacePlayerNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
	{
		if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
		{
			return static_cast<IUAFAnimNodeDescHasAsset*>(this);
		}

		return nullptr;
	}

	UObject* FUAFBlendSpacePlayerNodeDesc::GetAsset() const
	{
		return BlendSpace.GetConstantValue();
	}

	FName FUAFBlendSpacePlayerNodeDesc::GetAssetPropertyName() const
	{
		return GET_MEMBER_NAME_CHECKED(FUAFBlendSpacePlayerNodeDesc, BlendSpace);
	}
}
