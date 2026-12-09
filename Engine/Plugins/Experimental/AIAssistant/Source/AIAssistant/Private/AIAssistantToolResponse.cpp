// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantToolResponse.h"

#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::AIAssistant
{
	FAddMessageToConversationOptions CreateToolResponseMessage(
		const FString& ToolName,
		const FString& ToolCallId,
		const FString& ConversationId,
		const TValueOrError<FString, FString>& ToolResult)
	{
		// Create a user message to add tool responses to.
		FAddMessageToConversationOptions Options;
		Options.ConversationId.Emplace(MakeConversationId(ConversationId));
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
		const FString& ToolName, const FString& ToolCallId, const FString& ConversationId,
		const bool bResultCanBeFetched)
	{
		const TSharedRef<FJsonObject> ResponseJson = MakeShared<FJsonObject>();
		ResponseJson->SetStringField(TEXT("status"), TEXT("running"));
		// The id is the handle, named rather than any particular tool: which tools can act
		// on it depends on what is registered, and a name repeated here would be a second
		// copy of one owned elsewhere. When nothing can be asked by id, the agent is not
		// told to ask.
		//
		// Both texts tell the agent that the completion message arrives on its own. An
		// agent that expects to fetch the result asks for it before the call has finished.
		ResponseJson->SetStringField(TEXT("detail"), bResultCanBeFetched
			? FString::Printf(
				TEXT("'%s' is taking a while and is still running in the background, with ")
				TEXT("id %s. A later message tells you when it finishes, and arrives without ")
				TEXT("you doing anything. That message includes the result, or tells you to ")
				TEXT("read it by id when the result is large. If you have other work for ")
				TEXT("this request, continue with it. If you have none, end your turn now ")
				TEXT("and tell the user you are waiting: do not poll and do not sleep. Do ")
				TEXT("not make this call again for this request."),
				*ToolName, *ToolCallId)
			: FString::Printf(
				TEXT("'%s' is taking a while and is still running in the background, with ")
				TEXT("id %s. A later message reports its result, and arrives without you ")
				TEXT("doing anything. If you have other work for this request, continue ")
				TEXT("with it. If you have none, end your turn now and tell the user you are ")
				TEXT("waiting: do not poll and do not sleep. Do not make this call again for ")
				TEXT("this request."),
				*ToolName, *ToolCallId));

		FString Response;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Response);
		FJsonSerializer::Serialize(ResponseJson, Writer);

		return CreateToolResponseMessage(
			ToolName, ToolCallId, ConversationId,
			TValueOrError<FString, FString>(MakeValue(Response)));
	}

	FAddMessageToConversationOptions CreateBackgroundedToolOutcomeMessage(
		const FString& ToolName, const FString& ToolCallId,
		const FString& ConversationId,
		const TValueOrError<FString, FString>& ToolResult,
		const bool bResultCanBeFetched)
	{
		FAddMessageToConversationOptions Options;
		Options.ConversationId.Emplace(MakeConversationId(ConversationId));
		Options.Message.MessageRole = EMessageRole::User;
		FMessageContent& MessageContent = Options.Message.MessageContent.Emplace_GetRef();
		MessageContent.bVisibleToUser = false;
		MessageContent.ContentType = EMessageContentType::ToolCall;
		MessageContent.Content.Emplace<FToolCallContent>();

		const TSharedRef<FJsonObject> Arguments = MakeShared<FJsonObject>();
		Arguments->SetStringField(TEXT("toolCallId"), ToolCallId);
		Arguments->SetStringField(TEXT("toolName"), ToolName);
		Arguments->SetBoolField(TEXT("succeeded"), ToolResult.HasValue());
		if (ToolResult.HasValue())
		{
			Arguments->SetStringField(TEXT("result"), ToolResult.GetValue());
		}
		else
		{
			Arguments->SetStringField(TEXT("error"), ToolResult.GetError());
		}
		// The page can use this output to replace an unsent running response.
		// A forwarded event omits retained output to keep large results out of model context.
		// A short output stays in the forwarded event, so the agent reads that output
		// without another call.
		const FString& Output =
			ToolResult.HasValue() ? ToolResult.GetValue() : ToolResult.GetError();
		if (bResultCanBeFetched && Output.Len() > MaxForwardedToolOutputLength)
		{
			Arguments->SetBoolField(TEXT("retained"), true);
		}

		// The event identifies the completed call in its arguments. TCS requires an unset
		// outer ToolCallId and an explicit ResponseRequired=false for the event itself.
		FToolCallContent& Event = MessageContent.Content.Get<FToolCallContent>();
		Event.Name = ToolOutcomeEventName;
		Event.ResponseRequired.Emplace(false);
		const TSharedRef<TJsonWriter<>> Writer =
			TJsonWriterFactory<>::Create(&Event.ArgumentsRawJson);
		FJsonSerializer::Serialize(Arguments, Writer);
		return Options;
	}
}
