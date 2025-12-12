// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebApi.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	FMessage MakeTextMessage(EMessageRole MessageRole, const FString& Text);
	
	FConversationId MakeConversationId(int Index);

	FMessageId MakeMessageId(int Index);

	FMessage MakeAgentTextMessage(int Index, const FString& Text);

	FString MakeToolCallId(int MessageIndex, int ToolCallIndex);

	FToolCallContent MakeToolCallContent(
		FString Name,
		FString ArgumentsRawJson,
		TOptional<TTuple<int, int>> MessageAndToolCallIndex);

	FMessage MakeAgentToolCallMessage(int Index, const TArray<FToolCallContent>& ToolCalls);

	FMessage MakeUserTextMessage(const FString& Text);
}

#endif  // DEV_AUTOMATION_TESTS
