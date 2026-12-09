// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConversationDelegates.h"

#if USE_CONVERSATION_DEBUGGER
FConversationDelegates::FConversationInstanceEvent FConversationDelegates::OnConversationStarted;
FConversationDelegates::FConversationProcessingNodeEvent FConversationDelegates::OnConversationProcessingNode;
#endif // USE_CONVERSATION_DEBUGGER
