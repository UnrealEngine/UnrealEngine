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
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"

#include "AIAssistantAssetTypes.h"
#include "AIAssistantConversationTypes.h"
#include "AIAssistantToolCallScheduler.h"
#include "AIAssistantWebHostServices.h"
#include "ToolsetRegistry/DelegateHandle.h"
#include "ToolsetRegistry/ToolCallContext.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

class SAIAssistantWebBrowser;

namespace UE::AIAssistant
{
	class FConversationReadyExecutor;
	class FSpyWebApplication;
	struct FAgentEnvironment;
	class FWebApi;
	class FProjectIdSubscription;
	class FUefnModeSubscription;
	class IWebJavaScriptDelegateBinder;
	class IWebJavaScriptExecutor;
	// Assistant web application.
	class FWebApplication :
		public TSharedFromThis<FWebApplication, ESPMode::ThreadSafe>,
		public IToolCallSink
	{
	public:
		static constexpr float DefaultToolCallBlockingWindowSeconds = 5.0f;
		// Whether a tool call may be backgrounded when the EnableToolCallBackgrounding dev
		// option is absent or unusable. Flip to true to make backgrounding the default.
		static constexpr bool DefaultEnableToolCallBackgrounding = false;

		// Load state of the AI Assistant URL.
		enum class ELoadState
		{
			NotLoaded,
			Error,
			Complete,
		};

	public:
		// This *must* be constructed using MakeShared.
		virtual AIASSISTANT_API ~FWebApplication();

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
		AIASSISTANT_API TFuture<TValueOrError<void, FString>> CreateConversation();

		// Create a new conversation. SystemPrompt / DevOptionsJson, when non-empty,
		// are applied to the new conversation. The returned future resolves when the
		// frontend's createConversation call completes; it does not carry the new
		// conversation's id, which can be learned from OnConversationUpdated.
		virtual AIASSISTANT_API TFuture<TValueOrError<void, FString>> CreateConversation(
			const FString& SystemPrompt,
			const FString& DevOptionsJson);

		// Select an existing conversation after the frontend is ready.
		AIASSISTANT_API TFuture<TValueOrError<void, FString>> SelectConversation(
			const FConversationId& ConversationId);

		// Retrieve the conversation with the given ID as a parsed FConversation.
		// If ConversationId is unset, the active conversation is used.
		virtual AIASSISTANT_API TFuture<TValueOrError<FConversation, FString>> GetConversation(
			const TOptional<FConversationId>& ConversationId = TOptional<FConversationId>());

		// Add a user message to the existing conversation.
		// Returned future resolves with the canonical conversation ID the message was added to.
		virtual AIASSISTANT_API TFuture<TValueOrError<FConversationId, FString>> AddUserMessageToConversation(
			FAddMessageToConversationOptions&& Options);

		// Add pending files modified by tool calls to the conversation.
		AIASSISTANT_API void UpdatePendingFileList(FUpdatePendingFileListOptions&& Options);

		// Send dropped assets to the frontend. Returns false without dispatching if the application is not loaded.
		AIASSISTANT_API bool DispatchAssetsDropped(TArrayView<const FAssistantAssetRef> Assets);

		// Should be called before navigation to a new webpage occurs.
		AIASSISTANT_API void OnBeforeNavigation(const FString& Url, const FWebNavigationRequest& Request);

		// Should be called to notify that a page load is complete.
		AIASSISTANT_API void OnPageLoadComplete();

		// Notify the application that a page load error occurred.
		AIASSISTANT_API void OnPageLoadError();

		// Get the load state of the application.
		// If the application enters ELoadState::Error a new instance of this object must be
		// created to use the application.
		AIASSISTANT_API ELoadState GetLoadState() const;

		friend class FAIAssistantWebApplicationAccessor;

	private:
		FWebApplication(TFunction<TSharedPtr<FWebApi>()>&& WebApiFactory, const FString& DevOptionsRawJson = FString());
		FWebApplication(TFunction<TSharedPtr<FWebApi>()>&& WebApiFactory, const FString& DevOptionsRawJson, FWebHostServices HostServices);
		static TSharedPtr<FWebApplication> Create(TFunction<TSharedPtr<FWebApi>()>&& WebApiFactory, const FString& DevOptionsRawJson, FWebHostServices HostServices);
		TUniquePtr<FAgentEnvironment> GetAgentEnvironment(bool bUseUefnMode);
		static TFunction<TSharedPtr<FWebApi>()> CreateWebApiFactory(IWebJavaScriptExecutor& JavaScriptExecutor, IWebJavaScriptDelegateBinder& JavaScriptDelegateBinder, FSimpleMulticastDelegate& UnbindDelegate);
		friend class ::SAIAssistantWebBrowser;
		friend class FSpyWebApplication;

		// Handle language / culture changed notification.
		void OnCultureChanged();

		// Update the agent environment exposed to the assistant.
		void TryUpdateAgentEnvironment(bool bUseUefnMode, bool bForce = false);

		// Check a result for an error, logging the error if one is present, setting the load state
		// to error and returning true. Returns false if the result does not have an error.
		template<typename ValueType>
		bool HandleErrorResult(const FString& HandlerContext, const TValueOrError<ValueType, FString>& Result);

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
			TFunction<void(FWebApi&)>&& UsingWebApi);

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
		AIASSISTANT_API FWebApplication();

