// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rundown/AvaRundownManagedInstanceHandle.h"

#include "Rundown/AvaRundown.h"
#include "Rundown/AvaRundownManagedInstance.h"
#include "Rundown/AvaRundownPage.h"

namespace UE::AvaMedia::Rundown::Private
{
	/** Utility function to unregister the current rundown from controller events routing. */
	void UnregisterRundownForEvents(const TSharedPtr<FAvaRundownManagedInstance>& InInstance, const UAvaRundown* InRundown)
	{
		// Don't reset the rundown in case this instance is already used by another rundown.
		if (InInstance && InInstance->GetRundownForEvents() == InRundown)
		{
			InInstance->SetCurrentRundownPageForEvents(nullptr, FAvaRundownPage::InvalidPageId);
		}
	}
	
	/** Utility function to unregister the current rundown from controller events routing. */
	void UnregisterRundownForEvents(TConstArrayView<TSharedPtr<FAvaRundownManagedInstance>> InInstances, const UAvaRundown* InRundown)
	{
		for (const TSharedPtr<FAvaRundownManagedInstance>& Instance : InInstances)
		{
			UnregisterRundownForEvents(Instance, InRundown);
		}
	}
}

FAvaRundownManagedInstanceHandles::FAvaRundownManagedInstanceHandles(const TArray<TSharedPtr<FAvaRundownManagedInstance>>& InInstances, UAvaRundown* InRundown, int32 InPageId)
	: RegisteredRundown(InRundown)
	, Instances(InInstances)
{
	for (const TSharedPtr<FAvaRundownManagedInstance>& Instance : Instances)
	{
		// RC Controller events will be routed to the given rundown.
		Instance->SetCurrentRundownPageForEvents(InRundown, InPageId);
	}
}

void FAvaRundownManagedInstanceHandles::Reset()
{
	UE::AvaMedia::Rundown::Private::UnregisterRundownForEvents(Instances, RegisteredRundown.Get());
	Instances.Reset();
}

FAvaRundownManagedInstanceHandles& FAvaRundownManagedInstanceHandles::operator=(FAvaRundownManagedInstanceHandles&& InOther)
{
	if (&InOther == this)
	{
		return *this;
	}
	
	// Need to unregister previous instances from another rundown before copying.
	if (!Instances.IsEmpty() && RegisteredRundown != InOther.RegisteredRundown)
	{
		UE::AvaMedia::Rundown::Private::UnregisterRundownForEvents(Instances, RegisteredRundown.Get());
		RegisteredRundown = nullptr;
	}

	RegisteredRundown = MoveTemp(InOther.RegisteredRundown);
	Instances = MoveTemp(InOther.Instances);
	return *this;
}
