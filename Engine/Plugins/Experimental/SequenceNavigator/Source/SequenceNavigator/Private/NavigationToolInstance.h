// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "UObject/NameTypes.h"

class ISequencer;

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolProvider;
#if 1==2
struct FNavigationToolInstance
{
	/** The Sequencer type name to register the provider for */
	FName SequencerName;

	/** The sequencer instance for this Navigation Tool instance */
	TWeakPtr<ISequencer> WeakSequencer;

	FDelegateHandle SequencerClosedHandle;

	/** List of providers registered to this tool instance */
	TSet<TSharedRef<FNavigationToolProvider>> Providers;

	bool operator==(const FNavigationToolInstance& InInstance) const
	{
		return SequencerName == InInstance.SequencerName;
	}

	friend uint32 GetTypeHash(const FNavigationToolInstance& InInstance)
	{
		return GetTypeHash(InInstance.SequencerName);
	}
};
#endif

} // namespace UE::Sequencer::NavigationTool
