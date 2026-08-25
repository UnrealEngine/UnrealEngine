// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <atomic>

#include "Async/Future.h"
#include "Async/Mutex.h"
#include "Async/RecursiveMutex.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "IWebBrowserWindow.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"

#include "AIAssistantConsole.h"
#include "AIAssistantConversationReadyExecutor.h"
#include "AIAssistantLog.h"
#include "AIAssistantStagingBackend.h"
#include "AIAssistantWebApi.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptExecutor.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

namespace UE::FileSandboxCore
{
	class ISandboxInstance;
}

struct FAssetData;

namespace UE::AIAssistant
{
	// Assistant web application.
	class FWebApplication : public TSharedFromThis<FWebApplication, ESPMode::ThreadSafe>
	{
	public:
		static constexpr float DefaultToolCallBlockingWindowSeconds = 5.0f;

		// Load state of the AI Assistant URL.
		enum class ELoadState
		{
			NotLoaded,
			Error,
			Complete,
		};

	public:
		// This *must* be constructed using MakeShared.
		explicit FWebApplication(
			TFunction<TSharedPtr<FWebApi>()>&& WebApiFactory,
			const FString& DevOptionsRawJson = FString());

		virtual ~FWebApplication();

		// Fires once when this WebApplication is being destroyed.
		FSimpleMulticastDelegate OnShutdown;

		// Disable move and delete.
		FWebApplication(const FWebApplication&) = delete;
		FWebApplication& operator=(const FWebApplication&) = delete;
		FWebApplication(FWebApplication&&) = delete;
		FWebApplication& operator=(FWebApplication&&) = delete;

		using FOnConversationUpdated =
			TMulticastDelegate<void(FWebApplication&, const FConversationUpdateEvent&)>;

		// Fires on the game thread for each conversation update event received from the
		// frontend (e.g. Started, MessagesUpdated, Complete, Stopped). Mirrors the JavaScript
		// onConversationUpdate callback. Bind and unbind on the game thread.
		FOnConversationUpdated OnConversationUpdated;

		// Create a new conversation with no creation options.
		TFuture<TValueOrError<void, FString>> CreateConversation();

		// Create a new conversation. SystemPrompt / DevOptionsJson, when non-empty,
		// are applied to the new conversation. The returned future resolves when the
		// frontend's createConversation call completes; it does not carry the new
		// conversation's id, which can be learned from OnConversationUpdated.
		virtual TFuture<TValueOrError<void, FString>> CreateConversation(
			const FString& SystemPrompt,
			const FString& DevOptionsJson);

		// Retrieve the conversation with the given ID as a parsed FConversation.
		// If ConversationId is unset, the active conversation is used.
		virtual TFuture<TValueOrError<FConversation, FString>> GetConversation(
			const TOptional<FConversationId>& ConversationId = TOptional<FConversationId>());

		// Add a user message to the existing conversation.
		// Returned future resolves with the canonical conversation ID the message was added to.
		virtual TFuture<TValueOrError<FConversationId, FString>> AddUserMessageToConversation(
			FAddMessageToConversationOptions&& Options);

		// Add pending files modified by tool calls to the conversation.
		void UpdatePendingFileList(FUpdatePendingFileListOptions&& Options);

		// Send dropped assets to the frontend. Returns false without dispatching if the
		// application isn't loaded.
		bool DispatchAssetsDropped(TArrayView<const FAssetData> Assets);

		// Should be called before navigation to a new webpage occurs.
		void OnBeforeNavigation(const FString& Url, const FWebNavigationRequest& Request);

		// Should be called to notify that a page load is complete.
		void OnPageLoadComplete();

		// Notify the application that a page load error occurred.
		void OnPageLoadError();

		// Get the load state of the application.
		// If the application enters ELoadState::Error a new instance of this object must be
		// created to use the application.
		ELoadState GetLoadState() const;

		// Get the current agent environment.
		TUniquePtr<FAgentEnvironment> GetAgentEnvironment(bool bUseUefnMode);

		friend class FSequentialToolCallProcessor;
		friend class FAIAssistantWebApplicationAccessor;

	private:
		// Handle language / culture changed notification.
		void OnCultureChanged();

