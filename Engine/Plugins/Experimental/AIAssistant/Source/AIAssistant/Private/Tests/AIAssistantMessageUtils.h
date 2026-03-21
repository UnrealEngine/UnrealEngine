// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebApi.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	FMessage MakeTextMessage(int Index, EMessageRole MessageRole, const FString& Text);
	
	FConversationId MakeConversationId(int Index);

	FMessageId MakeMessageId(int Index);

	FMessage MakeMessage(int Index, EMessageRole MessageRole);

	FMessage MakeAgentTextMessage(int Index, const FString& Text);

	FString MakeToolCallId(int MessageIndex, int ToolCallIndex);

	FToolCallContent MakeToolCallContent(
		FString Name,
		FString ArgumentsRawJson,
		TOptional<TTuple<int, int>> MessageAndToolCallIndex);

	FMessage MakeAgentToolCallMessage(int Index, const TArray<FToolCallContent>& ToolCalls);

	FMessage MakeUserTextMessage(int Index, const FString& Text);

	FToolResponseContent MakeToolResponseContent(
		FString ToolCallId,
		FString Name,
		FString ResponseRawJson,
		TOptional<bool> Success,
		TOptional<FString> ErrorMessage);

	FMessage MakeUserToolResponseMessage(
		int Index, const TArray<FToolResponseContent>& ToolResponses);
}

#endif  // DEV_AUTOMATION_TESTS
