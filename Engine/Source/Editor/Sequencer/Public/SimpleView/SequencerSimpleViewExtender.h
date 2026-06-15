// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "MVVM/ViewModelPtr.h"
#include "Templates/SharedPointer.h"
#include "ToolableTimeline/ToolableTimelineChannelFilter.h"

#define UE_API SEQUENCER_API

class ISequencer;
class SWidget;

namespace UE::Sequencer
{
	class FChannelModel;
}

namespace UE::Sequencer::ToolableTimeline
{
	class FToolableTimelineChannelCache;
}

/** Enumerates additional view models that a Simple View timeline should treat as selected. Return true to continue enumerating, or false to stop. */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnEnumerateAdditionalSimpleViewSelectedModels, const ISequencer&, TFunctionRef<bool(const UE::Sequencer::FViewModelPtr&)>);

/**
 * Delegate that creates an overlay widget for the SimpleView timeline. The widget is hosted in
 * an SOverlay on top of FSimpleViewTimeline's GenerateTimelineWidget output. Returning null is
 * fine (e.g., a tool that's only applicable in some contexts can opt out per-Sequencer).
 */
DECLARE_DELEGATE_RetVal_OneParam(TSharedPtr<SWidget>, FOnCreateSimpleViewOverlayWidget, TSharedRef<ISequencer>);

namespace UE::Sequencer::SimpleView
{

/** Extends the Sequencer Simple View */
class FSequencerSimpleViewExtender
{
public:
	/**
	 * Registers a new channel filter function to be applied in the Sequencer's Simple View and triggers
	 * a notification to signal the change in filters.
	 *
	 * @param InFilter The channel filter function to be registered. This function determines
	 *                 whether a channel will be included based on custom filtering logic.
	 * @return A handle representing the registered channel filter, which can be used to
	 *         identify and unregister the filter later if needed.
	 */
	UE_API static FDelegateHandle RegisterChannelFilter(ToolableTimeline::FChannelFilterFunction&& InFilter);

	/**
	 * Unregisters a channel filter from the Sequencer Simple View using the specified delegate handle
	 * and triggers a notification to signal the change in filters.
	 *
	 * @param InDelegateHandle The handle of the channel filter to be unregistered.
	 */
	UE_API static void UnregisterChannelFilter(const FDelegateHandle& InDelegateHandle);

	/**
	 * Retrieves the collection of registered channel filters.
	 *
	 * @return A reference to the static array containing all registered channel filters.
	 */
	static TArray<ToolableTimeline::FRegisteredChannelFilter>& GetRegisteredChannelFilters();

	/**
	 * @return A reference to the multicast delegate that is broadcast whenever channel filters are updated.
	 */
	UE_API static FSimpleMulticastDelegate& OnChannelFiltersChanged();

	/**
	 * Registers a delegate that contributes additional selected view models to the Sequencer Simple View.
	 *
	 * @param InDelegate The delegate to register.
	 * @return A handle representing the registered delegate, which can be used to
	 *         identify and unregister the delegate later if needed.
	 */
	UE_API static FDelegateHandle RegisterAdditionalSelectedModels(FOnEnumerateAdditionalSimpleViewSelectedModels::FDelegate&& InDelegate);

	/**
	 * Unregisters an additional selected view model delegate from the Sequencer Simple View.
	 *
	 * @param InDelegateHandle The handle of the delegate to be unregistered.
	 */
	UE_API static void UnregisterAdditionalSelectedModels(const FDelegateHandle& InDelegateHandle);

	/**
	 * @return A reference to the multicast delegate that is broadcast whenever additional selected view models are updated.
	 */
	UE_API static FSimpleMulticastDelegate& OnAdditionalSelectedModelsChanged();

	/**
	 * Registers a delegate that creates an overlay widget hosted on top of the SimpleView timeline.
	 * SSequencerSimpleView calls each registered delegate during construction and inserts the returned
	 * widget into an SOverlay above the timeline's generated widget.
	 */
	UE_API static FDelegateHandle RegisterOverlayWidget(FOnCreateSimpleViewOverlayWidget InDelegate);

	/** Unregisters a previously registered overlay widget delegate. */
	UE_API static void UnregisterOverlayWidget(const FDelegateHandle& InDelegateHandle);

	/** @return the array of currently registered SimpleView overlay-widget delegates. */
	UE_API static TArrayView<const FOnCreateSimpleViewOverlayWidget> GetRegisteredOverlayWidgets();

private:
	friend class ToolableTimeline::FToolableTimelineChannelCache;

	FSequencerSimpleViewExtender() = delete;
	~FSequencerSimpleViewExtender() = delete;
	FSequencerSimpleViewExtender(const FSequencerSimpleViewExtender&) = delete;
	FSequencerSimpleViewExtender(FSequencerSimpleViewExtender&&) = delete;
	FSequencerSimpleViewExtender& operator=(const FSequencerSimpleViewExtender&) = delete;
	FSequencerSimpleViewExtender& operator=(FSequencerSimpleViewExtender&&) = delete;

	/** Retrieves the collection of registered additional selected view model delegates. */
	UE_API static TMap<FDelegateHandle, FOnEnumerateAdditionalSimpleViewSelectedModels::FDelegate>& GetRegisteredAdditionalSelectedModels();
};

} // namespace UE::Sequencer::SimpleView

#undef UE_API
