// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebApplication.h"

#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Internationalization/Culture.h"
#include "Misc/EngineVersion.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/UnrealTemplate.h"

#include "AIAssistantBackgroundableToolCall.h"
#include "AIAssistantConfig.h"
#include "AIAssistantConsole.h"
#include "AIAssistantAgentEnvironmentTypes.h"
#include "AIAssistantConversationReadyExecutor.h"
#include "AIAssistantLog.h"
#include "AIAssistantWebApi.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptExecutor.h"
#include "AIAssistantWebJavaScriptResultDelegate.h"
#include "AIAssistantMessages.h"
#include "AIAssistantToolResponse.h"


namespace UE::AIAssistant
{
	template<typename ValueType>
	bool FWebApplication::HandleErrorResult(const FString& HandlerContext, const TValueOrError<ValueType, FString>& Result)
	{
		if (Result.HasError())
		{
			UE_LOGF(LogAIAssistant, Error, "JavaScript Execution Failed %ls: '%ls'", *HandlerContext, *Result.GetError());
			ResetState(ELoadState::Error);
			return true;
		}
		return false;
	}

	template<typename T>
	void FWebApplication::WithWebApiOrFailPromise(const TSharedRef<TPromise<TValueOrError<T, FString>>>& Promise, TFunction<void(FWebApi&)>&& UsingWebApi)
	{
		if (!WithWebApi(MoveTemp(UsingWebApi)))
		{
			Promise->SetValue(MakeError(WebApplicationShutDownMessage));
		}
	}

	const FString FWebApplication::WebApplicationShutDownMessage = TEXT("WebApplication Shut Down");
	const FString FWebApplication::WebApplicationNotLoadedMessage =
		TEXT("WebApplication is not loaded");

	namespace
	{
		/**
		 * Read the tool call blocking window from the dev options JSON.
		 *
		 * @return The configured window in seconds, or the default when absent,
		 *         unparseable, negative or not finite. Zero is honored.
		 */
		float ReadToolCallBlockingWindowSeconds(const FString& DevOptionsRawJson)
		{
			const float Default = FWebApplication::DefaultToolCallBlockingWindowSeconds;
			if (DevOptionsRawJson.IsEmpty())
			{
				return Default;
			}

			TSharedPtr<FJsonObject> DevOptions;
			const TSharedRef<TJsonReader<>> Reader =
				TJsonReaderFactory<>::Create(DevOptionsRawJson);
			if (!FJsonSerializer::Deserialize(Reader, DevOptions) || !DevOptions.IsValid())
			{
				UE_LOGF(LogAIAssistant, Warning,
					"Dev options are not valid JSON; using the default tool call blocking "
					"window of %.1fs",
					Default);
				return Default;
			}

			// Absent is the ordinary case; only a present-but-unusable option warrants a warning.
			if (!DevOptions->HasField(TEXT("ToolCallBlockingWindowSeconds")))
			{
				return Default;
			}

			double Configured = 0.0;
			if (!DevOptions->TryGetNumberField(
				TEXT("ToolCallBlockingWindowSeconds"), Configured))
			{
				UE_LOGF(LogAIAssistant, Warning,
					"Dev option ToolCallBlockingWindowSeconds is not a number; using the "
					"default %.1fs",
					Default);
				return Default;
			}

			if (Configured < 0.0 || !FMath::IsFinite(Configured))
			{
				UE_LOGF(LogAIAssistant, Warning,
					"Dev option ToolCallBlockingWindowSeconds is not a usable delay (%.2f); "
					"using the default %.1fs",
					Configured, Default);
				return Default;
			}

			UE_LOGF(LogAIAssistant, Verbose,
				"Tool call blocking window set to %.2fs by dev options", Configured);
			return static_cast<float>(Configured);
		}

		/**
		 * Read whether tool call backgrounding is enabled from the dev options JSON.
		 *
		 * @return The configured value, or DefaultEnableToolCallBackgrounding when absent
		 *         or not a boolean.
		 */
		bool ReadEnableToolCallBackgrounding(const FString& DevOptionsRawJson)
		{
			const bool Default = FWebApplication::DefaultEnableToolCallBackgrounding;
			if (DevOptionsRawJson.IsEmpty())
			{
				return Default;
			}

			TSharedPtr<FJsonObject> DevOptions;
			const TSharedRef<TJsonReader<>> Reader =
				TJsonReaderFactory<>::Create(DevOptionsRawJson);
			if (!FJsonSerializer::Deserialize(Reader, DevOptions) || !DevOptions.IsValid())
			{
				// ReadToolCallBlockingWindowSeconds already warned about the same JSON.
				return Default;
			}

			// Absent is the ordinary case; only a present-but-unusable option warrants a warning.
			if (!DevOptions->HasField(TEXT("EnableToolCallBackgrounding")))
			{
				return Default;
			}

			bool bConfigured = false;
			if (!DevOptions->TryGetBoolField(
				TEXT("EnableToolCallBackgrounding"), bConfigured))
			{
				UE_LOGF(LogAIAssistant, Warning,
					"Dev option EnableToolCallBackgrounding is not a boolean; using the "
					"default (%ls)",
					Default ? TEXT("enabled") : TEXT("disabled"));
				return Default;
			}

			UE_LOGF(LogAIAssistant, Verbose,
				"Tool call backgrounding %ls by dev options",
				bConfigured ? TEXT("enabled") : TEXT("disabled"));
			return bConfigured;
		}

		/**
		 * What to tell the agent about a call the scheduler abandoned.
		 *
		 * @param State The record's state. Only Skipped is distinguishable on its own:
		 *        a page reset drains through Canceled, which is also what a user's stop
		 *        leaves behind.
		 * @param bPageWasReset Whether the abandonment came from a page reset.
		 * @return The abort text for the tool response.
		 */
		FString AbortReasonFor(EToolCallState State, bool bPageWasReset)
		{
			if (State == EToolCallState::Skipped)
			{
				return TEXT("Tool call aborted due to previous failure");
			}
			if (bPageWasReset)
			{
				return TEXT("Tool call aborted: the assistant page was reset");
			}
			return TEXT("Tool call aborted: user stopped generation");
		}
	}

	FWebApplication::FWebApplication() :
		FWebApplication([]() -> TSharedPtr<FWebApi> { return nullptr; })
	{
	}

