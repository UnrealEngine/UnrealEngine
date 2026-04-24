// Copyright Epic Games, Inc. All Rights Reserved.

#include "KeyHelperUtils.h"
#include "IKeyArea.h"
#include "ISequencer.h"
#include "ISequencerTrackEditor.h"
#include "MVVM/Extensions/IOutlinerExtension.h"
#include "MVVM/Extensions/ITrackExtension.h"
#include "MVVM/ViewModels/SequenceModel.h"
#include "MovieSceneSection.h"
#include "ScopedTransaction.h"
#include "Sequencer.h"
#include "SequencerCommonHelpers.h"
#include "SequencerSelectedKey.h"
#include "Tracks/MovieScene3DTransformTrack.h"

#define LOCTEXT_NAMESPACE "KeyHelperUtils"

namespace UE::Sequencer::KeyHelperUtils
{

bool HasKeysAtTime(const TSet<TWeakViewModelPtr<FChannelModel>>& InChannelModels, const FFrameNumber InTime)
{
	for (const TWeakViewModelPtr<FChannelModel>& WeakChannelModel : InChannelModels)
	{
		const TSharedPtr<FChannelModel> ChannelModel = WeakChannelModel.Pin();
		if (!ChannelModel.IsValid())
		{
			continue;
		}

		const TSharedPtr<IKeyArea> KeyArea = ChannelModel->GetKeyArea();
		if (!KeyArea.IsValid())
		{
			continue;
		}

		TArray<FKeyHandle> KeyHandles;
		KeyArea->GetKeyHandles(KeyHandles);
		if (KeyHandles.IsEmpty())
		{
			continue;
		}

		TArray<FFrameNumber> KeyTimes;
		KeyTimes.SetNumUninitialized(KeyHandles.Num());
		KeyArea->GetKeyTimes(KeyHandles, KeyTimes);

		for (const FFrameNumber KeyTime : KeyTimes)
		{
			if (KeyTime == InTime)
			{
				return true;
			}
		}
	}

	return false;
}

bool DeleteKeysAtTime(ISequencer& InSequencer, const TSet<TWeakViewModelPtr<FChannelModel>>& InChannelModels, const FFrameNumber InTime)
{
	bool bChanged = false;

	for (const TWeakViewModelPtr<FChannelModel>& WeakChannelModel : InChannelModels)
	{
		const TSharedPtr<FChannelModel> ChannelModel = WeakChannelModel.Pin();
		if (!ChannelModel.IsValid())
		{
			continue;
		}

		const TSharedPtr<IKeyArea> KeyArea = ChannelModel->GetKeyArea();
		if (!KeyArea.IsValid())
		{
			continue;
		}

		TArray<FKeyHandle> KeyHandles;
		KeyArea->GetKeyHandles(KeyHandles);
		if (KeyHandles.IsEmpty())
		{
			continue;
		}

		TArray<FFrameNumber> KeyTimes;
		KeyTimes.SetNumUninitialized(KeyHandles.Num());
		KeyArea->GetKeyTimes(KeyHandles, KeyTimes);

		TArray<FKeyHandle> MatchingKeyHandles;
		for (int32 KeyIndex = 0; KeyIndex < KeyHandles.Num(); ++KeyIndex)
		{
			if (KeyTimes[KeyIndex] == InTime)
			{
				MatchingKeyHandles.Add(KeyHandles[KeyIndex]);
			}
		}

		if (MatchingKeyHandles.IsEmpty())
		{
			continue;
		}

		if (UMovieSceneSection* Section = ChannelModel->GetSection())
		{
			Section->Modify();
		}

		KeyArea->DeleteKeys(MatchingKeyHandles, InTime);
		bChanged = true;
	}

	if (bChanged)
	{
		InSequencer.NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
	}

	return bChanged;
}

bool HasKeyableChannelModels(const TSet<TWeakViewModelPtr<FChannelModel>>& InChannelModels)
{
	for (const TWeakViewModelPtr<FChannelModel>& WeakChannelModel : InChannelModels)
	{
		const TSharedPtr<FChannelModel> ChannelModel = WeakChannelModel.Pin();
		if (ChannelModel.IsValid() && ChannelModel->GetKeyArea().IsValid())
		{
			return true;
		}
	}
	return false;
}

bool DoesChannelNameMatchTransformMask(const FName InChannelName, const EMovieSceneTransformChannel InChannel)
{
	if (InChannel == EMovieSceneTransformChannel::All || InChannel == EMovieSceneTransformChannel::AllTransform)
	{
		return true;
	}

	const FString ChannelName = InChannelName.ToString();

	auto HasAnyFlagsAndMatchesAnySuffix = [InChannel, &ChannelName]
		(const EMovieSceneTransformChannel InFlags, const TSet<FString>& InSuffixes)
	{
		if (!EnumHasAnyFlags(InChannel, InFlags))
		{
			return false;
		}

		for (const FString& Suffix : InSuffixes)
		{
			if (ChannelName == Suffix || ChannelName.EndsWith(Suffix))
			{
				return true;
			}
		}

		return false;
	};

	return HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::TranslationX, { TEXT("Location.X"), TEXT("Translation.X") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::TranslationY, { TEXT("Location.Y"), TEXT("Translation.Y") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::TranslationZ, { TEXT("Location.Z"), TEXT("Translation.Z") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::RotationX, { TEXT("Rotation.X"), TEXT("Rotation.Roll") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::RotationY, { TEXT("Rotation.Y"), TEXT("Rotation.Pitch") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::RotationZ, { TEXT("Rotation.Z"), TEXT("Rotation.Yaw") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::ScaleX, { TEXT("Scale.X") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::ScaleY, { TEXT("Scale.Y") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::ScaleZ, { TEXT("Scale.Z") })
		|| HasAnyFlagsAndMatchesAnySuffix(EMovieSceneTransformChannel::Weight, { TEXT("Weight") });
}

TSet<TWeakViewModelPtr<FChannelModel>> GetTransformChannelModels(const TSet<TWeakViewModelPtr<FChannelModel>>& InChannelModels
	, const EMovieSceneTransformChannel InChannel)
{
	TSet<TWeakViewModelPtr<FChannelModel>> OutChannelModels;

	for (const TWeakViewModelPtr<FChannelModel>& WeakChannelModel : InChannelModels)
	{
		const TSharedPtr<FChannelModel> ChannelModel = WeakChannelModel.Pin();
		if (!ChannelModel.IsValid())
		{
			continue;
		}

		const TViewModelPtr<ITrackExtension> TrackModel = ChannelModel->FindAncestorOfType<ITrackExtension>(/*bIncludeThis=*/true);
		if (!TrackModel.IsValid())
		{
			continue;
		}

		const TSharedPtr<ISequencerTrackEditor> TrackEditor = TrackModel->GetTrackEditor();
		if (TrackEditor.IsValid()
			&& TrackEditor->HasTransformKeyBindings()
			&& ChannelModel->GetKeyArea().IsValid()
			&& DoesChannelNameMatchTransformMask(ChannelModel->GetChannelName(), InChannel))
		{
			OutChannelModels.Add(WeakChannelModel);
		}
	}

	return OutChannelModels;
}

TSet<TWeakViewModelPtr<FChannelModel>> GetKeyableChannelModels(const TSet<TWeakViewModelPtr<IOutlinerExtension>>& InNodes)
{
	TSet<TWeakViewModelPtr<FChannelModel>> OutChannelModels;

	for (const TWeakViewModelPtr<IOutlinerExtension>& WeakNode : InNodes)
	{
		const TViewModelPtr<IOutlinerExtension> Node = WeakNode.Pin();
		if (!Node.IsValid())
		{
			continue;
		}

		TSet<TSharedPtr<FChannelModel>> Channels;
		SequencerHelpers::GetAllChannels(Node.AsModel(), Channels);

		for (const TSharedPtr<FChannelModel>& Channel : Channels)
		{
			if (!Channel.IsValid() || !Channel->GetKeyArea().IsValid())
			{
				continue;
			}

			const TViewModelPtr<IOutlinerExtension> LinkedOutlinerItem = Channel->GetLinkedOutlinerItem();
			if (LinkedOutlinerItem.IsValid() && LinkedOutlinerItem->IsFilteredOut())
			{
				continue;
			}

			OutChannelModels.Add(Channel);
		}
	}

	return OutChannelModels;
}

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
		const TRange<FFrameNumber> Range(
			TRangeBound<FFrameNumber>::Exclusive(ScrubFrame),
			TRangeBound<FFrameNumber>::Open()
		);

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
