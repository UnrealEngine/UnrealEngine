// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/ViewModelPtr.h"
#include "MVVM/ViewModels/ChannelModel.h"
#include "ToolableTimelineChannelCache.generated.h"

class ISequencer;

UENUM()
enum class ETimelineKeyDisplay : uint8
{
	/** Show keys for selected and pinned objects on the timeline */
	SelectedAndPinned,
	/** Show keys for selected objects on the timeline */
	Selected,
	/** Show all keys for all objects on the timeline */
	All
};

namespace UE::Sequencer
{
	class FChannelModel;
}

namespace UE::Sequencer::ToolableTimeline
{

class FToolableTimeline;

class FToolableTimelineChannelCache
{
public:
	FToolableTimelineChannelCache(const FToolableTimeline& InTimeline);

	const TSet<TWeakViewModelPtr<FChannelModel>>& GetChannelModels() const;

	/** @return True if the specified channel model has any keys */
	static bool DoesChannelModelHaveKeys(const TSharedPtr<FChannelModel>& InChannelModel
		, const TRange<FFrameNumber>& InFrameRange = TRange<FFrameNumber>::All());

protected:
	/** @return Set of channel models that contain keys */
	static TSet<TWeakViewModelPtr<FChannelModel>> GetChannelsWithKeys(const ISequencer& InSequencer);

	/** @return Set of channel models that contain selected outliner item keys */
	static TSet<TWeakViewModelPtr<FChannelModel>> GetChannelsFromSelectedOutlinerItems(const ISequencer& InSequencer);

	/** @return Set of pinned channel models that contain keys */
	static TSet<TWeakViewModelPtr<FChannelModel>> GetChannelsFromPinnedOutlinerItems(const ISequencer& InSequencer);

private:
	static void GatherChannelsFromViewModel(const TViewModelPtr<FViewModel>& InViewModel
		, TSet<TWeakViewModelPtr<FChannelModel>>& OutWeakChannelModels);
	
	static bool GetChannelsWithDescendantKeys(const FViewModelPtr& InModel
		, TSet<TWeakViewModelPtr<FChannelModel>>& OutWeakChannelModels);

	static void GatherChannelsFromPinnedOutlinerItem(const TViewModelPtr<FViewModel>& InViewModel
		, TSet<TWeakViewModelPtr<FChannelModel>>& OutWeakChannelModels);

	void ApplyExtendedFilters(const FToolableTimeline& InTimeline);

	/** Cached channel models holding keys that are being processed */
	TSet<TWeakViewModelPtr<FChannelModel>> WeakChannelModels;
};

} // namespace UE::Sequencer::ToolableTimeline
