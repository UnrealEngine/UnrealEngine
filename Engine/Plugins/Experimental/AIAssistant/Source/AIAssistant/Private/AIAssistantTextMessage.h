// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

#include "AIAssistantTypes.h"
#include "AIAssistantWebApi.h"

namespace UE::AIAssistant
{
	// Create a user message from visible and hidden prompt.
	FAddMessageToConversationOptions CreateUserMessage(
		const FString& VisiblePrompt, const FString& HiddenContext);

	// Create a user message from an ordered content-item array (text and/or
	// image) plus an optional trailing hidden-context text block.
	FAddMessageToConversationOptions CreateUserMessage(
		const TArray<FAIAssistantContentItem>& Content, const FString& HiddenContext);
	
}