		// Reset the application state.
		AIASSISTANT_API void ResetState(const TOptional<ELoadState>&& NewLoadState = TOptional<ELoadState>());

		// Get the toolset registry. This is virtual to allow overriding in tests.
		virtual AIASSISTANT_API UE::ToolsetRegistry::FToolsetRegistry& GetToolsetRegistry();

		// Handle updates to the conversation.
		AIASSISTANT_API TFuture<TValueOrError<void, FString>> OnConversationUpdate(const FConversationId& ConversationId);

		// Handle pending file decision (accept/reject) from the user.
		AIASSISTANT_API void OnPendingFileDecision(const FOnPendingFileDecisionOptions& Options);

		// Handle an asset-open request from the frontend.
		AIASSISTANT_API void OnAssetOpen(const FString& AssetPath);

		// Handle stop generating notification from the frontend.
		AIASSISTANT_API void OnStopGenerating(const FConversationId& ConversationId);

		// Check whether a conversation has been cancelled by the user.
		AIASSISTANT_API bool IsConversationCancelled(const FString& ConversationId) const;

		// Process a message from the conversation.
		virtual AIASSISTANT_API bool ProcessMessage(const FMessage& Message, const FString& ConversationId);

		// Extract all tool call IDs from their responses in a set of messages and store
		// them in ProcessedToolCallIds.
		AIASSISTANT_API void TrackToolResponses(const TArray<FMessage>& Messages);

		/**
		 * Execute one tool call and post its response to the conversation.
		 *
		 * @param ToolCall The call to run. One with no id is rejected, because a call that
		 *        cannot be named cannot be answered.
		 * @param ConversationId The conversation the response is posted to.
		 * @param CancellationToken Polled by the tool to stop early. A null token - the
		 *        default - runs the call uncancellable, which is what a caller with no
		 *        scheduler record to signal should pass.
		 * @return Settles when the call is answered, which for a backgrounded call is
		 *         before its tool finishes.
		 */
		virtual AIASSISTANT_API TFuture<TValueOrError<void, FString>> ProcessToolCallContent(
			const FToolCallContent& ToolCall,
			const FString& ConversationId,
			UE::ToolsetRegistry::FToolCancellationToken CancellationToken = {});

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

		// IToolCallSink.
		virtual AIASSISTANT_API void Dispatch(FToolCallRecord Record) override;
		virtual AIASSISTANT_API void Answer(FToolCallRecord Record) override;
		virtual AIASSISTANT_API void ReportOutcome(FToolCallRecord Record) override;

	private:
		// Handles deferring adding messages until a conversation is ready.
		TUniquePtr<FConversationReadyExecutor> ConversationReadyExecutor;
		// Used to construct the web API.
		const TFunction<TSharedPtr<FWebApi>()> CreateWebApi;
		// Raw JSON string for dev options passed to the agent environment.
		FString DevOptionsRawJson;
		// Read from the EnableToolCallBackgrounding dev option at construction. Off by
		// default: a tool call blocks until it finishes and is never answered early.
		bool bEnableToolCallBackgrounding = DefaultEnableToolCallBackgrounding;
		// Read from the ToolCallBlockingWindowSeconds dev option at construction. Unused
		// while bEnableToolCallBackgrounding is false.
		float ToolCallBlockingWindowSeconds = DefaultToolCallBlockingWindowSeconds;
		FWebHostServices HostServices;
		UE::FMutex InitializationMutex;
		// Subscription to a cvar that controls the mode of the assistant.
		TUniquePtr<FUefnModeSubscription> UefnModeSubscription;
		// Subscription to a cvar that carries the id of the host's open project.
		TUniquePtr<FProjectIdSubscription> ProjectIdSubscription;
		// Reference to a culture change notification delegate.
		UE::ToolsetRegistry::FDelegateHandleRaii CultureChangeDelegateHandle;

		// Handle for conversation update registration.
		TOptional<TTuple<FString, FString>> OnConversationUpdateHandle;
		// Handle for pending file decision registration.
		TOptional<TTuple<FString, FString>> OnPendingFileDecisionHandle;
		// Handle for asset-open callback registration.
		TOptional<TTuple<FString, FString>> OnAssetOpenHandle;
		// The set of message IDs that have been processed previously.
		TSet<FMessageId> ProcessedMessageIds;
		// Set of tool call IDs that have been processed.
		TSet<FString> ProcessedToolCallIds;
		// Tool calls whose tool is still running. A tool outlives the page that started it,
		// so this deliberately survives a page reset, where it is what tells the abandon
		// path that the tool will answer for itself. On a user's stop it means the opposite:
		// the answer is owed now, and the tool's own result is dropped when it lands.
		TSet<FString> RunningToolCallIds;
		// Tool calls already answered as aborted while their tool kept running. The tool's
		// own result arrives later and would be a second response to the same call, so it
		// is dropped instead. An id is removed when that result lands, and for the same
		// reason as RunningToolCallIds this survives a page reset: the answer it is there to
		// suppress was already posted, and the tool outlives the page that asked for it.
		TSet<FString> AbortedToolCallIds;
		// True only while ResetPageState drains the scheduler. Drain forces every unfinished
		// call to Canceled, the state a user's stop also produces, so this is what keeps a
		// navigation from being reported to the agent as a stop.
		bool bDrainingForPageReset = false;
		// Owns every in-flight tool call. Game thread only, so it is not guarded.
		FToolCallScheduler ToolCallScheduler{this};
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

	};
}