		// Update the agent environment exposed to the assistant.
		void TryUpdateAgentEnvironment(bool bUseUefnMode, bool bForce = false);

		// Check a result for an error, logging the error if one is present, setting the load state
		// to error and returning true. Returns false if the result does not have an error.
		template<typename ValueType>
		bool HandleErrorResult(
			const FString& HandlerContext,
			const TValueOrError<ValueType, FString>& Result)
		{
			if (Result.HasError())
			{
				UE_LOGF(
					LogAIAssistant, Error,
					"JavaScript Execution Failed %ls: '%ls'",
					*HandlerContext, *Result.GetError());
				ResetState(ELoadState::Error);
				return true;
			}
			return false;
		}

		// Ensure state that needs to lazily initialized is initialized.
		void EnsureInitialized();

		// Register for conversation updates. Called when IsLoaded() becomes true.
		void RegisterForConversationUpdates();

		// Get / create the web API.
		TSharedPtr<FWebApi> EnsureWebApi();

		// Ensure the web API is initialized and get a reference to it if possible.
		// Returns true if the function was executed, false if the web API was not available.
		//
		// NOTE: The provided reference to the web API is only valid within the current stack
		// frame. If the web API needs to be accessed later (e.g in a future continuation) it
		// should be requested again using this method.
		bool WithWebApi(TFunction<void(FWebApi&)>&& UsingWebApi);

		/**
		 * Invoke UsingWebApi with the WebApi when available; otherwise resolve Promise with a
		 * shutdown error. This wraps the common pattern of returning a TFuture-backed result
		 * that must fail cleanly when the application is not loaded.
		 * @param Promise Promise to fail with a shutdown error if the WebApi is unavailable.
		 * @param UsingWebApi Callable invoked with the WebApi reference if available.
		 */
		template<typename T>
		void WithWebApiOrFailPromise(
			const TSharedRef<TPromise<TValueOrError<T, FString>>>& Promise,
			TFunction<void(FWebApi&)>&& UsingWebApi)
		{
			if (!WithWebApi(MoveTemp(UsingWebApi)))
			{
				Promise->SetValue(MakeError(WebApplicationShutDownMessage));
			}
		}

		// Error message used when an operation fails because the web API is unavailable.
		static const FString WebApplicationShutDownMessage;

		// Error message used when an operation fails because the application has not
		// finished loading (distinct from having been shut down).
		static const FString WebApplicationNotLoadedMessage;

		// Use the web API when the conversation is ready.
		// IMPORTANT: See caveats in WithWebApi() documentation.
		// NOTE: It's possible that UsingWebApi is never called if ConversationReadyExecutor's
		// queue is flushed.
		void WithWebApiWhenConversationReady(
			TFunction<void(FWebApi&)>&& UsingWebApi);

		// Reset the conversation state.
		void ResetConversationState();

		// Resets load/conversation state without tearing down the WebApi.
		void ResetPageState();

		// Whether the assistant application has been loaded.
		bool IsLoaded() const;

	protected:
		// Reset the application state.
		void ResetState(const TOptional<ELoadState>&& NewLoadState = TOptional<ELoadState>());

		// Get the toolset registry. This is virtual to allow overriding in tests.
		virtual UE::ToolsetRegistry::FToolsetRegistry& GetToolsetRegistry();

		// Handle updates to the conversation.
		TFuture<TValueOrError<void, FString>> OnConversationUpdate(const FConversationId& ConversationId);

		// Handle pending file decision (accept/reject) from the user.
		void OnPendingFileDecision(const FOnPendingFileDecisionOptions& Options);

		// Handle an asset-open request from the frontend.
		void OnAssetOpen(const FString& AssetPath);

		// Handle stop generating notification from the frontend.
		void OnStopGenerating(const FConversationId& ConversationId);

		// Check whether a conversation has been cancelled by the user.
		bool IsConversationCancelled(const FString& ConversationId) const;

		// Process a message from the conversation.
		virtual bool ProcessMessage(const FMessage& Message, const FString& ConversationId);

		// Extract all tool call IDs from their responses in a set of messages and store
		// them in ProcessedToolCallIds.
		void TrackToolResponses(const TArray<FMessage>& Messages);

