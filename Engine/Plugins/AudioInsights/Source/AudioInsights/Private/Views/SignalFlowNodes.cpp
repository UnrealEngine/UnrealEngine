// Copyright Epic Games, Inc. All Rights Reserved.
#include "Views/SignalFlowNodes.h"

#include "Messages/SignalFlowTraceMessages.h"

namespace UE::Audio::Insights
{
	FSignalFlowEntryKey FSignalFlowEntryNode::GetEntryKey() const
	{
		ensure(Entry.IsValid());
		return Entry.IsValid() ? Entry->GetSignalFlowEntryKey() : FSignalFlowEntryKey();
	}
} // namespace UE::Audio::Insights