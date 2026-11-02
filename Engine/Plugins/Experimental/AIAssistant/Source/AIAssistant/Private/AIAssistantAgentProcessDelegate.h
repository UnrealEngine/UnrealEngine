// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

#include "AIAssistantWebJavaScriptDelegateBinder.h"

#include "AIAssistantAgentProcessDelegate.generated.h"

namespace UE::AIAssistant
{
	class FAgentProcessDelegateAccessor;
}

// JavaScript binding at window.ue.aiassistantagentprocess. Lowercase names match the engine's
// default binding-name conversion. The fixed name is scoped to each browser window.
// Permanent bindings are exposed to every frame and replayed on navigation.
UCLASS()
class UAIAssistantAgentProcessDelegate : public UObject
{
	friend class UE::AIAssistant::FAgentProcessDelegateAccessor;

	GENERATED_BODY()

public:
	// Install handlers before binding. Page calls arrive on the game thread.
	TFunction<void(const FString& RequestId)> OnEnvironment;
	TFunction<void(const FString& RequestId)> OnOpen;
	TFunction<void(const FString& ChannelId, const FString& Payload)> OnWrite;
	TFunction<void(const FString& ChannelId)> OnClose;

	void Bind(UE::AIAssistant::IWebJavaScriptDelegateBinder& WebJavaScriptDelegateBinder);

	// Call before the binder is destroyed. UObject garbage collection can happen after the host
	// and binder have been destroyed. FAgentProcessHost calls this during shutdown.
	void Unbind();

protected:
	// Return session settings through a main-frame event, as Open does. MCP descriptors can
	// include credentials.
	UFUNCTION(BlueprintCallable, Category = "AgentProcess", meta = (BlueprintInternalUseOnly))
	void Environment(const FString& RequestId);

	// Start the configured agent and report an "opened" or "error" event with RequestId.
	// ExecuteJavaScript sends events to the main frame. UFUNCTION return values would instead
	// expose results to the calling frame, including embedded frames from other origins.
	UFUNCTION(BlueprintCallable, Category = "AgentProcess", meta = (BlueprintInternalUseOnly))
	void Open(const FString& RequestId);

	UFUNCTION(BlueprintCallable, Category = "AgentProcess", meta = (BlueprintInternalUseOnly))
	void Write(const FString& ChannelId, const FString& Payload);

	// Discard the channel's remaining output when closing it.
	UFUNCTION(BlueprintCallable, Category = "AgentProcess", meta = (BlueprintInternalUseOnly))
	void Close(const FString& ChannelId);

	void BeginDestroy() override;

private:
	TOptional<UE::AIAssistant::FScopedWebJavaScriptDelegateBinder>
		ScopedWebJavaScriptDelegateBinder;

public:
	// Name of this object when registered with the JavaScript binder.
	static const FString Name;
};
