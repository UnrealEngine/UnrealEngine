// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolResponse.h"

#include "Async/UniqueLock.h"
#include "Dom/JsonObject.h"
#include "Internationalization/Culture.h"
#include "Editor.h"
#include "Misc/EngineVersion.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "AIAssistantRunSequential.h"
#include "AIAssistantSubsystem.h"

namespace UE::AIAssistant
{
	FAddMessageToConversationOptions CreateToolResponseMessage(
		const FString& ToolName,
		const FString& ToolCallId,
		const TValueOrError<FString, FString>& ToolResult)
	{
		// Create a user message to add tool responses to.
		FAddMessageToConversationOptions Options;
		auto& ResponseMessage = Options.Message;
		ResponseMessage.MessageRole = EMessageRole::User;
		auto& MessageContent = Options.Message.MessageContent.Emplace_GetRef();
		MessageContent.bVisibleToUser = false;
		MessageContent.ContentType = EMessageContentType::ToolResponse;
		MessageContent.Content.Emplace<FToolResponseContent>();
		auto& ToolResponse = MessageContent.Content.Get<FToolResponseContent>();
		ToolResponse.Name = ToolName;
		ToolResponse.ToolCallId = ToolCallId;
		ToolResponse.Success.Emplace(ToolResult.HasValue());
		if (*ToolResponse.Success)
		{
			ToolResponse.ResponseRawJson = ToolResult.GetValue();
		}
		else
		{
			// The Backend currently expects a response to be present, even
			// when an error occurs. This should be removed when that is fixed.
			ToolResponse.ResponseRawJson = TEXT("{}");
			ToolResponse.ErrorMessage = ToolResult.GetError();
		}
		return Options;
	}

	FAddMessageToConversationOptions CreateBackgroundedToolResponseMessage(
		const FString& ToolName, const FString& ToolCallId, const FString& ConversationId)
	{
		const TSharedRef<FJsonObject> ResponseJson = MakeShared<FJsonObject>();
		ResponseJson->SetStringField(TEXT("status"), TEXT("running"));
		ResponseJson->SetStringField(TEXT("detail"), FString::Printf(
			TEXT("'%s' is taking a while and is still running in the background. Continue ")
			TEXT("with other work; its result will arrive in a later message. Do not call ")
			TEXT("it again for this request."),
			*ToolName));

		FString Response;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Response);
		FJsonSerializer::Serialize(ResponseJson, Writer);

		FAddMessageToConversationOptions Options = CreateToolResponseMessage(
			ToolName, ToolCallId, TValueOrError<FString, FString>(MakeValue(Response)));
		Options.ConversationId.Emplace(MakeConversationId(ConversationId));
		return Options;
	}

	FAddMessageToConversationOptions CreateBackgroundedToolOutcomeMessage(
		const FString& ToolName, const FString& ToolCallId,
		const FString& ConversationId,
		const TValueOrError<FString, FString>& ToolResult)
	{
		FAddMessageToConversationOptions Options;
		Options.ConversationId.Emplace(MakeConversationId(ConversationId));
		Options.Message.MessageRole = EMessageRole::User;
		FMessageContent& MessageContent = Options.Message.MessageContent.Emplace_GetRef();
		MessageContent.bVisibleToUser = false;
		MessageContent.ContentType = EMessageContentType::Text;
		MessageContent.Content.Emplace<FTextMessageContent>();

		const FString Outcome = ToolResult.HasValue()
			? FString::Printf(TEXT("succeeded with result: %s"), *ToolResult.GetValue())
			: FString::Printf(TEXT("failed with error: %s"), *ToolResult.GetError());

		MessageContent.Content.Get<FTextMessageContent>().Text = FString::Printf(
			TEXT("The backgrounded tool call '%s' (id %s) has finished. It %s"),
			*ToolName, *ToolCallId, *Outcome);
		return Options;
	}
}