	FWebApplication::FWebApplication(
		TFunction<TSharedPtr<FWebApi>()>&& WebApiFactory,
		const FString& InDevOptionsRawJson) :
		FWebApplication(MoveTemp(WebApiFactory), InDevOptionsRawJson, FWebHostServices())
	{
	}

	FWebApplication::FWebApplication(
		TFunction<TSharedPtr<FWebApi>()>&& WebApiFactory,
		const FString& InDevOptionsRawJson,
		FWebHostServices InHostServices) :
		ConversationReadyExecutor(MakeUnique<FConversationReadyExecutor>(
			[this]() -> FExecuteWhenReady::EExecuteWhenReadyState
			{
				// Extend the conversation ready executor to query the current URL and block
				// execution if an error has occurred.
				return LoadState == ELoadState::Error
					? FExecuteWhenReady::EExecuteWhenReadyState::Reject
					: IsLoaded()
						? FExecuteWhenReady::EExecuteWhenReadyState::Execute
						: FExecuteWhenReady::EExecuteWhenReadyState::Wait;
			})),
		CreateWebApi(MoveTemp(WebApiFactory)),
		DevOptionsRawJson(InDevOptionsRawJson),
		bEnableToolCallBackgrounding(
			ReadEnableToolCallBackgrounding(InDevOptionsRawJson)),
		ToolCallBlockingWindowSeconds(
			ReadToolCallBlockingWindowSeconds(InDevOptionsRawJson)),
		HostServices(MoveTemp(InHostServices))
	{
	}

	TSharedPtr<FWebApplication> FWebApplication::Create(TFunction<TSharedPtr<FWebApi>()>&& WebApiFactory, const FString& DevOptionsRawJson, FWebHostServices HostServices)
	{
		return MakeShareable(new FWebApplication(MoveTemp(WebApiFactory), DevOptionsRawJson, MoveTemp(HostServices)));
	}

	FWebApplication::~FWebApplication()
	{
		OnShutdown.Broadcast();
	}

	TFuture<TValueOrError<void, FString>> FWebApplication::CreateConversation()
	{
		return CreateConversation(FString(), FString());
	}

	TFuture<TValueOrError<void, FString>> FWebApplication::CreateConversation(
		const FString& SystemPrompt, const FString& DevOptionsJson)
	{
		FCreateConversationOptions Options;
		if (!SystemPrompt.IsEmpty())
		{
			Options.SystemPrompt = SystemPrompt;
		}
		Options.DevOptionsRawJson = DevOptionsJson;

		// The promise is owned by the JS continuation; the unbind broadcast fails
		// in-flight JS futures on teardown, so it cannot be left unresolved.
		TSharedPtr<TPromise<TValueOrError<void, FString>>> Promise =
			MakeShared<TPromise<TValueOrError<void, FString>>>();
		TFuture<TValueOrError<void, FString>> Future = Promise->GetFuture();

		bool bCalled = WithWebApi(
			[this, &Options, &Promise](FWebApi& WebApi) -> void
			{
				UE_LOGF(LogAIAssistant, Display, "Create conversation...");
				if (ConversationReadyExecutor->SetCreatingConversation(true))
				{
					// Another creation is already in flight; skip the JS call.
					Promise->SetValue(MakeError(FString(TEXT(
						"A conversation is already being created; retry after "
						"the in-flight creation completes."))));
					return;
				}
				WebApi.CreateConversation(Options).Next(
					[WeakThis = SharedThis(this).ToWeakPtr(), Promise](
						const TValueOrError<void, FString>& Result) -> void
					{
						auto This = WeakThis.Pin();
						if (This)
						{
							UE_LOGF(
								LogAIAssistant, Display, "Create conversation %s",
								Result.HasError() ? "failed" : "succeeded");
							This->ConversationReadyExecutor->SetCreatingConversation(false);
							(void)This->HandleErrorResult(TEXT("CreateConversation"), Result);
						}
						if (Result.HasError())
						{
							Promise->SetValue(MakeError(Result.GetError()));
						}
						else
						{
							Promise->SetValue(MakeValue());
						}
					});
			});

		if (!bCalled)
		{
			Promise->SetValue(MakeError(FString(WebApplicationNotLoadedMessage)));
		}
		return Future;
	}

	TFuture<TValueOrError<void, FString>> FWebApplication::SelectConversation(
		const FConversationId& ConversationId)
	{
		auto Promise = MakeShared<TPromise<TValueOrError<void, FString>>>();
		ConversationReadyExecutor->ExecuteWhenReady(
			[WeakThis = SharedThis(this).ToWeakPtr(), ConversationId, Promise](EExecuteWhenReadyResult Result)
			{
				if (Result == EExecuteWhenReadyResult::Cancel)
				{
					Promise->SetValue(MakeError(WebApplicationShutDownMessage));
					return;
				}
				TSharedPtr<FWebApplication> This = WeakThis.Pin();
				if (!This.IsValid())
				{
					Promise->SetValue(MakeError(WebApplicationShutDownMessage));
					return;
				}
				This->WithWebApiOrFailPromise<void>(Promise,
					[ConversationId, Promise](FWebApi& WebApi)
					{
						WebApi.SelectConversation(ConversationId).Next(
							[Promise](TValueOrError<void, FString> Result)
							{
								Promise->SetValue(MoveTemp(Result));
							});
					});
			});
		return Promise->GetFuture();
	}

	TFuture<TValueOrError<FConversation, FString>> FWebApplication::GetConversation(
		const TOptional<FConversationId>& ConversationId)
	{
		auto Promise = MakeShared<TPromise<TValueOrError<FConversation, FString>>>();
		WithWebApiOrFailPromise(Promise,
			[ConversationId, Promise](FWebApi& WebApi) -> void
			{
				WebApi.GetConversation(ConversationId).Next(
					[Promise](const TValueOrError<FConversation, FString>& Result) -> void
					{
						if (Result.HasError())
						{
							Promise->SetValue(MakeError(Result.GetError()));
							return;
						}
						Promise->SetValue(MakeValue(Result.GetValue()));
					});
			});
		return Promise->GetFuture();
	}

