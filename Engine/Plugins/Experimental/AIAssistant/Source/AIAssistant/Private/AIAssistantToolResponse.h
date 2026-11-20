// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AIAssistantMessages.h"

namespace UE::AIAssistant
{
	/**
	 * Answer a still-running tool call so the agent continues.
	 *
	 * Reported as a success: the call was dispatched and is progressing, which is
	 * not a failure.
	 *
	 * @param ToolName Tool the call was made on, as the agent named it.
	 * @param ToolCallId Call being answered.
	 * @param ConversationId Conversation the call was made in.
	 * @param bResultCanBeFetched Whether a tool the agent is offered can read a kept result
	 *        back by id. Offered, not merely registered: a project allow-list can leave the
	 *        toolset registered with every tool in it filtered out. False makes the message
	 *        stop telling the agent to ask for it.
	 */
	FAddMessageToConversationOptions CreateBackgroundedToolResponseMessage(
		const FString& ToolName, const FString& ToolCallId, const FString& ConversationId,
		bool bResultCanBeFetched);

	/** Protocol name for a backgrounded call's completion event. */
	inline constexpr const TCHAR* ToolOutcomeEventName = TEXT("tool_outcome");

	/**
	 * Build a hidden user message containing one tool_outcome event.
	 *
	 * The editor has posted the call's running response to the page. The event
	 * reports completion with the result or error and requests no tool response.
	 *
	 * @param ToolName The name of the tool that completed.
	 * @param ToolCallId The completed call's ID, included in the event's arguments.
	 * @param ConversationId The ID of the conversation that made the call.
	 * @param ToolResult The tool's result or error.
	 * @param bResultCanBeFetched Whether an offered tool can retrieve the stored result by ID.
	 *        Project filtering can exclude a registered tool from the agent's schema.
	 *        When true, `retained` tells the page to omit the result or error from a
	 *        forwarded event. The page can use the output to replace an unsent running response.
	 */
	FAddMessageToConversationOptions CreateBackgroundedToolOutcomeMessage(
		const FString& ToolName, const FString& ToolCallId,
		const FString& ConversationId,
		const TValueOrError<FString, FString>& ToolResult,
		bool bResultCanBeFetched);
}
