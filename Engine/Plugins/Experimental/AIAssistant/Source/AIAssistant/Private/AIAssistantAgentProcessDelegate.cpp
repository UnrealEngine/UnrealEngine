// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantAgentProcessDelegate.h"

const FString UAIAssistantAgentProcessDelegate::Name(TEXT("aiassistantagentprocess"));

void UAIAssistantAgentProcessDelegate::Bind(
	UE::AIAssistant::IWebJavaScriptDelegateBinder& WebJavaScriptDelegateBinder)
{
	ScopedWebJavaScriptDelegateBinder.Emplace(
		WebJavaScriptDelegateBinder, Name, this, true /* bIsPermanent */);
}

void UAIAssistantAgentProcessDelegate::Unbind()
{
	ScopedWebJavaScriptDelegateBinder.Reset();
	// The UObject can outlive the host until garbage collection.
	// Clear callbacks that capture the host.
	OnEnvironment = nullptr;
	OnOpen = nullptr;
	OnWrite = nullptr;
	OnClose = nullptr;
}

void UAIAssistantAgentProcessDelegate::Environment(const FString& RequestId)
{
	if (OnEnvironment)
	{
		OnEnvironment(RequestId);
	}
}

void UAIAssistantAgentProcessDelegate::Open(const FString& RequestId)
{
	if (OnOpen)
	{
		OnOpen(RequestId);
	}
}

void UAIAssistantAgentProcessDelegate::Write(const FString& ChannelId, const FString& Payload)
{
	if (OnWrite)
	{
		OnWrite(ChannelId, Payload);
	}
}

void UAIAssistantAgentProcessDelegate::Close(const FString& ChannelId)
{
	if (OnClose)
	{
		OnClose(ChannelId);
	}
}

void UAIAssistantAgentProcessDelegate::BeginDestroy()
{
	Unbind();
	Super::BeginDestroy();
}