	TFuture<TValueOrError<FConversationId, FString>> FWebApplication::AddUserMessageToConversation(
		FAddMessageToConversationOptions&& Options)
	{
		UE_LOGF(LogAIAssistant, Verbose, "Add message to conversation, waiting...");
		auto Promise = MakeShared<TPromise<TValueOrError<FConversationId, FString>>>();
		ConversationReadyExecutor->ExecuteWhenReady(
			[WeakThis = SharedThis(this).ToWeakPtr(),
			 Options = MoveTemp(Options),
			 Promise](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Cancel)
				{
					Promise->SetValue(MakeError(WebApplicationShutDownMessage));
					return;
				}
				auto This = WeakThis.Pin();
				UE_LOGF(
					LogAIAssistant, Verbose, "Add message to conversation %s",
					This ? "ready" : "aborted");
				if (!This)
				{
					Promise->SetValue(MakeError(WebApplicationShutDownMessage));
					return;
				}
				This->WithWebApiOrFailPromise(Promise,
					[&Options, Promise](FWebApi& WebApi) -> void
					{
						WebApi.AddMessageToConversation(Options).Next(
							[Promise](TValueOrError<FConversationId, FString> Result)
							{
								if (Result.HasError())
								{
									Promise->SetValue(MakeError(Result.GetError()));
								}
								else
								{
									Promise->SetValue(MakeValue(Result.GetValue()));
								}
							});
					});
			});
		return Promise->GetFuture();
	}

	void FWebApplication::UpdatePendingFileList(
		FUpdatePendingFileListOptions&& Options)
	{
		WithWebApiWhenConversationReady(
			[WeakThis = SharedThis(this).ToWeakPtr(),
			 Options = MoveTemp(Options)](FWebApi& WebApi) -> void
			{
				auto This = WeakThis.Pin();
				if (This) WebApi.UpdatePendingFileList(Options);
			});
	}

	void FWebApplication::OnBeforeNavigation(
		const FString& Url, const FWebNavigationRequest& Request)
	{
		(void)Url;
		(void)Request;
		UE::TUniqueLock StateLock(StateMutex);
		ResetPageState();
		LoadState = ELoadState::NotLoaded;
	}

	void FWebApplication::OnPageLoadComplete()
	{
		EnsureInitialized();
		bPageLoaded = true;

		UE_LOGF(LogAIAssistant, Log, "Page load complete, waiting...");
		EnsureWebApi()->IsAvailable().Next(
			[WeakThis = SharedThis(this).ToWeakPtr()](const auto& IsAvailable) mutable
			{
				auto This = WeakThis.Pin();
				UE_LOGF(
					LogAIAssistant, Log, "Page load complete %s", This ? "ready" : "aborted");
				if (!This) return;

				// If the assistant isn't loaded, reset the application's state.
				if (This->HandleErrorResult(TEXT("IsAvailable"), IsAvailable))
				{
					return;
				}
				if (!(IsAvailable.HasValue() && IsAvailable.GetValue()))
				{
					UE_LOGF(LogAIAssistant, Display, "Assistant not available, resetting...");
					This->ResetState();
					return;
				}

				UE::TUniqueLock StateLock(This->StateMutex);
				This->bApplicationAvailable = true;

				// Configure the assistant and execute any pending operations.
				This->OnCultureChanged();
				This->TryUpdateAgentEnvironment(This->bRequestedAgentEnvironmentIsUefn);
				This->ConversationReadyExecutor->UpdateExecuteWhenReady();

				This->RegisterForConversationUpdates();
			});
	}

	void FWebApplication::OnPageLoadError()
	{
		ResetState(ELoadState::Error);
	}

	FWebApplication::ELoadState FWebApplication::GetLoadState() const
	{
		UE::TUniqueLock StateLock(StateMutex);
		return LoadState;
	}

	void FWebApplication::OnCultureChanged()
	{
		(void)WithWebApi(
			[](FWebApi& WebApi) -> void
			{
				const FString& Language =
					FInternationalization::Get().GetCurrentLanguage()->GetName();
				UE_LOGF(LogAIAssistant, Verbose, "Update locale to %ls", *Language);
				WebApi.UpdateGlobalLocale(Language);
			});
	}

	void FWebApplication::TryUpdateAgentEnvironment(bool bUseUefnMode, bool bForce)
	{
		bRequestedAgentEnvironmentIsUefn = bUseUefnMode;
		// If the mode hasn't changed and the agent environment has been configured, do nothing.
		bool bUefnModeChanged =
			!bAgentEnvironmentIsUefn.IsSet() ||
			bAgentEnvironmentIsUefn.GetValue() != bRequestedAgentEnvironmentIsUefn;
		if (!bForce && !bUefnModeChanged && ConversationReadyExecutor->IsAgentEnvironmentConfigured()) return;

		// Block responses until the backend has the updated agent environment
		ConversationReadyExecutor->NotifyAgentEnvironmentReconfiguring();

		const uint32 AgentUpdateGeneration = ++AgentEnvironmentUpdateGeneration;

		if (!WithWebApi(
			[this, bUseUefnMode, AgentUpdateGeneration](FWebApi& WebApi) -> void
			{
				UE_LOGF(LogAIAssistant, Log, "Update agent environment...");
				// Configure the agent's environment.
				WebApi.AddAgentEnvironment(*GetAgentEnvironment(bUseUefnMode)).Next(
					[WeakThis = SharedThis(this).ToWeakPtr(), bUseUefnMode, AgentUpdateGeneration](
						const auto& Result) mutable -> void
					{
						auto This = WeakThis.Pin();
						UE_LOGF(
							LogAIAssistant, Log, "Update agent environment %s",
							This ? "complete" : "aborted");
						if (!This) return;

						if (This->HandleErrorResult(TEXT("UpdateAgentEnvironment"), Result))
						{
							return;
						}
						const auto& EnvironmentId = Result.GetValue().Id;
						if (!This->WithWebApi(
							[&This, AgentUpdateGeneration, bUseUefnMode, &EnvironmentId](FWebApi& WebApi)
							{
								UE_LOGF(
									LogAIAssistant, Log,
									"Set agent environment to %ls", *EnvironmentId.Id);
								WebApi.SetAgentEnvironment(EnvironmentId);
								This->bAgentEnvironmentIsUefn.Emplace(bUseUefnMode);

								// notify agent configured when all in-flight updates are completed
								if (AgentUpdateGeneration == This->AgentEnvironmentUpdateGeneration)
								{
									This->ConversationReadyExecutor->NotifyAgentEnvironmentConfigured();
									This->LoadState = ELoadState::Complete;
								}
							}))
						{
							This->ResetState(ELoadState::Error);
						}
					});
			}))
		{
			// revert the executor block if the web api is not available
			ConversationReadyExecutor->NotifyAgentEnvironmentConfigured();
		}
	}

	UE::ToolsetRegistry::FToolsetRegistry& FWebApplication::GetToolsetRegistry()
	{
		if (HostServices.ToolsetRegistry.IsValid())
		{
			return *HostServices.ToolsetRegistry;
		}
		UE::ToolsetRegistry::FToolsetRegistry* ToolsetRegistry = UE::ToolsetRegistry::FToolsetRegistry::Get();
		check(ToolsetRegistry);
		return *ToolsetRegistry;
	}

	TFuture<TValueOrError<void, FString>> FWebApplication::OnConversationUpdate(
		const FConversationId& ConversationId)
	{
		auto Promise = MakeShared<TPromise<TValueOrError<void, FString>>>();
		WithWebApiOrFailPromise(Promise,
			[this, ConversationId, Promise](FWebApi& WebApi) -> void
			{
				WebApi.GetConversation(ConversationId).Next(
					[WeakThis = SharedThis(this).ToWeakPtr(), ConversationId, Promise](
						const auto& Result) -> void
					{
						auto This = WeakThis.Pin();
						if (!This)
						{
							Promise->SetValue(MakeError(WebApplicationShutDownMessage));
							return;
						}
						if (Result.HasError())
						{
							Promise->SetValue(MakeError(Result.GetError()));
							return;
						}
						const auto& Conversation = Result.GetValue();
						// Track tool calls that have already been handled.
						This->TrackToolResponses(Conversation.Messages);
						// A new conversation update means a new generation round;
						// clear any previous cancellation for this conversation.
						{
							UE::TUniqueLock StateLock(This->StateMutex);
							This->CancelledConversationIds.Remove(ConversationId.Id);
						}
						// Process each message in the conversation.
						for (const FMessage& Message : Conversation.Messages)
						{
							This->ProcessMessage(Message, ConversationId.Id);
						}
						Promise->SetValue(MakeValue());
					});
			});
		return Promise->GetFuture();
	}

	void FWebApplication::Dispatch(FToolCallRecord Record)
	{
		const FString ConversationId = Record.ConversationId.ToString();

		// A stop pressed before this round arrived left nothing for the scheduler to
		// cancel, so the veto has to happen here, as the call is about to start.
		if (IsConversationCancelled(ConversationId))
		{
			ToolCallScheduler.RequestCancel(Record.ToolCallId);
			// Nothing was started, so nothing will ever acknowledge for it.
			ToolCallScheduler.NotifyCancelAcknowledged(Record.ToolCallId);
			return;
		}

		// Copied because the continuation below outlives this call and captures the id.
		const FName ToolCallId = Record.ToolCallId;
		RunningToolCallIds.Add(ToolCallId.ToString());

		FToolCallContent ToolCall;
		ToolCall.Name = Record.ToolName;
		ToolCall.ArgumentsRawJson = Record.ArgumentsRawJson;
		ToolCall.ToolCallId = ToolCallId.ToString();
		ToolCall.ResponseRequired = true;

		ProcessToolCallContent(
			ToolCall,
			ConversationId,
			Record.CancellationSource.IsSet()
				? UE::ToolsetRegistry::FToolCancellationToken(*Record.CancellationSource)
				: UE::ToolsetRegistry::FToolCancellationToken()).Next(
			[WeakThis = SharedThis(this).ToWeakPtr(), ToolCallId](
				const TValueOrError<void, FString>& Result)
			{
				TSharedPtr<FWebApplication> This = WeakThis.Pin();
				if (!This)
				{
					return;
				}
				// A stopped call still in this set has a tool that has not reported yet, so
				// this answer is its blocking window's rather than the tool's. Retiring the
				// record on it would hand the call's concurrency slot to the next one while
				// this tool is still editing, so OnToolCallSettled retires it instead, once
				// the tool really finishes.
				if (This->AbortedToolCallIds.Contains(ToolCallId.ToString()))
				{
					return;
				}
				// Paired with the Add above rather than left to OnToolCallSettled, which
				// ProcessToolCallContent's early returns never reach. The set is never
				// cleared wholesale, so an id dropped here would stay for good.
				This->RunningToolCallIds.Remove(ToolCallId.ToString());
				// Always the game thread: FBackgroundableToolCall settles the answer
				// inside RunOnGameThread, and the scheduler is game-thread only.
				// The scheduler only needs to know whether the round may continue;
				// the tool's own output was already answered by OnToolCallSettled.
				This->ToolCallScheduler.NotifyToolSettled(
					ToolCallId,
					Result.HasError()
						? TValueOrError<FString, FString>(MakeError(Result.GetError()))
						: TValueOrError<FString, FString>(MakeValue(FString())));
			});
	}

	void FWebApplication::Answer(FToolCallRecord Record)
	{
		// Two states are answered by the path that produced them: Completed by
		// OnToolCallSettled, which has the tool's result, and Backgrounded by
		// OnToolCallBackgrounded, which reports that the work continues. Only an
		// abandoned call needs an answer from here.
		if (Record.State == EToolCallState::Completed
			|| Record.State == EToolCallState::Backgrounded)
		{
			return;
		}
		const FString ToolCallId = Record.ToolCallId.ToString();
		const bool bToolStillRunning = RunningToolCallIds.Contains(ToolCallId);

		// A page reset is not a request to be answered. The tool outlives the page and
		// posts its own result, and the conversation takes one response per call.
		if (bToolStillRunning && bDrainingForPageReset)
		{
			return;
		}

		// The user asked to stop, so the answer is owed now rather than whenever a
		// cooperative tool gets round to noticing. Its late result is dropped instead of
		// becoming a second response to the same call.
		if (bToolStillRunning)
		{
			AbortedToolCallIds.Add(ToolCallId);
		}

		AddUserMessageToConversation(CreateToolResponseMessage(
			Record.ToolName, ToolCallId, Record.ConversationId.ToString(),
			MakeError(AbortReasonFor(Record.State, bDrainingForPageReset))));
	}

	void FWebApplication::ReportOutcome(FToolCallRecord Record)
	{
		// Backgrounded outcomes are still reported by OnToolCallSettled.
	}

	void FWebApplication::TrackToolResponses(const TArray<FMessage>& Messages)
	{
		for (const FMessage& Message : Messages)
		{
			for (const FMessageContent& Content : Message.MessageContent)
			{
				const FToolResponseContent* ToolResponse = Content.Content.TryGet<FToolResponseContent>();
				if (ToolResponse) ProcessedToolCallIds.Add(ToolResponse->ToolCallId);
			}
		}
	}

	bool FWebApplication::ProcessMessage(const FMessage& Message, const FString& ConversationId)
	{
		// In order to process a message, it must have an ID and not have been processed before.
		if (!Message.MessageId.IsSet() || ProcessedMessageIds.Contains(*Message.MessageId))
		{
			return false;
		}
		ProcessedMessageIds.Add(*Message.MessageId);

		// Extract tool calls from the message.
		TArray<FToolCallContent> ToolCalls;
		Algo::TransformIf(
			Message.MessageContent,
			ToolCalls,
			[](const auto& Item) {
				const FToolCallContent* ToolCall = Item.Content.template TryGet<FToolCallContent>();
				return ToolCall && ToolCall->ResponseRequired.Get(false);
			},
			[](const auto& Item) { return Item.Content.template Get<FToolCallContent>(); });

		ToolCallScheduler.EnqueueRound(
			FName(*Message.MessageId->Id), FName(*ConversationId), MoveTemp(ToolCalls));
		return true;
	}

	TFuture<TValueOrError<void, FString>> FWebApplication::ProcessToolCallContent(
		const FToolCallContent& ToolCall,
		const FString& ConversationId,
		UE::ToolsetRegistry::FToolCancellationToken CancellationToken)
	{
		UE::ToolsetRegistry::FToolsetRegistry& ToolsetRegistry = GetToolsetRegistry();
		const TOptional<FString> ToolCallId = ToolCall.ToolCallId;
		const FString Name = ToolCall.Name;
		// Tool call must have an ID if a response is required.
		if (!ToolCallId.IsSet())
		{
			FString ErrorMessage = FString::Printf(
				TEXT("Tool call '%s' with arguments '%s' requires a response but has no ID"),
				*Name, *ToolCall.ArgumentsRawJson);
			return MakeFulfilledPromise<TValueOrError<void, FString>>(
				MakeError(ErrorMessage)).GetFuture();
		}
		// A response has already been provided.
		if (ProcessedToolCallIds.Contains(ToolCallId.GetValue()))
		{
			return MakeFulfilledPromise<TValueOrError<void, FString>>(MakeValue()).GetFuture();
		}

		// Begin a staging scope before executing the tool. The backend captures the
		// pre-call state it needs; Complete() later attributes only the agent's delta.
		TUniquePtr<IToolCallScope> ToolScope;
		if (StagingBackend)
		{
			TValueOrError<TUniquePtr<IToolCallScope>, FString> ScopeResult =
				StagingBackend->BeginToolCall(Name, ToolCallId, ConversationId);
			if (ScopeResult.HasError())
			{
				return MakeFulfilledPromise<TValueOrError<void, FString>>(
					MakeError(ScopeResult.GetError())).GetFuture();
			}
			UE_LOGF(LogAIAssistant, Verbose, "Staging backend '%ls' ready for tool call '%ls'",
				*StagingBackend->GetBackendName().ToString(), *Name);
			ToolScope = ScopeResult.StealValue();
		}

		UE::ToolsetRegistry::FToolCallContext ToolCallContext;
		ToolCallContext.ToolCallId = *ToolCallId;
		ToolCallContext.CancellationToken = MoveTemp(CancellationToken);
		if (ToolScope)
		{
			ToolCallContext.CaptureBuffer = ToolScope->GetCaptureBuffer();
		}

		TFuture<TValueOrError<FString, FString>> ToolFuture;
		if (HostServices.ExecuteTool)
		{
			ToolFuture = HostServices.ExecuteTool(
				Name, ToolCall.ArgumentsRawJson, MoveTemp(ToolCallContext));
		}
		else
		{
			ToolFuture = ToolsetRegistry.ExecuteTool(
				Name, ToolCall.ArgumentsRawJson, MoveTemp(ToolCallContext));
		}

		return FBackgroundableToolCall::Run(
			MoveTemp(ToolFuture),
			bEnableToolCallBackgrounding,
			ToolCallBlockingWindowSeconds,
			[WeakThis = SharedThis(this).ToWeakPtr(), Name, ToolCallId, ConversationId]()
			{
				TSharedPtr<FWebApplication> This = WeakThis.Pin();
				if (!This)
				{
					return;
				}
				This->OnToolCallBackgrounded(Name, *ToolCallId, ConversationId);
			},
			[WeakThis = SharedThis(this).ToWeakPtr(), Name, ToolCallId, ConversationId,
			 Scope = MoveTemp(ToolScope)](
				const TValueOrError<FString, FString>& ToolResult, bool bWasBackgrounded) mutable
			{
				TSharedPtr<FWebApplication> This = WeakThis.Pin();
				if (!This)
				{
					return;
				}
				This->OnToolCallSettled(
					MoveTemp(Scope), Name, *ToolCallId, ConversationId, ToolResult,
					bWasBackgrounded);
			});
	}

	void FWebApplication::OnToolCallBackgrounded(
		const FString& ToolName, const FString& ToolCallId, const FString& ConversationId)
	{
		checkf(bEnableToolCallBackgrounding,
			TEXT("Tool call '%s' was backgrounded with backgrounding disabled"), *ToolName);

		// A stopped call was answered when the user asked, and the scheduler moved it out
		// of Running then. The conversation takes one response per call, so the window
		// expiring has no answer left to post.
		if (AbortedToolCallIds.Contains(ToolCallId))
		{
			UE_LOGF(LogAIAssistant, Verbose,
				"Stopped tool call '%ls' (id %ls) outlasted its blocking window; it was "
				"already answered, so it is not answered as backgrounded",
				*ToolName, *ToolCallId);
			ProcessedToolCallIds.Add(ToolCallId);
			return;
		}

		UE_LOGF(LogAIAssistant, Verbose,
			"Tool call '%ls' exceeded the %.2fs blocking window; backgrounding it",
			*ToolName, ToolCallBlockingWindowSeconds);
		// Answered, so it must not be dispatched again if the conversation is re-fetched
		// before the tool lands.
		ProcessedToolCallIds.Add(ToolCallId);
		// Told before the answer is posted, so the record reads as Backgrounded while this
		// answer is posted rather than as a call still inside its blocking window. It does
		// not stay that way: settling the window's own answer completes the record on the
		// way back out of here, so a later stop has nothing left to cancel.
		ToolCallScheduler.NotifyWindowExpired(FName(*ToolCallId));
		AddUserMessageToConversation(
			CreateBackgroundedToolResponseMessage(ToolName, ToolCallId, ConversationId))
			.Next([ToolName, ToolCallId](
				const TValueOrError<FConversationId, FString>& Delivery)
			{
				if (Delivery.HasError())
				{
					UE_LOGF(LogAIAssistant, Warning,
						"Tool call '%ls' (id %ls) could not be answered as backgrounded: %ls",
						*ToolName, *ToolCallId, *Delivery.GetError());
				}
			});
	}

	void FWebApplication::OnToolCallSettled(
		TUniquePtr<IToolCallScope> Scope,
		const FString& ToolName,
		const FString& ToolCallId,
		const FString& ConversationId,
		const TValueOrError<FString, FString>& ToolResult,
		bool bWasBackgrounded)
	{
		const bool bWasAborted = AbortedToolCallIds.Remove(ToolCallId) > 0;

		if (Scope)
		{
			// A cancelled call keeps what it already changed. Stopping the agent asks it to
			// stop working, not to undo its work; rejecting the pending changes is how that
			// is asked for, and it is the user's decision rather than this path's.
			const bool bKeepChanges = !ToolResult.HasError() || bWasAborted;
			if (!bKeepChanges)
			{
				Scope->Abort();
			}
			else
			{
				if (!ToolResult.HasError() && HostServices.PrepareSuccessfulToolCompletion)
				{
					HostServices.PrepareSuccessfulToolCompletion();
				}
				Scope->Complete();
			}
		}

		ProcessedToolCallIds.Add(ToolCallId);

		// Already answered as aborted when the user asked to stop. The conversation takes
		// one response per call, so this result has nowhere to go: posting it would put a
		// user message in the conversation after the stop, and the frontend answers a user
		// message by starting another generation - the stop would undo itself. The update
		// that message carries also clears the conversation's cancellation, which lets
		// Dispatch run that generation's tool calls instead of vetoing them. The log line is
		// where a late outcome can be read until there is somewhere to keep it.
		if (bWasAborted)
		{
			UE_LOGF(LogAIAssistant, Verbose,
				"Cancelled tool call '%ls' (id %ls) finished after it was answered; keeping "
				"its changes and dropping its result",
				*ToolName, *ToolCallId);
			if (bWasBackgrounded)
			{
				// Its blocking window settled the answer while it kept running, so the
				// dispatch continuation left the record alone to hold its slot. The tool is
				// what the slot was being held for, and it has finished.
				RunningToolCallIds.Remove(ToolCallId);
				ToolCallScheduler.NotifyToolSettled(
					FName(*ToolCallId), TValueOrError<FString, FString>(MakeValue(FString())));
			}
			return;
		}

		if (!bWasBackgrounded)
		{
			AddUserMessageToConversation(
				CreateToolResponseMessage(ToolName, ToolCallId, ConversationId, ToolResult));
			return;
		}

		checkf(bEnableToolCallBackgrounding,
			TEXT("Tool call '%s' settled as backgrounded with backgrounding disabled"),
			*ToolName);

		UE_LOGF(LogAIAssistant, Verbose,
			"Backgrounded tool call '%ls' (id %ls) finished; delivering its outcome to "
			"conversation '%ls'",
			*ToolName, *ToolCallId, *ConversationId);
		AddUserMessageToConversation(
			CreateBackgroundedToolOutcomeMessage(
				ToolName, ToolCallId, ConversationId, ToolResult))
			.Next([ToolName, ToolCallId](
				const TValueOrError<FConversationId, FString>& Delivery)
			{
				if (Delivery.HasError())
				{
					UE_LOGF(LogAIAssistant, Warning,
						"Backgrounded tool call '%ls' (id %ls) outcome could not be "
						"delivered: %ls",
						*ToolName, *ToolCallId, *Delivery.GetError());
					return;
				}
				UE_LOGF(LogAIAssistant, Verbose,
					"Backgrounded tool call '%ls' (id %ls) outcome delivered",
					*ToolName, *ToolCallId);
			});
	}

	void FWebApplication::OnPendingFileDecision(const FOnPendingFileDecisionOptions& Options)
	{
		if (StagingBackend)
		{
			StagingBackend->OnPendingFileDecision(Options);
		}
	}

	void FWebApplication::OnAssetOpen(const FString& AssetPath)
	{
		if (HostServices.RevealAsset)
		{
			HostServices.RevealAsset(AssetPath);
		}
	}

	void FWebApplication::OnStopGenerating(const FConversationId& ConversationId)
	{
		{
			UE::TUniqueLock StateLock(StateMutex);
			CancelledConversationIds.Add(ConversationId.Id);
		}
		UE_LOGF(
			LogAIAssistant, Display,
			"Stop generating requested for conversation: %ls",
			*ConversationId.Id);

		// Every call the conversation still has in flight, not just the ones that have yet
		// to start: a running tool is asked to stop through its own cancellation token.
		ToolCallScheduler.RequestCancelConversation(FName(*ConversationId.Id));
	}

	bool FWebApplication::IsConversationCancelled(const FString& ConversationId) const
	{
		UE::TUniqueLock StateLock(StateMutex);
		return CancelledConversationIds.Contains(ConversationId);
	}

	void FWebApplication::EnsureInitialized()
	{
		UE::TUniqueLock Lock(InitializationMutex);
		// It's not possible to use SharedThis() on construction as the shared pointer hasn't been
		// allocated at that point so we lazy initialize listeners here.

		// Subscribe to culture / language modifications.
		if (!CultureChangeDelegateHandle.IsValid())
		{
			auto& OnCultureChanged = FInternationalization::Get().OnCultureChanged();
			CultureChangeDelegateHandle = UE::ToolsetRegistry::FDelegateHandleRaii::Create(
				OnCultureChanged,
				OnCultureChanged.AddSP(SharedThis(this), &FWebApplication::OnCultureChanged));
		}

		// Subscribe to assistant profile updates.
		if (!UefnModeSubscription)
		{
			UefnModeSubscription = MakeUnique<FUefnModeSubscription>(
				[WeakThis = SharedThis(this).ToWeakPtr()](bool bIsUefnMode) -> void
				{
					auto This = WeakThis.Pin();
					if (This) This->TryUpdateAgentEnvironment(bIsUefnMode);
				});
		}

		// Subscribe to the host opening a different project. The descriptor is rebuilt rather
		// than patched, and forced, because the UEFN mode it is keyed on has not changed.
		if (!ProjectIdSubscription)
		{
			ProjectIdSubscription = MakeUnique<FProjectIdSubscription>(
				[WeakThis = SharedThis(this).ToWeakPtr()]() -> void
				{
					TSharedPtr<FWebApplication> This = WeakThis.Pin();
					if (!This)
					{
						return;
					}

					UE::TUniqueLock StateLock(This->StateMutex);
					UE_LOGF(
						LogAIAssistant, Log,
						"Host project changed to '%ls', reloading environment",
						*GetHostProjectId());
					This->TryUpdateAgentEnvironment(
						This->bRequestedAgentEnvironmentIsUefn, true);
				});
		}

		// Ask the host to create its staging backend from the dev options.
		if (!StagingBackend.IsValid() && HostServices.CreateStagingBackend)
		{
			StagingBackend = HostServices.CreateStagingBackend(DevOptionsRawJson);
			// The outermost backend receives the update sink; wrappers rewire
			// their inner backend's sink through their own merge.
			if (StagingBackend)
			{
				StagingBackend->SetOnUpdatePendingFileList(
					[WeakThis = SharedThis(this).ToWeakPtr()](FUpdatePendingFileListOptions Opts)
					{
						TSharedPtr<FWebApplication> This = WeakThis.Pin();
						if (This)
						{
							This->UpdatePendingFileList(MoveTemp(Opts));
						}
					});
			}
		}

		// Register for toolset changes.
		if (!OnToolsetRegisteredCallbackHandle.IsValid())
		{
			auto& Delegate = GetToolsetRegistry().OnToolsetRegistered();
			OnToolsetRegisteredCallbackHandle = UE::ToolsetRegistry::FDelegateHandleRaii::Create(
				Delegate,
				Delegate.AddLambda([WeakThis = SharedThis(this).ToWeakPtr()]()
				{
					auto This = WeakThis.Pin();
					if (!This) return;

					UE_LOGF(
						LogAIAssistant, Display,
						"New toolset detected, reloading environment");
					This->TryUpdateAgentEnvironment(
						This->bRequestedAgentEnvironmentIsUefn, true);
				}));
		}
	}

	void FWebApplication::RegisterForConversationUpdates()
	{
		if (OnConversationUpdateHandle.IsSet() && OnPendingFileDecisionHandle.IsSet() && (!HostServices.RevealAsset || OnAssetOpenHandle.IsSet()))
		{
			return;
		}

		(void)WithWebApi(
			[WeakThis = SharedThis(this).ToWeakPtr()](FWebApi& WebApi)
			{
				TSharedPtr<FWebApplication> This = WeakThis.Pin();
				if (!This)
				{
					return;
				}

				if (!This->OnConversationUpdateHandle.IsSet())
				{
					WebApi.RegisterOnConversationUpdate(
						[WeakThis](FConversationUpdateEvent Event) ->
							UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus
						{
							auto This = WeakThis.Pin();
							if (!This)
							{
								return
									UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Unregister;
							}

							This->OnConversationUpdated.Broadcast(*This, Event);

							switch (Event.UpdateType)
							{
							case EAIAssistantConversationUpdateType::Stopped:
							{
								This->OnStopGenerating(Event.ConversationId);
								break;
							}
							case EAIAssistantConversationUpdateType::MessagesUpdated:
							{
								This->OnConversationUpdate(Event.ConversationId).Next(
									[WeakThis](const auto& Result) {
										auto This = WeakThis.Pin();
										if (!This) return;
										// A "canceled" result means the frontend aborted the
										// request (e.g., AbortController to discard a stale
										// fetch). This is benign -- a subsequent
										// "messagesUpdated" event will trigger a fresh fetch.
										if (Result.HasError() && Result.GetError() ==
											UAIAssistantWebJavaScriptResultDelegate::CanceledError)
										{
											return;
										}
										(void)This->HandleErrorResult(
											TEXT("OnConversationUpdate"), Result);
									});
								break;
							}
							case EAIAssistantConversationUpdateType::Complete:
							case EAIAssistantConversationUpdateType::Started:
							{
								// These event types have no internal-side effects beyond the
								// OnConversationUpdated broadcast above.
								break;
							}
							case EAIAssistantConversationUpdateType::Unknown:
							{
								// Unknown types are expected when a newer frontend sends event
								// types this build doesn't know about. This is not an error.
								UE_LOGF(
									LogAIAssistant, Verbose,
									"Unknown conversation update type received");
								break;
							}
							}
							return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Continue;
						}).Next([WeakThis](auto HandleOrError) {
							auto This = WeakThis.Pin();
							if (!This) return;

							if (This->HandleErrorResult(
								TEXT("Error registering OnConversationUpdate"), HandleOrError))
							{
								return;
							}
							This->OnConversationUpdateHandle.Emplace(HandleOrError.GetValue());
						});
				}

				if (!This->OnPendingFileDecisionHandle.IsSet())
				{
					WebApi.RegisterOnPendingFileDecision(
						[WeakThis](FOnPendingFileDecisionOptions Options)
						{
							auto This = WeakThis.Pin();
							if (!This) return;

							This->OnPendingFileDecision(Options);
						}).Next([WeakThis](auto HandleOrError) {
							auto This = WeakThis.Pin();
							if (!This) return;

							if (This->HandleErrorResult(
								TEXT("Error registering OnPendingFileDecision"), HandleOrError))
							{
								return;
							}
							This->OnPendingFileDecisionHandle.Emplace(HandleOrError.GetValue());
						});
				}

				if (This->HostServices.RevealAsset && !This->OnAssetOpenHandle.IsSet())
				{
					WebApi.RegisterOnAssetOpen(
						[WeakThis](FString AssetPath)
						{
							auto This = WeakThis.Pin();
							if (!This) return;
							This->OnAssetOpen(AssetPath);
						}).Next([WeakThis](auto HandleOrError)
						{
							auto This = WeakThis.Pin();
							if (!This) return;
							// A frontend without this callback must keep the assistant usable.
							if (HandleOrError.HasError())
							{
								UE_LOGF(LogAIAssistant, Warning, "registerOnAssetOpen unavailable; opening assets from chat links is disabled: %ls", *HandleOrError.GetError());
								return;
							}
							This->OnAssetOpenHandle.Emplace(HandleOrError.GetValue());
						});
				}
			});
	}

	TSharedPtr<FWebApi> FWebApplication::EnsureWebApi()
	{
		UE::TUniqueLock StateLock(StateMutex);
		if (!MaybeWebApi) MaybeWebApi = CreateWebApi();
		return MaybeWebApi;
	}

	bool FWebApplication::WithWebApi(TFunction<void(FWebApi&)>&& UsingWebApi)
	{
		// Ensure the assistant application is loaded.
		if (!IsLoaded()) return false;

		UsingWebApi(*EnsureWebApi());
		return true;
	}

	void FWebApplication::WithWebApiWhenConversationReady(
		TFunction<void(FWebApi&)>&& UsingWebApi)
	{
		ConversationReadyExecutor->ExecuteWhenReady(
			[WeakThis = SharedThis(this).ToWeakPtr(),
			UsingWebApi = MoveTemp(UsingWebApi)](EExecuteWhenReadyResult Result) mutable -> void
			{
				if (Result == EExecuteWhenReadyResult::Cancel) return;
				auto This = WeakThis.Pin();
				if (This) (void)This->WithWebApi(MoveTemp(UsingWebApi));
			});
	}

	void FWebApplication::ResetConversationState()
	{
		if (MaybeWebApi.IsValid())
		{
			if (OnConversationUpdateHandle.IsSet())
			{
				MaybeWebApi->UnregisterOnConversationUpdate(*OnConversationUpdateHandle);
			}
			if (OnPendingFileDecisionHandle.IsSet())
			{
				MaybeWebApi->UnregisterOnPendingFileDecision(*OnPendingFileDecisionHandle);
			}
			if (OnAssetOpenHandle.IsSet())
			{
				MaybeWebApi->UnregisterOnAssetOpen(*OnAssetOpenHandle);
			}
		}
		OnConversationUpdateHandle.Reset();
		OnPendingFileDecisionHandle.Reset();
		OnAssetOpenHandle.Reset();
	}

	void FWebApplication::ResetPageState()
	{
		UE::TUniqueLock StateLock(StateMutex);
		// A call belongs to the page that asked for it, so none may outlive the reset
		// unanswered. Drained before anything else because answering runs back through this
		// object, which still needs its web API and processed-id sets.
		//
		// Only while a shared instance exists: a reset reached from a destructor cannot
		// answer, because that path takes SharedThis. The scheduler's own destructor logs
		// whatever is left in that case.
		if (DoesSharedInstanceExist())
		{
			const TGuardValue<bool> DrainGuard(bDrainingForPageReset, true);
			ToolCallScheduler.Drain();
		}
		ResetConversationState();
		AgentEnvironmentUpdateGeneration = 0;
		ProcessedMessageIds.Empty();
		ProcessedToolCallIds.Empty();
		CancelledConversationIds.Empty();
		MaybeWebApi.Reset();
		StagingBackend.Reset();
		bAgentEnvironmentIsUefn.Reset();
		ConversationReadyExecutor->Reset();
		bPageLoaded = false;
		bApplicationAvailable = false;
	}

	void FWebApplication::ResetState(const TOptional<ELoadState>&& NewLoadState)
	{
		UE::TUniqueLock StateLock(StateMutex);
		ResetPageState();
		OnToolsetRegisteredCallbackHandle.Reset();
		if (NewLoadState.IsSet()) LoadState = NewLoadState.GetValue();
	}

	bool FWebApplication::IsLoaded() const
	{
		if (IsEngineExitRequested())
		{
			return false;
		}

		// Ensure the assistant application is loaded.
		return bApplicationAvailable && bPageLoaded &&
			GetLoadState() != ELoadState::Error;
	}

	TFunction<TSharedPtr<FWebApi>()> FWebApplication::CreateWebApiFactory(
		IWebJavaScriptExecutor& JavaScriptExecutor,
		IWebJavaScriptDelegateBinder& JavaScriptDelegateBinder,
		FSimpleMulticastDelegate& UnbindDelegate)
	{
		return [&JavaScriptExecutor, &JavaScriptDelegateBinder, 
				&UnbindDelegate]() -> TSharedPtr<FWebApi>
			{
				return MakeShared<FWebApi>(
					JavaScriptExecutor, JavaScriptDelegateBinder, UnbindDelegate);
			};
	}

	TUniquePtr<FAgentEnvironment> FWebApplication::GetAgentEnvironment(bool bUseUefnMode)
	{
		auto AgentEnvironment = MakeUnique<FAgentEnvironment>();
		auto& Descriptor = AgentEnvironment->Descriptor;
		Descriptor.EnvironmentName = HostServices.AgentEnvironmentName;
		if (Descriptor.EnvironmentName.IsEmpty())
		{
			Descriptor.EnvironmentName = bUseUefnMode ? TEXT("UEFN") : TEXT("UE");
		}
		Descriptor.EnvironmentVersion = FEngineVersion::Current().ToString();
		Descriptor.DevOptionsRawJson = DevOptionsRawJson.IsEmpty() ? TEXT("{}") : DevOptionsRawJson;
		Descriptor.ProjectId = GetHostProjectId();
		Descriptor.UserPreferences.ToolAccessMode = HostServices.GetDefaultToolAccessPreference ? HostServices.GetDefaultToolAccessPreference() : EAIAssistantToolAccessPreference::None;
		// Logged because without it, "a tool ran without asking" leaves nothing in the log
		// to say what mode the assistant was handed to begin with.
		UE_LOGF(
			LogAIAssistant, Log, "Sending tool access mode from host settings: %ls",
			*LexToString(Descriptor.UserPreferences.ToolAccessMode));
		auto& Schema = AgentEnvironment->Schema.Emplace();
		Schema.ToolsetsRawJson = UE::ToolsetRegistry::ToJsonArrayString(
			GetToolsetRegistry().GetToolsetJsonSchemas());
		return AgentEnvironment;
	}

	bool FWebApplication::DispatchAssetsDropped(TArrayView<const FAssistantAssetRef> Assets)
	{
		FDragAndDropPayload Payload;
		Payload.Assets.Append(Assets);
		return WithWebApi([Payload = MoveTemp(Payload)](FWebApi& WebApi) { WebApi.ConsumeDragAndDropPayload(Payload); });
	}

} // namespace UE::AIAssistant
