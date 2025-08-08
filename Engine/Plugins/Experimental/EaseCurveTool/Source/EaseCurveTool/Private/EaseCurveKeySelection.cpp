// Copyright Epic Games, Inc. All Rights Reserved.

#include "EaseCurveKeySelection.h"
#include "Channels/ChannelCurveModel.h"
#include "Channels/MovieSceneChannel.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "CurveEditor.h"
#include "EaseCurveTangents.h"
#include "EaseCurveTool.h"
#include "EaseCurveToolUtils.h"
#include "IKeyArea.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "ScopedTransaction.h"
#include "MVVM/ViewModels/SequenceModel.h"

using namespace UE::Sequencer;

namespace UE::EaseCurveTool
{

template <class InChannelType, class InChannelValue>
void NormalizeChannelValues(const FKeyHandle& InKeyHandle, const FKeyHandle& InNextKeyHandle
	, const FMovieSceneChannelHandle& InChannelHandle
	, const bool bInAutoFlipTangents
	, const FFrameRate& InDisplayRate, const FFrameRate& InTickResolution
	, TArray<FEaseCurveTangents>& OutKeySetTangents
	, TArray<FEaseCurveTangents>& OutChangingTangents)
{
	TMovieSceneChannelHandle<InChannelType> Channel = InChannelHandle.Cast<InChannelType>();
	TMovieSceneChannelData<InChannelValue> ChannelData = Channel.Get()->GetData();

	const TArrayView<InChannelValue> ChannelValues = ChannelData.GetValues();
	const TArrayView<FFrameNumber> ChannelTimes = ChannelData.GetTimes();

	const int32 KeyIndex = ChannelData.GetIndex(InKeyHandle);
	const int32 NextKeyIndex = ChannelData.GetIndex(InNextKeyHandle);

	// If there is a key frame after this key frame that we are editing, we check if the that key frame value is less
	// than or greater than this key frame value. If less, flip the tangent (if option is set).
	const bool bIncreasingValue = ChannelValues[NextKeyIndex].Value >= ChannelValues[KeyIndex].Value;

	FEaseCurveTangents Tangents = FEaseCurveTangents(ChannelValues[KeyIndex], ChannelValues[NextKeyIndex]);

	if (bInAutoFlipTangents && !bIncreasingValue)
	{
		Tangents.Start *= -1.f;
		Tangents.End *= -1.f;
	}

	// Scale time/value to normalized tangent range
	FEaseCurveTangents ScaledTangents = Tangents;
	ScaledTangents.Normalize(ChannelTimes[KeyIndex], ChannelValues[KeyIndex].Value
		, ChannelTimes[NextKeyIndex], ChannelValues[NextKeyIndex].Value
		, InDisplayRate, InTickResolution);

	OutKeySetTangents.Add(ScaledTangents);
	if (ChannelValues[KeyIndex].Value != ChannelValues[NextKeyIndex].Value)
	{
		OutChangingTangents.Add(ScaledTangents);
	}
}

template <class InChannelType, class InValueType>
void SetChannelValues(const FEaseCurveTangents& InTangents
	, const EEaseCurveToolOperation InOperation
	, const FKeyHandle& InKeyHandle, const FKeyHandle& InNextKeyHandle
	, const FMovieSceneChannelHandle& InChannelHandle
	, const bool bInAutoFlipTangents
	, const FFrameRate& InDisplayRate, const FFrameRate& InTickResolution
	, const TVariant<TObjectPtr<UMovieSceneSection>, FCurveModel*>& InObjectToModify)
{
	TMovieSceneChannelHandle<InChannelType> Channel = /*InChannelData.ChannelHandle*/InChannelHandle.Cast<InChannelType>();
	TMovieSceneChannelData<InValueType> ChannelData = Channel.Get()->GetData();
	TMovieSceneChannelHandle<FMovieSceneDoubleChannel> DoubleChannel;
	TArrayView<InValueType> ChannelValues = ChannelData.GetValues();
	const TArrayView<FFrameNumber> ChannelTimes = ChannelData.GetTimes();

	const int32 KeyIndex = ChannelData.GetIndex(InKeyHandle);
	const int32 NextKeyIndex = ChannelData.GetIndex(InNextKeyHandle);

	FEaseCurveTangents ScaledTangents = InTangents;

	// If there is a key frame after this key frame that we are editing, we check if the that key frame value is less
	// than or greater than this key frame value. If less, flip the tangent (if option is set).
	const bool bIncreasingValue = ChannelValues[NextKeyIndex].Value >= ChannelValues[KeyIndex].Value;

	if (bInAutoFlipTangents && !bIncreasingValue)
	{
		ScaledTangents.Start *= -1.f;
		ScaledTangents.End *= -1.f;
	}

	// Scale normalized tangents to time/value range
	ScaledTangents.ScaleUp(ChannelTimes[KeyIndex], ChannelValues[KeyIndex].Value
		, ChannelTimes[NextKeyIndex], ChannelValues[NextKeyIndex].Value
		, InDisplayRate, InTickResolution);

	const FScopedTransaction Transaction(NSLOCTEXT("EaseCurveTool", "SetSequencerCurveTangents", "Set Sequencer Curve Tangents"));

	// Mark the section as changed to force the curve editor to update its display
	if (InObjectToModify.IsType<TObjectPtr<UMovieSceneSection>>())
	{
		if (const TObjectPtr<UMovieSceneSection> SectionToModify = InObjectToModify.Get<TObjectPtr<UMovieSceneSection>>())
		{
			SectionToModify->Modify();
			SectionToModify->MarkAsChanged();
		}
	}
	else if (InObjectToModify.IsType<FCurveModel*>())
	{
		if (FCurveModel* const CurveModelToModify = InObjectToModify.Get<FCurveModel*>())
		{
			CurveModelToModify->Modify();
			//CurveModelToModify->MarkAsChanged();
		}
	}

	// Set this keys leave tangent
	if (InOperation == EEaseCurveToolOperation::Out || InOperation == EEaseCurveToolOperation::InOut)
	{
		ChannelValues[KeyIndex].InterpMode = ERichCurveInterpMode::RCIM_Cubic;
		ChannelValues[KeyIndex].Tangent.TangentWeightMode = ERichCurveTangentWeightMode::RCTWM_WeightedBoth;
		ChannelValues[KeyIndex].TangentMode = ERichCurveTangentMode::RCTM_Break;
		ChannelValues[KeyIndex].Tangent.LeaveTangent = ScaledTangents.Start;
		ChannelValues[KeyIndex].Tangent.LeaveTangentWeight = ScaledTangents.StartWeight;
	}

	// Set the next keys arrive tangent
	if (NextKeyIndex != INDEX_NONE && (InOperation == EEaseCurveToolOperation::In || InOperation == EEaseCurveToolOperation::InOut))
	{
		ChannelValues[NextKeyIndex].InterpMode = ERichCurveInterpMode::RCIM_Cubic;
		ChannelValues[NextKeyIndex].Tangent.TangentWeightMode = ERichCurveTangentWeightMode::RCTWM_WeightedBoth;
		ChannelValues[NextKeyIndex].TangentMode = ERichCurveTangentMode::RCTM_Break;
		ChannelValues[NextKeyIndex].Tangent.ArriveTangent = ScaledTangents.End;
		ChannelValues[NextKeyIndex].Tangent.ArriveTangentWeight = ScaledTangents.EndWeight;
	}
}

FEaseCurveKeySelection::FEaseCurveKeySelection(const TSharedPtr<ISequencer>& InSequencer)
{
	if (!InSequencer.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencerEditorViewModel> SequencerViewModel = InSequencer->GetViewModel();
	if (!SequencerViewModel.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencerSelection> SequencerSelection = SequencerViewModel->GetSelection();
	if (!SequencerSelection.IsValid())
	{
		return;
	}

	bAreAllEaseCurves = true;

	bool bCurveEditorSelection = false;
	
	if (const TSharedPtr<FCurveEditor> CurveEditor = GetCurveEditorFromSequencer(InSequencer.ToSharedRef()))
	{
		const FCurveEditorSelection& CurveEditorSelection = CurveEditor->GetSelection();
		const TMap<FCurveModelID, FKeyHandleSet> SelectedKeys = CurveEditorSelection.GetAll();
		if (!SelectedKeys.IsEmpty())
		{
			const TMap<FCurveModelID, TUniquePtr<FCurveModel>>& Curves = CurveEditor->GetCurves();

			for (const TPair<FCurveModelID, FKeyHandleSet>& SelectedKeyPair : SelectedKeys)
			{
				const TUniquePtr<FCurveModel>* CurveModelPtr = Curves.Find(SelectedKeyPair.Key);
				if (!CurveModelPtr)
				{
					continue;
				}

				for (const FKeyHandle& SelectedKey : SelectedKeyPair.Value.AsArray())
				{
					const TViewModelPtr<FChannelModel> ChannelModel = SequencerSelection->KeySelection.GetModelForKey(SelectedKey);
					const TSharedPtr<IKeyArea> KeyArea = ChannelModel.IsValid() ? ChannelModel->GetKeyArea() : nullptr;
					if (ChannelModel.IsValid() && KeyArea.IsValid())
					{
						const FMovieSceneChannelHandle& ChannelHandle = KeyArea->GetChannel();
						if (!ProcessCurveEditorKeySelection(*CurveModelPtr->Get(), ChannelHandle, SelectedKey))
						{
							bAreAllEaseCurves = false;
							break;
						}
						else
						{
							bCurveEditorSelection = true;
						}
					}
				}
			}
		}
	}

	if (!bCurveEditorSelection)
	{
		for (const FKeyHandle Key : SequencerSelection->KeySelection)
		{
			if (!ProcessSequencerKeySelection(SequencerSelection, Key))
			{
				bAreAllEaseCurves = false;
				break;
			}
		}
	}
}

bool FEaseCurveKeySelection::ProcessSequencerKeySelection(const TSharedPtr<FSequencerSelection>& InSequencerSelection, const FKeyHandle InKey)
{
	if (!InSequencerSelection.IsValid() || InKey == FKeyHandle::Invalid())
	{
		return false;
	}

	const TViewModelPtr<FChannelModel> ChannelModel = InSequencerSelection->KeySelection.GetModelForKey(InKey);
	if (!ChannelModel.IsValid())
	{
		return false;
	}

	const TSharedPtr<IKeyArea> KeyArea = ChannelModel->GetKeyArea();
	if (!KeyArea.IsValid())
	{
		return false;
	}

	const FMovieSceneChannelHandle& ChannelHandle = KeyArea->GetChannel();

	const FString PathName = IOutlinerExtension::GetPathName(ChannelModel);
	const FString ChannelName = ChannelModel->GetChannelName().ToString();
	const FName FullPathMapKey = FName(PathName + ChannelName);

	FEaseCurveKeyCache& Entry = SequencerKeyData.FindOrAdd(FullPathMapKey);
	Entry.ObjectToModify.Emplace<TObjectPtr<UMovieSceneSection>>(ChannelModel->GetSection());
	Entry.ChannelHandle = ChannelHandle;
	Entry.KeyHandles.Add(InKey);

	TotalSelectedKeys++;

	const int32 AllKeyCount = ChannelHandle.Get()->GetNumKeys();
	const int32 SelectedKeyCount = Entry.KeyHandles.Num();

	if (SelectedKeyCount == 1 && TotalSelectedKeys == 1)
	{
		const int32 KeyIndex = ChannelHandle.Get()->GetIndex(Entry.KeyHandles[0]);
		if (KeyIndex == AllKeyCount - 1)
		{
			bIsLastOnlySelectedKey = true;
		}
	}

	if (!Entry.CanEaseCurveKey(InKey))
	{
		return false;
	}

	const FName ChannelTypeName = Entry.ChannelHandle.GetChannelTypeName();
	if (ChannelTypeName == FMovieSceneDoubleChannel::StaticStruct()->GetFName())
	{
		if (!FEaseCurveKeyCache::HasWeightedBrokenTangents<FMovieSceneDoubleChannel, FMovieSceneDoubleValue>(InKey, ChannelHandle))
		{
			return false;
		}
	}
	else if (ChannelTypeName == FMovieSceneFloatChannel::StaticStruct()->GetFName())
	{
		if (!FEaseCurveKeyCache::HasWeightedBrokenTangents<FMovieSceneFloatChannel, FMovieSceneFloatValue>(InKey, ChannelHandle))
		{
			return false;
		}
	}

	return true;
}

bool FEaseCurveKeySelection::ProcessCurveEditorKeySelection(FCurveModel& CurveModel, const FMovieSceneChannelHandle& ChannelHandle, const FKeyHandle& InKey)
{
	if (!ChannelHandle.Get())
	{
		return false;
	}

	bool bIsEaseCurve = true;

	const FName ChannelTypeName = ChannelHandle.GetChannelTypeName();
	if (ChannelTypeName == FMovieSceneDoubleChannel::StaticStruct()->GetFName())
	{
		if (!FEaseCurveKeyCache::HasWeightedBrokenTangents<FMovieSceneDoubleChannel, FMovieSceneDoubleValue>(InKey, ChannelHandle))
		{
			bIsEaseCurve = false;
		}
	}
	else if (ChannelTypeName == FMovieSceneFloatChannel::StaticStruct()->GetFName())
	{
		if (!FEaseCurveKeyCache::HasWeightedBrokenTangents<FMovieSceneFloatChannel, FMovieSceneFloatValue>(InKey, ChannelHandle))
		{
			bIsEaseCurve = false;
		}
	}

	const FCurveModelID CurveId = CurveModel.GetId().GetValue();

	FEaseCurveKeyCache& Entry = CurveEditorKeyData.FindOrAdd(CurveId);
	Entry.ObjectToModify.Emplace<FCurveModel*>(&CurveModel);
	Entry.ChannelHandle = ChannelHandle;
	Entry.KeyHandles.Add(InKey);

	TotalSelectedKeys++;

	const int32 AllKeyCount = ChannelHandle.Get()->GetNumKeys();
	const int32 SelectedKeyCount = Entry.KeyHandles.Num();

	if (SelectedKeyCount == 1 && TotalSelectedKeys == 1)
	{
		const int32 KeyIndex = ChannelHandle.Get()->GetIndex(Entry.KeyHandles[0]);
		if (KeyIndex == AllKeyCount - 1)
		{
			bIsLastOnlySelectedKey = true;
		}
	}

	return bIsEaseCurve;
}

void FEaseCurveKeySelection::ForEachEaseableKey(const bool bInIncludeEqualValueKeys
	, const TFunctionRef<bool(const FKeyHandle& /*InKeyHandle*/
		, const FKeyHandle& /*InNextKeyHandle*/
		, const FMovieSceneChannelHandle& /*InChannelHandle*/
		, const TVariant<TObjectPtr<UMovieSceneSection>, FCurveModel*>&)>& InCallable)
{
	if (!SequencerKeyData.IsEmpty())
	{
		for (const TPair<FName, FEaseCurveKeyCache>& ChannelEntry : SequencerKeyData)
		{
			const FName ChannelTypeName = ChannelEntry.Value.ChannelHandle.GetChannelTypeName();
			if (ChannelTypeName == FMovieSceneDoubleChannel::StaticStruct()->GetFName())
			{
				if (!CheckMatchingValues<FMovieSceneDoubleChannel, FMovieSceneDoubleValue>(bInIncludeEqualValueKeys
					, ChannelEntry.Value.ChannelHandle
					, ChannelEntry.Value.KeyHandles
					, ChannelEntry.Value.ObjectToModify
					, InCallable))
				{
					return;
				}
			}
			else if (ChannelTypeName == FMovieSceneFloatChannel::StaticStruct()->GetFName())
			{
				if (!CheckMatchingValues<FMovieSceneFloatChannel, FMovieSceneFloatValue>(bInIncludeEqualValueKeys
					, ChannelEntry.Value.ChannelHandle
					, ChannelEntry.Value.KeyHandles
					, ChannelEntry.Value.ObjectToModify
					, InCallable))
				{
					return;
				}
			}
		}
	}

	if (!CurveEditorKeyData.IsEmpty())
	{
		for (const TPair<FCurveModelID, FEaseCurveKeyCache>& Entry : CurveEditorKeyData)
		{
			const FName ChannelTypeName = Entry.Value.ChannelHandle.GetChannelTypeName();
			if (ChannelTypeName == FMovieSceneDoubleChannel::StaticStruct()->GetFName())
			{
				if (!CheckMatchingValues<FMovieSceneDoubleChannel, FMovieSceneDoubleValue>(bInIncludeEqualValueKeys
					, Entry.Value.ChannelHandle
					, Entry.Value.KeyHandles
					, Entry.Value.ObjectToModify
					, InCallable))
				{
					return;
				}
			}
			else if (ChannelTypeName == FMovieSceneFloatChannel::StaticStruct()->GetFName())
			{
				if (!CheckMatchingValues<FMovieSceneFloatChannel, FMovieSceneFloatValue>(bInIncludeEqualValueKeys
					, Entry.Value.ChannelHandle
					, Entry.Value.KeyHandles
					, Entry.Value.ObjectToModify
					, InCallable))
				{
					return;
				}
			}
		}
	}
}

FEaseCurveTangents FEaseCurveKeySelection::AverageTangents(const FFrameRate& InDisplayRate
	, const FFrameRate& InTickResolution
	, const bool bInAutoFlipTangents
	, const bool bInFirstOnly)
{
	TArray<FEaseCurveTangents> KeySetTangents;
	TArray<FEaseCurveTangents> ChangingTangents;

	ForEachEaseableKey(/*bInIncludeEqualValueKeys=*/true
		, [&InDisplayRate, &InTickResolution, bInAutoFlipTangents, bInFirstOnly, &KeySetTangents, &ChangingTangents]
			(const FKeyHandle& InKeyHandle
			, const FKeyHandle& InNextKeyHandle
			, const FMovieSceneChannelHandle& InChannelHandle
			, const TVariant<TObjectPtr<UMovieSceneSection>, FCurveModel*>& InObjectToModify)
		{
			const FName ChannelTypeName = InChannelHandle.GetChannelTypeName();
			if (ChannelTypeName == FMovieSceneDoubleChannel::StaticStruct()->GetFName())
			{
				NormalizeChannelValues<FMovieSceneDoubleChannel, FMovieSceneDoubleValue>(InKeyHandle, InNextKeyHandle, InChannelHandle
					, bInAutoFlipTangents, InDisplayRate, InTickResolution, KeySetTangents, ChangingTangents);
			}
			else if (ChannelTypeName == FMovieSceneFloatChannel::StaticStruct()->GetFName())
			{
				NormalizeChannelValues<FMovieSceneFloatChannel, FMovieSceneFloatValue>(InKeyHandle, InNextKeyHandle, InChannelHandle
					, bInAutoFlipTangents, InDisplayRate, InTickResolution, KeySetTangents, ChangingTangents);
			}

			return !bInFirstOnly;
		});

	return FEaseCurveTangents::Average(ChangingTangents);
}

void FEaseCurveKeySelection::SetTangents(const FEaseCurveTangents& InTangents
	, const EEaseCurveToolOperation InOperation
	, const FFrameRate& InDisplayRate
	, const FFrameRate& InTickResolution
	, const bool bInAutoFlipTangents)
{
	if (TotalSelectedKeys == 0)
	{
		return;
	}

	ForEachEaseableKey(/*bInIncludeEqualValueKeys=*/true, [&InDisplayRate, &InTickResolution, &InTangents, InOperation, bInAutoFlipTangents]
			(const FKeyHandle& InKeyHandle
			, const FKeyHandle& InNextKeyHandle
			, const FMovieSceneChannelHandle& InChannelHandle
			, const TVariant<TObjectPtr<UMovieSceneSection>, FCurveModel*>& InObjectToModify)
		{
			const FName ChannelTypeName = InChannelHandle.GetChannelTypeName();
			if (ChannelTypeName == FMovieSceneDoubleChannel::StaticStruct()->GetFName())
			{
				SetChannelValues<FMovieSceneDoubleChannel, FMovieSceneDoubleValue>(InTangents
					, InOperation, InKeyHandle, InNextKeyHandle, InChannelHandle
					, bInAutoFlipTangents, InDisplayRate, InTickResolution, InObjectToModify);
			}
			else if (ChannelTypeName == FMovieSceneFloatChannel::StaticStruct()->GetFName())
			{
				SetChannelValues<FMovieSceneFloatChannel, FMovieSceneFloatValue>(InTangents
					, InOperation, InKeyHandle, InNextKeyHandle, InChannelHandle
					, bInAutoFlipTangents, InDisplayRate, InTickResolution, InObjectToModify);
			}

			return true;
		});
}

int32 FEaseCurveKeySelection::GetKeyChannelCount() const
{
	const int32 CurveEditorKeyCount = CurveEditorKeyData.Num();
	if (CurveEditorKeyCount > 0)
	{
		return CurveEditorKeyCount;
	}

	const int32 SequencerKeyCount = SequencerKeyData.Num();
	if (SequencerKeyCount > 0)
	{
		return SequencerKeyCount;
	}

	return 0;
}

} // namespace UE::EaseCurveTool
