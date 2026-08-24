// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/ValueOrError.h"

#include "AIAssistantWebApi.h"

namespace UE::AIAssistant
{
	// Create a tool response message content.
	FAddMessageToConversationOptions CreateToolResponseMessage(
		const FString& ToolName, const FString& ToolCallId,
		const TValueOrError<FString, FString>& ToolResult);

	/**
	 * Answer a still-running tool call so the agent continues.
	 *
	 * Reported as a success: the call was dispatched and is progressing, which is
	 * not a failure.
	 *
	 * @param ToolName Tool the call was made on, as the agent named it.
	 * @param ToolCallId Call being answered.
	 * @param ConversationId Conversation the call was made in. Addressed explicitly
	 *        because this answer is sent when the blocking window closes, by which
	 *        time a different conversation may be selected.
	 */
	FAddMessageToConversationOptions CreateBackgroundedToolResponseMessage(
		const FString& ToolName, const FString& ToolCallId, const FString& ConversationId);

	/**
	 * Report the outcome of a tool call that was already answered as backgrounded.
	 *
	 * A hidden user message rather than a tool response, because a tool call is
	 * answered exactly once and this call's answer has been sent.
	 */
	FAddMessageToConversationOptions CreateBackgroundedToolOutcomeMessage(
		const FString& ToolName, const FString& ToolCallId,
		const FString& ConversationId,
		const TValueOrError<FString, FString>& ToolResult);
}