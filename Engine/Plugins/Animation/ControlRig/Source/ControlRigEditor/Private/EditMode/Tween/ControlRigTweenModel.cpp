// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigTweenModel.h"

#include "ISequencer.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Math/Abstraction/ITweenFunction.h"
#include "Math/CurveBlending.h"
#include "Misc/SequencerUtils.h"

namespace UE::ControlRigEditor
{
bool FControlRigTweenModel::BlendSingle(float InNormalizedValue)
{
	StartBlendOperation();
	const bool bBlended = DoBlend(InNormalizedValue);
	StopBlendOperation(); // Technically unneeded but it's expected by the API so we do it in case base version changes in the future
	return bBlended;
}

bool FControlRigTweenModel::BlendSingleWithControlRigs(float InNormalizedValue, const TArray<UControlRig*>& InControlRigs)
{
	StartBlendOperationWithControlRigs(InControlRigs);
	const bool bBlended = DoBlend(InNormalizedValue);
	StopBlendOperation(); // Technically unneeded but it's expected by the API so we do it in case base version changes in the future
	return bBlended;
}

void FControlRigTweenModel::StartBlendOperationWithControlRigs(const TArray<UControlRig*>& InControlRigs)
{
	const TWeakPtr<ISequencer> Sequencer = SequencerAttr.Get();
	if (const TSharedPtr<ISequencer> SequencerPin = Sequencer.Pin())
	{
		ObjectSelection.Setup(InControlRigs, Sequencer);
	}
}

void FControlRigTweenModel::StartBlendOperation()
{
	KeySelection.KeyMap.Empty(KeySelection.KeyMap.Num());
	ObjectSelection.ChannelsArray.Empty(ObjectSelection.ChannelsArray.Num());
	
	const TWeakPtr<ISequencer> Sequencer = SequencerAttr.Get();
	const TSharedPtr<ISequencer> SequencerPin = Sequencer.Pin();
	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorFromSequencer(SequencerPin);
	if (!CurveEditor)
	{
		return;
	}

	KeySelection = TweeningUtilsEditor::FContiguousKeyMapping(*CurveEditor);
	if (KeySelection.KeyMap.IsEmpty())
	{
		ObjectSelection.Setup(Sequencer, ControlRigMode);
	}
}

bool FControlRigTweenModel::DoBlend(float InNormalizedValue)
{
	const TWeakPtr<ISequencer> Sequencer = SequencerAttr.Get();
	const TSharedPtr<ISequencer> SequencerPin = Sequencer.Pin();
	const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorFromSequencer(SequencerPin);
	if (!CurveEditor)
	{
		return false;
	}

	const float ScaledBlendValue = ScaleBlendValue(InNormalizedValue); 
	if (!KeySelection.KeyMap.IsEmpty())
	{
		return TweeningUtilsEditor::BlendCurves(ScaledBlendValue, *CurveEditor, KeySelection, [this](const TweeningUtilsEditor::FKeyBlendInfo& InBlendInfo)
		{
			return GetTweenFunction().Blend(InBlendInfo);
		});
	}

	if (!ObjectSelection.ChannelsArray.IsEmpty())
	{
		const FFrameTime FrameTime = SequencerPin->GetLocalTime().Time;
		const FFrameRate TickResolution = SequencerPin->GetFocusedTickResolution();
		
		bool bDidBlend = false;
		for (const FControlRigObjectSelection::FObjectChannels& ObjectChannels : ObjectSelection.ChannelsArray)
		{
			if (ObjectChannels.Section)
			{
				ObjectChannels.Section->Modify();
			}
			for (int32 Index = 0; Index < ObjectChannels.KeyBounds.Num(); ++Index)
			{
				if (ObjectChannels.KeyBounds[Index].bValid)
				{
					const double PreviousValue = ObjectChannels.KeyBounds[Index].PreviousValue;
					const double PreviousTime = TickResolution.AsSeconds(FFrameTime(ObjectChannels.KeyBounds[Index].PreviousFrame));
					const double NextValue = ObjectChannels.KeyBounds[Index].NextValue;
					const double NextTime = TickResolution.AsSeconds(FFrameTime(ObjectChannels.KeyBounds[Index].NextFrame));
					const double CurrentValue = ObjectChannels.KeyBounds[Index].CurrentValue;
					const double CurrentTime = TickResolution.AsSeconds(FFrameTime(ObjectChannels.KeyBounds[Index].CurrentFrame));

					const FVector2d BeforeBlendRange { PreviousTime, PreviousValue };
					const FVector2d AfterBlendRange { NextTime, NextValue };
					const FVector2d Current { CurrentTime, CurrentValue };
					
					// First and last blended are the same as current since we're only blending a single key
					const TweeningUtilsEditor::FKeyBlendInfo BlendStruct(
						BeforeBlendRange, Current, // Current is the last key to blend
						// Key before current, current, and after current key
						BeforeBlendRange, Current, AfterBlendRange, 
						Current, AfterBlendRange, // Current is also the last key to blend
						ScaledBlendValue
						);
					const double NewValue = GetTweenFunction().Blend(BlendStruct);
					using namespace UE::MovieScene;
					if (ObjectChannels.KeyBounds[Index].FloatChannel)
					{
						const EMovieSceneKeyInterpolation KeyInterpolation = GetInterpolationMode(ObjectChannels.KeyBounds[Index].FloatChannel, FrameTime.GetFrame(), SequencerPin->GetKeyInterpolation());
						AddKeyToChannel(ObjectChannels.KeyBounds[Index].FloatChannel, FrameTime.GetFrame(), (float)NewValue, KeyInterpolation);
					}
					else if (ObjectChannels.KeyBounds[Index].DoubleChannel)
					{
						const EMovieSceneKeyInterpolation KeyInterpolation = GetInterpolationMode(ObjectChannels.KeyBounds[Index].DoubleChannel, FrameTime.GetFrame(), SequencerPin->GetKeyInterpolation());
						AddKeyToChannel(ObjectChannels.KeyBounds[Index].DoubleChannel, FrameTime.GetFrame(), NewValue, KeyInterpolation);
					}
					bDidBlend = true;
				}
			}
		}
		return bDidBlend;
	}

	return false;
}
}
