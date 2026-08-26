// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/ValueOrError.h"

#include "AIAssistantConversationTypes.h"

namespace UE::AIAssistant
{
	AIASSISTANT_API FAddMessageToConversationOptions CreateUserMessage(const FString& VisiblePrompt, const FString& HiddenContext);
	AIASSISTANT_API FAddMessageToConversationOptions CreateUserMessage(const TArray<FAIAssistantContentItem>& Content, const FString& HiddenContext);
	AIASSISTANT_API FAddMessageToConversationOptions CreateToolResponseMessage(const FString& ToolName, const FString& ToolCallId, const TValueOrError<FString, FString>& ToolResult);
}
