// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
