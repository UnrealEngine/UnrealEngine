// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	 *        toolset registered with every tool in it filtered out. When false, the message
	 *        says nothing about reading a result by id.
	 */
	FAddMessageToConversationOptions CreateBackgroundedToolResponseMessage(
		const FString& ToolName, const FString& ToolCallId, const FString& ConversationId,
		bool bResultCanBeFetched);

	/** Protocol name for a backgrounded call's completion event. */
	inline constexpr const TCHAR* ToolOutcomeEventName = TEXT("tool_outcome");

	/**
	 * Longest result or error, in TCHARs, that a completion event sends to the model
	 * when a tool can also retrieve that result or error by ID. The editor marks a longer
	 * one `retained`.
	 */
	inline constexpr int32 MaxForwardedToolOutputLength = 4000;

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
	 *        When true and the result or error is longer than MaxForwardedToolOutputLength,
	 *        `retained` tells the page to omit that output from a forwarded event. The page
	 *        can use the output to replace an unsent running response.
	 */
	FAddMessageToConversationOptions CreateBackgroundedToolOutcomeMessage(
		const FString& ToolName, const FString& ToolCallId,
		const FString& ConversationId,
		const TValueOrError<FString, FString>& ToolResult,
		bool bResultCanBeFetched);
}
