// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveEditorTypes.h"
#include "Channels/MovieSceneChannelData.h"
#include "Channels/MovieSceneChannelHandle.h"
#include "EaseCurveKeyCache.h"

class FCurveEditor;
class FCurveModel;
class ISequencer;
class UMovieSceneSection;
struct FCurveEditorSelection;
struct FEaseCurveTangents;
struct FKeyHandle;
struct FMovieSceneChannelHandle;

namespace UE::Sequencer
{
	class FChannelModel;
	class FSequencerSelection;
}

namespace UE::EaseCurveTool
{

enum class EEaseCurveToolOperation : uint8;

struct FEaseCurveKeySelection
{
	/** Constructs an empty ease curve key selection */
	FEaseCurveKeySelection() {}
	/** Constructs an ease curve key selection from a sequencer key selection */
	FEaseCurveKeySelection(const TSharedPtr<ISequencer>& InSequencer);

	void ForEachEaseableKey(const bool bInIncludeEqualValueKeys
		, const TFunctionRef<bool(const FKeyHandle& /*InKeyHandle*/
		, const FKeyHandle& /*InNextKeyHandle*/
		, const FMovieSceneChannelHandle& /*InChannelHandle*/
		, const TVariant<TObjectPtr<UMovieSceneSection>, FCurveModel*>&)>& InCallable);

	template <class InChannelType, class InValueType>
	bool CheckMatchingValues(const bool bInIncludeEqualValueKeys
		, const FMovieSceneChannelHandle& InChannelHandle
		, const TArray<FKeyHandle>& InKeyHandles
		, const TVariant<TObjectPtr<UMovieSceneSection>, FCurveModel*>& InObjectToModify
		, const TFunctionRef<bool(const FKeyHandle& /*InKeyHandle*/
			, const FKeyHandle& /*InNextKeyHandle*/
			, const FMovieSceneChannelHandle& /*InChannelHandle*/
			, const TVariant<TObjectPtr<UMovieSceneSection>, FCurveModel*>&)>& InCallable)
	{
		if (!InChannelHandle.Get())
		{
			return false;
		}
		
		TMovieSceneChannelHandle<InChannelType> Channel = InChannelHandle.Cast<InChannelType>();
		TMovieSceneChannelData<InValueType> ChannelData = Channel.Get()->GetData();

		const TArrayView<InValueType> ChannelValues = ChannelData.GetValues();
		const int32 KeyCount = ChannelValues.Num();

		for (const FKeyHandle& KeyHandle : InKeyHandles)
		{
			if (KeyHandle == FKeyHandle::Invalid())
			{
				continue;
			}

			const int32 KeyIndex = ChannelData.GetIndex(KeyHandle);
			if (KeyIndex == INDEX_NONE)
			{
				continue;
			}

			// If there is no key after the selected key, we don't need to process.
			// The arrive tangents of this key will be set by the previous key's processing.
			int32 NextKeyIndex = KeyIndex + 1;
			NextKeyIndex = (NextKeyIndex < KeyCount) ? NextKeyIndex : INDEX_NONE;
			if (NextKeyIndex == INDEX_NONE)
			{
				continue;
			}

			// Need to check if the next key index is valid, otherwise GetHandle() will fail.
			const FKeyHandle NextKeyHandle = ChannelData.GetHandle(NextKeyIndex);
			if (NextKeyHandle == FKeyHandle::Invalid())
			{
				continue;
			}

			if (!bInIncludeEqualValueKeys && ChannelValues[KeyIndex].Value == ChannelValues[NextKeyIndex].Value)
			{
				continue;
			}

			if (!InCallable(KeyHandle, NextKeyHandle, InChannelHandle, InObjectToModify))
			{
				return false;
			}
		}

		return true;
	}

	FEaseCurveTangents AverageTangents(const FFrameRate& InDisplayRate
		, const FFrameRate& InTickResolution
		, const bool bInAutoFlipTangents
		, const bool bInFirstOnly = false);

	void SetTangents(const FEaseCurveTangents& InTangents
		, const EEaseCurveToolOperation InOperation
		, const FFrameRate& InDisplayRate
		, const FFrameRate& InTickResolution
		, const bool bInAutoFlipTangents);

	const TMap<FName, FEaseCurveKeyCache>& GetSequencerChannelKeyData() const
	{
		return SequencerKeyData;
	}

	const TMap<FCurveModelID, FEaseCurveKeyCache>& GetCurveEditorChannelKeyData() const
	{
		return CurveEditorKeyData;
	}

	int32 GetTotalSelectedKeys() const
	{
		return TotalSelectedKeys;
	}

	/** @return True if there is only one selected key and it is the last key of the channel. */
	bool IsLastOnlySelectedKey() const
	{
		return bIsLastOnlySelectedKey;
	}

	/** @return True if all selected keys are detected to be ease curves (broken, weighted, cubic tangents). */
	bool AreAllEaseCurves() const
	{
		return bAreAllEaseCurves;
	}

	bool IsCurveEditorSelection() const
	{
		return !CurveEditorKeyData.IsEmpty();
	}

	int32 GetKeyChannelCount() const;

protected:
	bool ProcessSequencerKeySelection(const TSharedPtr<Sequencer::FSequencerSelection>& InSequencerSelection, const FKeyHandle InKey);
	bool ProcessCurveEditorKeySelection(FCurveModel& CurveModel, const FMovieSceneChannelHandle& ChannelHandle, const FKeyHandle& InKey);

	TMap<FName, FEaseCurveKeyCache> SequencerKeyData;
	TMap<FCurveModelID, FEaseCurveKeyCache> CurveEditorKeyData;

	int32 TotalSelectedKeys = 0;

	bool bIsLastOnlySelectedKey = false;

	bool bAreAllEaseCurves = true;
};

} // namespace UE::EaseCurveTool
