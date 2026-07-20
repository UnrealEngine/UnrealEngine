// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConversationDelegates.h"

#if USE_CONVERSATION_DEBUGGER
FConversationDelegates::FConversationInstanceEvent FConversationDelegates::OnConversationStarted;
FConversationDelegates::FConversationProcessingNodeEvent FConversationDelegates::OnConversationProcessingNode;
#endif // USE_CONVERSATION_DEBUGGER
