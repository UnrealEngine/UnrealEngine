// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rundown/AvaRundownManagedInstanceHandle.h"

#include "Rundown/AvaRundown.h"
#include "Rundown/AvaRundownManagedInstance.h"

namespace UE::AvaMedia::Rundown::Private
{
	/** Utility function to unregister the current rundown page from controller events routing. */
	void UnregisterRundownForEvents(const TSharedPtr<FAvaRundownManagedInstance>& InInstance, const UAvaRundown* InRundown, int32 InPageId)
	{
		if (InInstance && InInstance->GetRundownForEvents() == InRundown && InInstance->GetActivePageIdForEvents() == InPageId)
		{
			InInstance->SetCurrentRundownPageForEvents(nullptr, InvalidPageId);
		}
	}
	
	/** Utility function to unregister the current rundown page from controller events routing. */
	void UnregisterRundownForEvents(TConstArrayView<TSharedPtr<FAvaRundownManagedInstance>> InInstances, const UAvaRundown* InRundown, int32 InPageId)
	{
		for (const TSharedPtr<FAvaRundownManagedInstance>& Instance : InInstances)
		{
			UnregisterRundownForEvents(Instance, InRundown, InPageId);
		}
	}
}

FAvaRundownManagedInstanceHandles::FAvaRundownManagedInstanceHandles(const TArray<TSharedPtr<FAvaRundownManagedInstance>>& InInstances, UAvaRundown* InRundown, int32 InPageId)
	: Instances(InInstances)
	, RegisteredRundown(InRundown)
	, RegisteredPageId(InPageId)
{
	for (const TSharedPtr<FAvaRundownManagedInstance>& Instance : Instances)
	{
		// RC Controller events will be routed to the given rundown.
		Instance->SetCurrentRundownPageForEvents(InRundown, InPageId);
	}
}

void FAvaRundownManagedInstanceHandles::Reset()
{
	UE::AvaMedia::Rundown::Private::UnregisterRundownForEvents(Instances, RegisteredRundown.Get(), RegisteredPageId);
	Instances.Reset();
}

FAvaRundownManagedInstanceHandles& FAvaRundownManagedInstanceHandles::operator=(FAvaRundownManagedInstanceHandles&& InOther)
{
	if (&InOther == this)
	{
		return *this;
	}

	// Remove any instances from the incoming set of instance.
	// The remaining instances will be unregistered by the destructor.
	for (TSharedPtr<FAvaRundownManagedInstance>& Instance : Instances)
	{
		if (Instance && InOther.Instances.Contains(Instance))
		{
			Instance.Reset();
		}
	}

	RegisteredRundown = MoveTemp(InOther.RegisteredRundown);
	RegisteredPageId = MoveTemp(InOther.RegisteredPageId);
	Instances = MoveTemp(InOther.Instances);
	return *this;
}
