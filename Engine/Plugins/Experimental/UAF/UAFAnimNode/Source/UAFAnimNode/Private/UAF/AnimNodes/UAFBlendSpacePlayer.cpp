// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFBlendSpacePlayer.h"

#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFScalePlayRate.h"
#include "UAF/AnimNodes/UAFSequencePlayer.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFBlendSpacePlayer)

namespace UE::UAF
{
	FUAFBlendSpacePlayer::FUAFBlendSpacePlayer(FUAFAnimGraphUpdateContext& Context, const FUAFBlendSpacePlayerData& InData)
		: FUAFAnimNode(Context)
		, Data(&InData)
	{
		InitializeAs<FUAFBlendSpacePlayer>(Context);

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
					FUAFScalePlayRateData& ScalePlayRateNode = SampleStates[SampleIndex].RootNodeData.InitializeAs<FUAFScalePlayRateData>();

					FUAFSequencePlayerData& SequencePlayerNode = ScalePlayRateNode.Child.InitializeAs<FUAFSequencePlayerData>();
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
			BlendAnimOps.Reserve(NumChildrenEstimate + 1);				// +1 for sanitize
			BlendAccumulateAnimOps.Reserve(NumChildrenEstimate - 1);	// -1 since one child uses overwrite
		}
		else
		{
			// If the blend space is invalid, clear it
			BlendSpace = nullptr;
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void FUAFBlendSpacePlayer::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		if (!BlendSpace)
		{
			return;
		}

		// Use a counter to track when samples were last used
		const uint32 PreviousUpdateCounter = UpdateCounter;
		UpdateCounter++;

		const float DeltaTime = Context.GetDeltaTime();

		FVector BlendParameters(Data->XAxisSamplePoint.GetValue(Context.GetVariablesOwner()), Data->YAxisSamplePoint.GetValue(Context.GetVariablesOwner()), 0.0f);

		ResetChildren();

		const FVector FilteredBlendParams = BlendSpace->FilterInput(&BlendFilter, BlendParameters, DeltaTime);

		if (BlendSpace->UpdateBlendSamples(FilteredBlendParams, DeltaTime, BlendSamplesData, CachedTriangulationIndex))
		{
			const float BlendSpacePlayRate = Data->PlayRate.GetValue(Context.GetVariablesOwner());
			const float AxisScaleFactor = BlendSpace->ComputeAxisScaleFactor(BlendParameters, FilteredBlendParams);

			// Update our weights based on the new samples
			for (const FBlendSampleData& Sample : BlendSamplesData)
			{
				FSampleState& SampleState = SampleStates[Sample.SampleDataIndex];

				const bool bSampledLastFrame = SampleState.UpdateCounter == PreviousUpdateCounter;
				SampleState.UpdateCounter = UpdateCounter;

				checkf(SampleState.RootNode.IsValid(), TEXT("Blend space selected a sample without an animation sequence."));
				SampleState.RootNode->HintNewlyRelevant(!bSampledLastFrame);

				SampleState.RootNode->SetTotalWeight(GetTotalWeight() * Sample.TotalWeight);

				FUAFScalePlayRate* ScalePlayRateNode = static_cast<FUAFScalePlayRate*>(SampleState.RootNode.GetReference());
				ScalePlayRateNode->SetPlayRate(Sample.SamplePlayRate * BlendSpacePlayRate * AxisScaleFactor);

				AddChild(SampleState.RootNode);
			}

			// Setup our AnimOps
			const int32 NumActiveSamples = BlendSamplesData.Num();
			if (NumActiveSamples >= 3)
			{
				BlendAnimOps.Reset();
				BlendAnimOps.AddUninitialized(NumActiveSamples + 1);		// +1 for sanitize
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

				BlendAnimOps[AnimOpIndex] = &SanitizeAnimOp;
				AnimOpIndex++;

				BlendAnimOpsView = FUAFAnimOpArrayView::Make(BlendAnimOps, AnimOpIndex);

				SetPostAnimOp(&BlendAnimOpsView);
			}
			else if (NumActiveSamples == 2)
			{
				// Only two samples, interpolate them using our local AnimOps to re-use them
				BlendAnimOps.Reset();
				BlendAnimOps.AddUninitialized(NumActiveSamples + 1);		// +1 for sanitize
				BlendAccumulateAnimOps.Reset();
				BlendAccumulateAnimOps.AddDefaulted(NumActiveSamples - 1);	// -1 since one child uses overwrite

				BlendOverwriteAnimOp.SetScaleFactor(BlendSamplesData[1].TotalWeight);
				BlendAccumulateAnimOps[0].SetScaleFactor(BlendSamplesData[0].TotalWeight);

				BlendAnimOps[0] = &BlendOverwriteAnimOp;
				BlendAnimOps[1] = &BlendAccumulateAnimOps[0];
				BlendAnimOps[2] = &SanitizeAnimOp;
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
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

	void* FUAFBlendSpacePlayer::GetInterface(FUAFAnimNodeInterfaceId Id)
	{
		if (Id == IUAFAnimNodeTimeline::InterfaceId)
		{
			return static_cast<IUAFAnimNodeTimeline*>(this);
		}

		return nullptr;
	}

	void FUAFBlendSpacePlayer::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFBlendSpacePlayer* That = static_cast<FUAFBlendSpacePlayer*>(This);
		Collector.AddReferencedObject(That->BlendSpace);
	}

	int32 FUAFBlendSpacePlayer::FindHighestWeightedChildIndex() const
	{
		int32 HighestWeightIndex = INDEX_NONE;
		float HighestWeight = 0.0f;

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

		return HighestWeightIndex;
	}

	float FUAFBlendSpacePlayer::GetCurrentTime() const
	{
		const int32 HighestWeightIndex = FindHighestWeightedChildIndex();
		if (HighestWeightIndex != INDEX_NONE)
		{
			if (const IUAFAnimNodeTimeline* Timeline = GetChildAt(HighestWeightIndex)->GetInterface<IUAFAnimNodeTimeline>())
			{
				return Timeline->GetCurrentTime();
			}
		}

		// No active sample
		return 0.0f;
	}

	bool FUAFBlendSpacePlayer::IsLooping() const
	{
		const int32 HighestWeightIndex = FindHighestWeightedChildIndex();
		if (HighestWeightIndex != INDEX_NONE)
		{
			if (const IUAFAnimNodeTimeline* Timeline = GetChildAt(HighestWeightIndex)->GetInterface<IUAFAnimNodeTimeline>())
			{
				return Timeline->IsLooping();
			}
		}

		// No active sample
		return false;
	}

	float FUAFBlendSpacePlayer::GetLength() const
	{
		const int32 HighestWeightIndex = FindHighestWeightedChildIndex();
		if (HighestWeightIndex != INDEX_NONE)
		{
			if (const IUAFAnimNodeTimeline* Timeline = GetChildAt(HighestWeightIndex)->GetInterface<IUAFAnimNodeTimeline>())
			{
				return Timeline->GetLength();
			}
		}

		// No active sample
		return 0.0f;
	}

	ETypeAdvanceAnim FUAFBlendSpacePlayer::GetTimeAdvanceResult() const
	{
		const int32 HighestWeightIndex = FindHighestWeightedChildIndex();
		if (HighestWeightIndex != INDEX_NONE)
		{
			if (const IUAFAnimNodeTimeline* Timeline = GetChildAt(HighestWeightIndex)->GetInterface<IUAFAnimNodeTimeline>())
			{
				return Timeline->GetTimeAdvanceResult();
			}
		}

		// No active sample
		return ETAA_Default;
	}

	void FUAFBlendSpacePlayer::SetCurrentTime(float CurrentTime)
	{
		// Not supported
	}

#if UAF_TRACE_ENABLED
	FString FUAFBlendSpacePlayer::GetDebugName() const
	{
		return "Blend Space AnimNode";
	}

	UStruct* FUAFBlendSpacePlayer::GetDebugStruct() const
	{
		return FUAFBlendSpacePlayerData::StaticStruct();
	}
#endif

	FUAFAnimNodePtr FUAFBlendSpacePlayerData::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFBlendSpacePlayer>(Context, *this);
	}

	void* FUAFBlendSpacePlayerData::GetInterface(FUAFAnimNodeDataInterfaceId Id)
	{
		if (Id == IUAFAnimNodeDataHasAsset::InterfaceId)
		{
			return static_cast<IUAFAnimNodeDataHasAsset*>(this);
		}

		return nullptr;
	}

	UObject* FUAFBlendSpacePlayerData::GetAsset() const
	{
		return BlendSpace.GetConstantValue();
	}
}
