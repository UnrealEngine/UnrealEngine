// Copyright Epic Games, Inc. All Rights Reserved.

#include "KeyHelperUtils.h"
#include "IKeyArea.h"
#include "ISequencer.h"
#include "ScopedTransaction.h"
#include "Sequencer.h"
#include "SequencerSelectedKey.h"

#define LOCTEXT_NAMESPACE "KeyHelperUtils"

namespace UE::Sequencer::KeyHelperUtils
{

void CollectKeysRelativeToTime(const TSet<TWeakViewModelPtr<FChannelModel>>& InWeakChannelModels
	, const TRange<FFrameNumber>& InRange, TSet<FSequencerSelectedKey>& OutSelectedKeys)
{
	TArray<FKeyHandle> KeyHandles;

	for (const TWeakViewModelPtr<FChannelModel>& WeakChannelModel : InWeakChannelModels)
	{
		const TSharedPtr<FChannelModel> ChannelModel = WeakChannelModel.Pin();
		if (!ChannelModel)
		{
			continue;
		}

		const TSharedPtr<IKeyArea> KeyArea = ChannelModel->GetKeyArea();
		if (!KeyArea)
		{
			continue;
		}

		KeyHandles.Reset();
		KeyArea->GetKeyHandles(KeyHandles, InRange);
		
		if (KeyHandles.IsEmpty())
		{
			continue;
		}

		UMovieSceneSection* const Section = KeyArea->GetOwningSection();
		if (!Section)
		{
			continue;
		}

		for (const FKeyHandle KeyHandle : KeyHandles)
		{
			OutSelectedKeys.Add(FSequencerSelectedKey(*Section, ChannelModel, KeyHandle));
		}
	}
}

void TransformKeySelection(ISequencer& InSequencer
	, const TSet<FSequencerSelectedKey>& InKeys
	, const FFrameTime& InDeltaTime
	, const float InScale)
{
	using namespace UE::Sequencer;

	if (InKeys.IsEmpty())
	{
		return;
	}

	bool bAnythingChanged = false;

	const FFrameTime OriginTime = InSequencer.GetLocalTime().Time;
	const bool bApplyScale = (InScale != 0.f);

	TArray<FSequencerSelectedKey> SelectedKeys;
	SelectedKeys.Reserve(InKeys.Num());
	SelectedKeys.Append(InKeys.Array());
	if (SelectedKeys.IsEmpty())
	{
		return;
	}

	FSelectedKeysByChannel KeysByChannel(MakeArrayView(SelectedKeys));

	if (KeysByChannel.SelectedChannels.IsEmpty())
	{
		return;
	}

	TMap<UMovieSceneSection*, TRange<FFrameNumber>> SectionToNewBounds;
	TArray<TPair<FSelectedChannelInfo*, TArray<FFrameNumber>>> DeferredNewTimesByChannel;

	SectionToNewBounds.Reserve(KeysByChannel.SelectedChannels.Num());
	if (bApplyScale)
	{
		DeferredNewTimesByChannel.Reserve(KeysByChannel.SelectedChannels.Num());
	}

	auto UpdateSectionBounds = [&SectionToNewBounds]
		(UMovieSceneSection* InSection, FFrameTime InLowestFrameTime, FFrameTime InHighestFrameTime)
	{
		TRange<FFrameNumber>* NewSectionBounds = SectionToNewBounds.Find(InSection);
		if (!NewSectionBounds)
		{
			InSection->Modify();
			NewSectionBounds = &SectionToNewBounds.Add(InSection, InSection->GetRange());
		}
		*NewSectionBounds = TRange<FFrameNumber>::Hull(
			*NewSectionBounds,
			TRange<FFrameNumber>(InLowestFrameTime.GetFrame(), InHighestFrameTime.GetFrame() + 1)
		);
	};

	auto TransformTimesAndComputeBounds = [OriginTime, InDeltaTime, InScale, bApplyScale]
		(TArray<FFrameNumber>& InOutTimes) -> TPair<FFrameTime, FFrameTime>
	{
		check(!InOutTimes.IsEmpty());

		FFrameTime LowestFrameTime = InOutTimes[0];
		FFrameTime HighestFrameTime = InOutTimes[0];

		for (FFrameNumber& Time : InOutTimes)
		{
			const FFrameTime KeyTime = Time;

			Time = bApplyScale
				? (OriginTime + InDeltaTime + (KeyTime - OriginTime) * InScale).FloorToFrame()
				: (KeyTime + InDeltaTime).FloorToFrame();

			if (Time < LowestFrameTime)
			{
				LowestFrameTime = Time;
			}
			if (Time > HighestFrameTime)
			{
				HighestFrameTime = Time;
			}
		}

		return TPair<FFrameTime, FFrameTime>(LowestFrameTime, HighestFrameTime);
	};

	const FScopedTransaction TransformSelectionTransaction(LOCTEXT("TransformSelection_Transaction", "Transform Selection"));

	for (FSelectedChannelInfo& ChannelInfo : KeysByChannel.SelectedChannels)
	{
		if (!ChannelInfo.OwningSection || ChannelInfo.KeyHandles.IsEmpty())
		{
			continue;
		}

		UMovieSceneSection* const Section = ChannelInfo.OwningSection;
		if (Section->IsLocked() || Section->IsReadOnly())
		{
			continue;
		}

		FMovieSceneChannel* const Channel = ChannelInfo.Channel.Get();
		if (!Channel)
		{
			continue;
		}

		TArray<FFrameNumber> ImmediateNewTimes;
		TArray<FFrameNumber>* NewTimes = &ImmediateNewTimes;
		if (bApplyScale)
		{
			DeferredNewTimesByChannel.Add(TPair<FSelectedChannelInfo*, TArray<FFrameNumber>>(&ChannelInfo, TArray<FFrameNumber>()));
			NewTimes = &DeferredNewTimesByChannel.Last().Value;
		}

		NewTimes->SetNum(ChannelInfo.KeyHandles.Num());
		Channel->GetKeyTimes(ChannelInfo.KeyHandles, *NewTimes);

		const TPair<FFrameTime, FFrameTime> Bounds = TransformTimesAndComputeBounds(*NewTimes);

		UpdateSectionBounds(Section, Bounds.Key, Bounds.Value);
		bAnythingChanged = true;

		if (!bApplyScale)
		{
			Channel->SetKeyTimes(ChannelInfo.KeyHandles, *NewTimes);
		}
	}

	if (bApplyScale)
	{
		for (TPair<FSelectedChannelInfo*, TArray<FFrameNumber>>& Pair : DeferredNewTimesByChannel)
		{
			FSelectedChannelInfo* const ChannelInfo = Pair.Key;
			if (!ChannelInfo || ChannelInfo->KeyHandles.IsEmpty())
			{
				continue;
			}

			FMovieSceneChannel* const Channel = ChannelInfo->Channel.Get();
			if (!Channel)
			{
				continue;
			}

			Channel->SetKeyTimes(ChannelInfo->KeyHandles, Pair.Value);
		}
	}

	for (TPair<UMovieSceneSection*, TRange<FFrameNumber>>& Pair : SectionToNewBounds)
	{
		Pair.Key->SetRange(Pair.Value);
	}

	for (TPair<UMovieSceneSection*, TRange<FFrameNumber>>& Pair : SectionToNewBounds)
	{
		if (UMovieSceneTrack* Track = Pair.Key->GetTypedOuter<UMovieSceneTrack>())
		{
			Track->OnSectionMoved(*Pair.Key, FMovieSceneSectionMovedParams(EPropertyChangeType::ValueSet));
		}
	}

	if (bAnythingChanged)
	{
		InSequencer.NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	}
}

bool TransformSelectedOrRelativeKeys(ISequencer& InSequencer
	, const TSet<TWeakViewModelPtr<FChannelModel>>& InWeakChannels
	, const TSet<FSequencerSelectedKey>& InSelectedKeys
	, const FFrameTime InDeltaTime
	, const float InScale)
{
	TSet<FSequencerSelectedKey> KeysToTransform = InSelectedKeys;

	if (KeysToTransform.IsEmpty())
	{
		const FFrameNumber ScrubFrame = InSequencer.GetLocalTime().Time.FloorToFrame();
		const bool bMoveLeft = InDeltaTime < FFrameTime(0);
		const TRange<FFrameNumber> Range = bMoveLeft
			? TRange<FFrameNumber>(
				TRangeBound<FFrameNumber>::Open(),
				TRangeBound<FFrameNumber>::Exclusive(ScrubFrame))
			: TRange<FFrameNumber>(
				TRangeBound<FFrameNumber>::Inclusive(ScrubFrame),
				TRangeBound<FFrameNumber>::Open());

		CollectKeysRelativeToTime(InWeakChannels, Range, KeysToTransform);
	}

	if (KeysToTransform.IsEmpty())
	{
		return false;
	}

	TransformKeySelection(InSequencer, KeysToTransform, InDeltaTime, InScale);

	return true;
}

} // namespace UE::Sequencer::KeyHelperUtils

#undef LOCTEXT_NAMESPACE
