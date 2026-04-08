// Copyright Epic Games, Inc. All Rights Reserved.

#include "SimpleView/SequencerSimpleViewExtender.h"

namespace UE::Sequencer::SimpleView
{

TArray<ToolableTimeline::FRegisteredChannelFilter>& FSequencerSimpleViewExtender::GetRegisteredChannelFilters()
{
	static TArray<ToolableTimeline::FRegisteredChannelFilter> RegisteredFilters;
	return RegisteredFilters;
}

FSimpleMulticastDelegate& FSequencerSimpleViewExtender::OnChannelFiltersChanged()
{
	static FSimpleMulticastDelegate ChannelFiltersChangedDelegate;
	return ChannelFiltersChangedDelegate;
}

FDelegateHandle FSequencerSimpleViewExtender::RegisterChannelFilter(ToolableTimeline::FChannelFilterFunction&& InFilter)
{
	ToolableTimeline::FRegisteredChannelFilter& Entry = GetRegisteredChannelFilters().AddDefaulted_GetRef();
	Entry.Handle = FDelegateHandle(FDelegateHandle::GenerateNewHandle);
	Entry.FilterFunction = MoveTemp(InFilter);

	OnChannelFiltersChanged().Broadcast();

	return Entry.Handle;
}

void FSequencerSimpleViewExtender::UnregisterChannelFilter(const FDelegateHandle& InDelegateHandle)
{
	GetRegisteredChannelFilters().RemoveAll([&InDelegateHandle]
		(const ToolableTimeline::FRegisteredChannelFilter& InFilter)
		{
			return InFilter.Handle == InDelegateHandle;
		});

	OnChannelFiltersChanged().Broadcast();
}

} // UE::Sequencer::SimpleView
