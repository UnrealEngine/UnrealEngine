// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "ConversationTypes.h"

class UConversationInstance;

#if USE_CONVERSATION_DEBUGGER

struct FConversationDelegates
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FConversationInstanceEvent, UConversationInstance*);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FConversationProcessingNodeEvent, UConversationInstance*, bool& /*bInOutSuspendExecution*/);

	// Only fired on server
	static COMMONCONVERSATIONRUNTIME_API FConversationInstanceEvent OnConversationStarted;

	// Only fired on server. This is fired *before* a node has processed and it used by the debugger to suspend execution.
	static COMMONCONVERSATIONRUNTIME_API FConversationProcessingNodeEvent OnConversationProcessingNode;
};

#endif // USE_CONVERSATION_DEBUGGER
