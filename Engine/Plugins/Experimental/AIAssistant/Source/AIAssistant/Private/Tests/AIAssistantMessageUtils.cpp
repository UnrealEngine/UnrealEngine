// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/AIAssistantMessageUtils.h"

#include "AIAssistantWebApi.h"
#include "Containers/UnrealString.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Misc/Variant.h"
#include "Templates/Tuple.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	FMessage MakeTextMessage(EMessageRole MessageRole, const FString& Text)
	{
		FMessage Message;
		Message.MessageRole = MessageRole;
		FMessageContent& MessageContent = Message.MessageContent.Emplace_GetRef();
		MessageContent.ContentType = EMessageContentType::Text;
		MessageContent.bVisibleToUser = true;
		MessageContent.Content.Emplace<FTextMessageContent>();
		MessageContent.Content.Get<FTextMessageContent>().Text = Text;
		return Message;
	}

	FConversationId MakeConversationId(int Index)
	{
		FConversationId ConversationId;
		ConversationId.Id = FString::Printf(TEXT("Conversation%i"), Index);
		ConversationId.Type = TEXT("ConversationId");
		return ConversationId;
	}

	FMessageId MakeMessageId(int Index)
	{
		FMessageId MessageId;
		MessageId.Id = FString::Printf(TEXT("Message%i"), Index);
		MessageId.Type = TEXT("Message");
		return MessageId;
	}

	FMessage MakeAgentTextMessage(int Index, const FString& Text)
	{
		FMessage Message = MakeTextMessage(EMessageRole::Agent, Text);
		Message.MessageId = MakeMessageId(Index);
		return Message;
	}

	FString MakeToolCallId(int MessageIndex, int ToolCallIndex)
	{
		return FString::Printf(TEXT("ToolCall%i-%i"), MessageIndex, ToolCallIndex);
	}

	FToolCallContent MakeToolCallContent(
		FString Name,
		FString ArgumentsRawJson,
		TOptional<TTuple<int, int>> MessageAndToolCallIndex)
	{
		FToolCallContent ToolCallContent;
		ToolCallContent.Name = Name;
		ToolCallContent.ArgumentsRawJson = ArgumentsRawJson;
		if (MessageAndToolCallIndex.IsSet())
		{
			const auto& [MessageIndex, ToolCallIndex] = MessageAndToolCallIndex.GetValue();
			ToolCallContent.ToolCallId = MakeToolCallId(MessageIndex, ToolCallIndex);
			ToolCallContent.ResponseRequired = true;
		}
		return ToolCallContent;
	}

	FMessage MakeAgentToolCallMessage(int Index, const TArray<FToolCallContent>& ToolCalls)
	{
		FMessage Message;
		Message.MessageRole = EMessageRole::Agent;
		Message.MessageId = MakeMessageId(Index);
		for (const auto& ToolCallContent : ToolCalls)
		{
			FMessageContent& MessageContent = Message.MessageContent.Emplace_GetRef();
			MessageContent.ContentType = EMessageContentType::ToolCall;
			MessageContent.bVisibleToUser = false;
			MessageContent.Content.Emplace<FToolCallContent>(ToolCallContent);
		}
		return Message;
	}

	FMessage MakeUserTextMessage(const FString& Text)
	{
		return MakeTextMessage(EMessageRole::User, Text);
	}
}

#endif  // WITH_DEV_AUTOMATION_TESTS