		// Process a tool call message.
		virtual TFuture<TValueOrError<void, FString>> ProcessToolCallContent(
			const FToolCallContent& ToolCall, const FString& ConversationId);

		// Answer a tool call that outlasted its blocking window. The tool keeps running.
		void OnToolCallBackgrounded(
			const FString& ToolName, const FString& ToolCallId, const FString& ConversationId);

		// Report a finished tool call: its staging attribution, and either the answer or,
		// when the call was already answered as backgrounded, the outcome as context.
		void OnToolCallSettled(
			TUniquePtr<IToolCallScope> Scope,
			const FString& ToolName,
			const FString& ToolCallId,
			const FString& ConversationId,
			const TValueOrError<FString, FString>& ToolResult,
			bool bWasBackgrounded);


	private:
		// Handles deferring adding messages until a conversation is ready.
		FConversationReadyExecutor ConversationReadyExecutor;
		// Used to construct the web API.
		const TFunction<TSharedPtr<FWebApi>()> CreateWebApi;
		// Raw JSON string for dev options passed to the agent environment.
		FString DevOptionsRawJson;
		// Read from the ToolCallBlockingWindowSeconds dev option at construction.
		float ToolCallBlockingWindowSeconds = DefaultToolCallBlockingWindowSeconds;
		UE::FMutex InitializationMutex;
		// Subscription to a cvar that controls the mode of the assistant.
		TOptional<FUefnModeSubscription> UefnModeSubscription;
		// Reference to a culture change notification delegate.
		UE::ToolsetRegistry::FDelegateHandleRaii CultureChangeDelegateHandle;

		// Handle for conversation update registration.
		TOptional<FWebApi::FEventCallbackHandle> OnConversationUpdateHandle;
		// Handle for pending file decision registration.
		TOptional<FWebApi::FEventCallbackHandle> OnPendingFileDecisionHandle;
		// Handle for asset-open callback registration.
		TOptional<FWebApi::FEventCallbackHandle> OnAssetOpenHandle;
		// The set of message IDs that have been processed previously.
		TSet<FMessageId> ProcessedMessageIds;
		// Set of tool call IDs that have been processed.
		TSet<FString> ProcessedToolCallIds;
		// Set of conversation IDs that the user has cancelled via "Stop Generating".
		// Guarded by StateMutex.
		TSet<FString> CancelledConversationIds;

		// Guards:
		// * MaybeWebApi
		// * bAgentEnvironmentIsUefn
		// * bRequestedAgentEnvironmentIsUefn
		// * bPageLoaded
		// * bApplicationAvailable
		// * LoadState
		// * CancelledConversationIds
		mutable UE::FRecursiveMutex StateMutex;

		// Interface for the assistant web application.
		TSharedPtr<FWebApi> MaybeWebApi;

		// Current agent environment mode if set.
		TOptional<bool> bAgentEnvironmentIsUefn;
		// Requested agent environment mode.
		bool bRequestedAgentEnvironmentIsUefn = false;

		// Whether a page load is complete.
		bool bPageLoaded = false;
		// Whether the application is available on the loaded page.
		bool bApplicationAvailable = false;
		// State of the application.
		ELoadState LoadState = ELoadState::NotLoaded;

		UE::ToolsetRegistry::FDelegateHandleRaii OnToolsetRegisteredCallbackHandle;

		// Generation counter for environment updates. Incremented each time an update starts;
		// only the latest generation's completion unblocks EDA responses.
		std::atomic<uint32> AgentEnvironmentUpdateGeneration = 0;

		// Owns all staging orchestration: per-conversation change tracking, tool-call
		// entry, and accept/revert handling. The concrete backend (sandbox or source
		// control) is chosen in EnsureInitialized() from the dev options.
		TSharedPtr<IAgentStagingBackend> StagingBackend;

	public:
		// Create a factory for web API instances.
		static TFunction<TSharedPtr<FWebApi>()> CreateWebApiFactory(
			IWebJavaScriptExecutor& JavaScriptExecutor,
			IWebJavaScriptDelegateBinder& JavaScriptDelegateBinder,
			FSimpleMulticastDelegate& UnbindDelegate);
	};
}