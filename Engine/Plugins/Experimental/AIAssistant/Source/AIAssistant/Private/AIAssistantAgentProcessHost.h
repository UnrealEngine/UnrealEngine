// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Optional.h"
#include "Serialization/JsonSerializable.h"
#include "Serialization/JsonSerializerMacros.h"
#include "Templates/SharedPointer.h"
#include "ToolsetRegistry/DelegateHandle.h"
#include "UObject/StrongObjectPtr.h"

#include "AIAssistantAgentProcess.h"
#include "AIAssistantConfig.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptExecutor.h"

class UAIAssistantAgentProcessDelegate;

namespace UE::AIAssistant
{
	// Agent event serialized for the web page. Unset optional fields are omitted from JSON.
	struct FAgentProcessEvent : public FJsonSerializable
	{
		// "opened", "output", "exited", or "error".
		FString Kind;
		// Matches "opened" and "error" replies to the page's pending request promise.
		TOptional<FString> RequestId;
		// The channel this concerns. Absent on an "error" raised before a channel existed.
		TOptional<FString> ChannelId;
		// Base64 stdout bytes on "output". The page decodes text as a stream to preserve
		// characters split across events.
		TOptional<FString> Base64;
		// The agent's return code, on "exited".
		TOptional<int32> Code;
		// What went wrong, on "error".
		TOptional<FString> Message;

		BEGIN_JSON_SERIALIZER
			JSON_SERIALIZE("kind", Kind);
			JSON_SERIALIZE_OPTIONAL("requestId", RequestId)
			JSON_SERIALIZE_OPTIONAL("channelId", ChannelId)
			JSON_SERIALIZE_OPTIONAL("base64", Base64)
			JSON_SERIALIZE_OPTIONAL("code", Code)
			JSON_SERIALIZE_OPTIONAL("message", Message)
		END_JSON_SERIALIZER
	};

	// Starts the configured agent and forwards its output to the web page.
	class FAgentProcessHost
	{
	public:
		FAgentProcessHost(
			IWebJavaScriptExecutor& InWebJavaScriptExecutor,
			IWebJavaScriptDelegateBinder& InWebJavaScriptDelegateBinder,
			FConfig InConfig,
			FAgentProcessFactory InProcessFactory,
			FSimpleMulticastDelegate& UnbindDelegate = FCoreDelegates::OnPreExit);

		FAgentProcessHost(const FAgentProcessHost&) = delete;
		FAgentProcessHost& operator=(const FAgentProcessHost&) = delete;

		~FAgentProcessHost();

		// Deliver what the agents have produced since the last flush, up to
		// MaxOutputBytesPerFlush from each.
		//
		// The ticker calls this method. Tests can call it directly.
		void FlushOutput();

		// Close all channels without output or exit events. Use when replacing a page whose
		// in-memory channel IDs will be lost. The binding remains available to the next page.
		void CloseAllChannels();

		// Cap bytes per agent per flush to bound encoding and marshaling work on the game thread.
		static const int32 MaxOutputBytesPerFlush;

		// Any frame can call Open, but only the main frame learns the channel IDs it needs to
		// close agents. Bound the agents another frame can leave running.
		static const int32 MaxOpenChannels;

		// Function the assistant web page implements to receive these events.
		static const FString OnAgentProcessEventFunctionName;

	private:
		void HandleOpen(const FString& RequestId);
		void HandleWrite(const FString& ChannelId, const FString& Payload);
		void HandleClose(const FString& ChannelId);

		// Deliver one channel's output. Returns whether its agent has ended, which is when the
		// caller drops the channel.
		bool FlushChannel(const FString& ChannelId, IAgentProcess& Process);

		// Release the binding and its strong UObject reference before editor shutdown destroys
		// UObjects. Also safe to call from the host destructor after that release.
		void Shutdown();

		void PushEvent(const FAgentProcessEvent& Event);

		IWebJavaScriptExecutor& WebJavaScriptExecutor;
		FConfig Config;
		FAgentProcessFactory ProcessFactory;
		TStrongObjectPtr<UAIAssistantAgentProcessDelegate> AgentProcessDelegate;
		TMap<FString, TSharedRef<IAgentProcess>> ChannelsById;
		FTSTicker::FDelegateHandle FlushTickerHandle;
		UE::ToolsetRegistry::FDelegateHandleRaii UnbindDelegateHandle;
	};
}
