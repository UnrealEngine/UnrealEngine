// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolableTimelineChannelCache.h"
#include "IKeyArea.h"
#include "MVVM/Extensions/ITopLevelChannelHolderExtension.h"
#include "MVVM/Selection/Selection.h"
#include "Sequencer.h"
#include "ToolableTimeline/ToolableTimeline.h"

namespace UE::Sequencer::ToolableTimeline
{

FToolableTimelineChannelCache::FToolableTimelineChannelCache(const FToolableTimeline& InTimeline)
{
	const TSharedPtr<FSequencer> Sequencer = InTimeline.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const FSequencer& SequencerRef = *Sequencer;

	switch (InTimeline.GetTimelineSettings().Settings.KeyDisplay)
	{
	default:
	case ETimelineKeyDisplay::SelectedAndPinned:
		WeakChannelModels.Append(GetChannelsFromSelectedOutlinerItems(SequencerRef));
		WeakChannelModels.Append(GetChannelsFromPinnedOutlinerItems(SequencerRef));
		break;

	case ETimelineKeyDisplay::Selected:
		WeakChannelModels.Append(GetChannelsFromSelectedOutlinerItems(SequencerRef));
		break;

	case ETimelineKeyDisplay::All:
		WeakChannelModels.Append(GetChannelsWithKeys(SequencerRef));
		break;
	}

	ApplyExtendedFilters(InTimeline);
}

const TSet<TWeakViewModelPtr<FChannelModel>>& FToolableTimelineChannelCache::GetChannelModels() const
{
	return WeakChannelModels;
}

bool FToolableTimelineChannelCache::DoesChannelModelHaveKeys(const TSharedPtr<FChannelModel>& InChannelModel
	, const TRange<FFrameNumber>& InFrameRange)
{
	if (!InChannelModel.IsValid())
	{
		return false;
	}

	const TSharedPtr<IKeyArea> KeyArea = InChannelModel->GetKeyArea();
	if (!KeyArea.IsValid())
	{
		return false;
	}

	TArray<FKeyHandle> KeyHandles;
	KeyArea->GetKeyHandles(KeyHandles, InFrameRange);

	return !KeyHandles.IsEmpty();
}

bool FToolableTimelineChannelCache::GetChannelsWithDescendantKeys(const FViewModelPtr& InModel
	, TSet<TWeakViewModelPtr<FChannelModel>>& OutWeakChannelModels)
{
	if (!InModel.IsValid())
	{
		return false;
	}

	bool bOutReturn = false;

	for (const TViewModelPtr<FChannelModel>& ChildChannelModel : InModel->GetDescendantsOfType<FChannelModel>(/*bIncludeThis=*/true))
	{
		if (DoesChannelModelHaveKeys(ChildChannelModel))
		{
			OutWeakChannelModels.Add(ChildChannelModel);
			bOutReturn = true;
		}
	}

	if (const TViewModelPtr<ITopLevelChannelHolderExtension> ChannelHolder = InModel.ImplicitCast())
	{
		for (const TViewModelPtr<FChannelGroupModel>& ChannelGroupModel
			: ChannelHolder->GetTopLevelChannels().IterateSubList<FChannelGroupModel>())
		{
			for (const TWeakViewModelPtr<FChannelModel>& WeakChannelModel : ChannelGroupModel->GetChannels())
			{
				const TViewModelPtr<FChannelModel> ChannelModel = WeakChannelModel.Pin();
				if (ChannelModel.IsValid() && DoesChannelModelHaveKeys(ChannelModel))
				{
					OutWeakChannelModels.Add(ChannelModel);
					bOutReturn = true;
				}
			}
		}
	}

	return bOutReturn;
}

TSet<TWeakViewModelPtr<FChannelModel>> FToolableTimelineChannelCache::GetChannelsWithKeys(const ISequencer& InSequencer)
{
	TSet<TWeakViewModelPtr<FChannelModel>> OutWeakChannelModels;

	const TSharedPtr<FSequencerEditorViewModel> RootViewModel = InSequencer.GetViewModel();
	if (!RootViewModel.IsValid())
	{
		return OutWeakChannelModels;
	}

	const TViewModelPtr<FSequenceModel> RootSequenceModel = RootViewModel->GetRootSequenceModel();
	if (!RootSequenceModel.IsValid())
	{
		return OutWeakChannelModels;
	}

	GetChannelsWithDescendantKeys(RootSequenceModel, OutWeakChannelModels);

	return OutWeakChannelModels;
}

void FToolableTimelineChannelCache::GatherChannelsFromViewModel(const TViewModelPtr<FViewModel>& InViewModel
	, TSet<TWeakViewModelPtr<FChannelModel>>& OutWeakChannelModels)
{
	if (!InViewModel.IsValid())
	{
		return;
	}

	if (FChannelModel* const ChannelModel = InViewModel->CastThis<FChannelModel>())
	{
		if (ChannelModel->IsAnimated())
		{
			OutWeakChannelModels.Add(InViewModel->CastThisShared<FChannelModel>());
		}
	}

	if (FChannelGroupModel* const ChannelGroup = InViewModel->CastThis<FChannelGroupModel>())
	{
		for (const TWeakViewModelPtr<FChannelModel>& WeakChannel : ChannelGroup->GetChannels())
		{
			const TViewModelPtr<FChannelModel> Channel = WeakChannel.Pin();
			if (Channel.IsValid() && Channel->IsAnimated())
			{
				OutWeakChannelModels.Add(WeakChannel);
			}
		}
	}

	for (FViewModelListIterator ChildIt = InViewModel->GetChildren(EViewModelListType::Outliner); ChildIt; ++ChildIt)
	{
		if (const TViewModelPtr<IOutlinerExtension> ChildOutlinerItem = ChildIt->CastThisShared<IOutlinerExtension>())
		{
			GatherChannelsFromViewModel(ChildOutlinerItem, OutWeakChannelModels);
		}
	}
}

TSet<TWeakViewModelPtr<FChannelModel>> FToolableTimelineChannelCache::GetChannelsFromSelectedOutlinerItems(const ISequencer& InSequencer)
{
	TSet<TWeakViewModelPtr<FChannelModel>> OutWeakChannelModels;

	const TSharedPtr<FSequencerEditorViewModel> RootViewModel = InSequencer.GetViewModel();
	if (!RootViewModel.IsValid())
	{
		return OutWeakChannelModels;
	}

	const TSharedPtr<FSequencerSelection> Selection = RootViewModel->GetSelection();
	if (!Selection.IsValid())
	{
		return OutWeakChannelModels;
	}

	for (const TViewModelPtr<IOutlinerExtension>& SelectedOutlinerItem : Selection->Outliner)
	{
		GatherChannelsFromViewModel(SelectedOutlinerItem, OutWeakChannelModels);
	}

	return OutWeakChannelModels;
}

void FToolableTimelineChannelCache::GatherChannelsFromPinnedOutlinerItem(const TViewModelPtr<FViewModel>& InViewModel
	, TSet<TWeakViewModelPtr<FChannelModel>>& OutWeakChannelModels)
{
	if (!InViewModel.IsValid())
	{
		return;
	}

	if (const IPinnableExtension* const PinnableExtension = InViewModel->CastThis<IPinnableExtension>())
	{
		if (PinnableExtension && PinnableExtension->IsPinned())
		{
			GatherChannelsFromViewModel(InViewModel, OutWeakChannelModels);
			return;
		}
	}

	for (FViewModelListIterator ChildIt = InViewModel->GetChildren(EViewModelListType::Outliner); ChildIt; ++ChildIt)
	{
		GatherChannelsFromPinnedOutlinerItem(*ChildIt, OutWeakChannelModels);
	}
}

TSet<TWeakViewModelPtr<FChannelModel>> FToolableTimelineChannelCache::GetChannelsFromPinnedOutlinerItems(const ISequencer& InSequencer)
{
	TSet<TWeakViewModelPtr<FChannelModel>> OutWeakChannelModels;

	const TSharedPtr<FSequencerEditorViewModel> RootViewModel = InSequencer.GetViewModel();
	if (!RootViewModel.IsValid())
	{
		return OutWeakChannelModels;
	}

	const TViewModelPtr<FSequenceModel> RootSequenceModel = RootViewModel->GetRootSequenceModel();
	if (!RootSequenceModel.IsValid())
	{
		return OutWeakChannelModels;
	}

	GatherChannelsFromPinnedOutlinerItem(RootSequenceModel, OutWeakChannelModels);

	return OutWeakChannelModels;
}

void FToolableTimelineChannelCache::ApplyExtendedFilters(const FToolableTimeline& InTimeline)
{
	const TSharedPtr<FSequencer> Sequencer = InTimeline.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	if (InTimeline.GetChannelFilters().IsEmpty())
	{
		return;
	}

	for (auto It = WeakChannelModels.CreateIterator(); It; ++It)
	{
		const TViewModelPtr<FChannelModel> ChannelModel = It->Pin();
		if (!ChannelModel.IsValid())
		{
			It.RemoveCurrent();
			continue;
		}

		if (!InTimeline.PassesChannelFilters(*ChannelModel))
		{
			It.RemoveCurrent();
		}
	}
}

} // namespace UE::Sequencer::ToolableTimeline
