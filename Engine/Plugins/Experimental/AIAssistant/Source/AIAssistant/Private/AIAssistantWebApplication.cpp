// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebApplication.h"

#include "Async/UniqueLock.h"
#include "Internationalization/Culture.h"
#include "Editor.h"
#include "Misc/EngineVersion.h"

#include "AIAssistantConfig.h"
#include "AIAssistantRunSequential.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantTextMessage.h"
#include "AIAssistantToolResponse.h"

#include "ToolsetRegistrySubsystem.h"

namespace UE::AIAssistant
{
	static const TCHAR* WebApplicationShutDownMessage = TEXT("WebApplication Shut Down");

	FWebApplication::FWebApplication(
		TFunction<TSharedPtr<FWebApi>()>&& WebApiFactory,
		const FString& InDevOptionsRawJson) :
		ConversationReadyExecutor(
			[this]() -> FExecuteWhenReady::EExecuteWhenReadyState
			{
				// Extend the conversation ready executor to query the current URL and block
				// execution if an error has occurred.
				return LoadState == ELoadState::Error
					? FExecuteWhenReady::EExecuteWhenReadyState::Reject
					: IsLoaded()
						? FExecuteWhenReady::EExecuteWhenReadyState::Execute
						: FExecuteWhenReady::EExecuteWhenReadyState::Wait;
			}),
		CreateWebApi(MoveTemp(WebApiFactory)),
		DevOptionsRawJson(InDevOptionsRawJson)
	{
	}

	void FWebApplication::CreateConversation()
	{
		(void)WithWebApi(
			[this](FWebApi& WebApi) -> void
			{
				if (!ConversationReadyExecutor.SetCreatingConversation(true))
				{
					WebApi.CreateConversation().Next(
						[WeakThis = SharedThis(this).ToWeakPtr()](
							const TValueOrError<void, FString>& Result) -> void
						{
							auto This = WeakThis.Pin();
							if (This)
							{
								This->ConversationReadyExecutor.SetCreatingConversation(false);
								(void)This->HandleErrorResult(TEXT("CreateConversation"), Result);
							}
						});
				}
			});
	}

	void FWebApplication::AddUserMessageToConversation(
		FAddMessageToConversationOptions&& Options)
	{
		WithWebApiWhenConversationReady(
			[WeakThis = SharedThis(this).ToWeakPtr(),
			 Options = MoveTemp(Options)](FWebApi& WebApi) -> void
			{
				auto This = WeakThis.Pin();
				if (This) WebApi.AddMessageToConversation(Options);
			});
	}

	void FWebApplication::OnBeforeNavigation(
		const FString& Url, const FWebNavigationRequest& Request)
	{
		(void)Url;
		(void)Request;
		bApplicationAvailable = false;
		bPageLoaded = false;
	}

	void FWebApplication::OnPageLoadComplete()
	{
		EnsureInitialized();
		bPageLoaded = true;

		EnsureWebApi()->IsAvailable().Next(
			[WeakThis = SharedThis(this).ToWeakPtr()](const auto& IsAvailable) mutable
			{
				auto This = WeakThis.Pin();
				if (!This) return;

				// If the assistant isn't loaded, reset the application's state.
				if (This->HandleErrorResult(TEXT("IsAvailable"), IsAvailable))
				{
					return;
				}
				if (!(IsAvailable.HasValue() && IsAvailable.GetValue()))
				{
					This->ResetState();
					return;
				}

				UE::TUniqueLock StateLock(This->StateMutex);
				This->bApplicationAvailable = true;

				// Configure the assistant and execute any pending operations.
				This->OnCultureChanged();
				This->TryUpdateAgentEnvironment(This->bRequestedAgentEnvironmentIsUefn);
				This->ConversationReadyExecutor.UpdateExecuteWhenReady();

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
				WebApi.UpdateGlobalLocale(
					FInternationalization::Get().GetCurrentLanguage()->GetName());
			});
	}

	void FWebApplication::TryUpdateAgentEnvironment(bool bUseUefnMode, bool bForce)
	{
		bRequestedAgentEnvironmentIsUefn = bUseUefnMode;
		// If the mode hasn't changed and the agent environment has been configured, do nothing.
		bool bUefnModeChanged =
			!bAgentEnvironmentIsUefn.IsSet() ||
			bAgentEnvironmentIsUefn.GetValue() != bRequestedAgentEnvironmentIsUefn;
		if (!bForce && !bUefnModeChanged && ConversationReadyExecutor.IsAgentEnvironmentConfigured()) return;

		(void)WithWebApi(
			[this, bUseUefnMode](FWebApi& WebApi) -> void
			{
				// Configure the agent's environment.
				WebApi.AddAgentEnvironment(*GetAgentEnvironment(bUseUefnMode)).Next(
					[WeakThis = SharedThis(this).ToWeakPtr(), bUseUefnMode](
						const auto& Result) mutable -> void
					{
						auto This = WeakThis.Pin();
						if (!This) return;

						if (This->HandleErrorResult(TEXT("UpdateAgentEnvironment"), Result))
						{
							return;
						}
						const auto& EnvironmentId = Result.GetValue().Id;
						if (!This->WithWebApi(
							[&This, bUseUefnMode, &EnvironmentId](FWebApi& WebApi)
							{
								WebApi.SetAgentEnvironment(EnvironmentId);
								This->bAgentEnvironmentIsUefn.Emplace(bUseUefnMode);
								This->ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();
								This->LoadState = ELoadState::Complete;
							}))
						{
							This->ResetState(ELoadState::Error);
						}
					});
			});
	}

	UE::ToolsetRegistry::FToolsetRegistry& FWebApplication::GetToolsetRegistry()
	{
		check(GEditor);
		UToolsetRegistrySubsystem* ToolsetRegistrySubsystem =
			GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>();
		check(ToolsetRegistrySubsystem);
		return ToolsetRegistrySubsystem->ToolsetRegistry;
	}

	TFuture<TValueOrError<void, FString>> FWebApplication::OnConversationUpdate(
		const FConversationId& ConversationId)
	{
		auto Promise = MakeShared<TPromise<TValueOrError<void, FString>>>();
		if (!WithWebApi(
			[this, ConversationId, Promise](FWebApi& WebApi) -> void
			{
				WebApi.GetConversation(ConversationId).Next(
					[WeakThis = SharedThis(this).ToWeakPtr(), Promise](const auto& Result) -> void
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
						// Process each message in the conversation.
						const auto& Conversation = Result.GetValue();
						for (const FMessage& Message : Conversation.Messages)
						{
							This->ProcessMessage(Message);
						}
						Promise->SetValue(MakeValue());
					});
			}))
		{
			// If the web API is not available, return a failed future.
			Promise->SetValue(MakeError(WebApplicationShutDownMessage));
		}
		return Promise->GetFuture();
	}

	void FWebApplication::ProcessMessage(const FMessage& Message)
	{
		// In order to process a message, it must have an ID and not have been processed before.
		if (!Message.MessageId.IsSet() || ProcessedMessageIds.Contains(*Message.MessageId))
		{
			return;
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

		// Process each tool call sequentially.
		RunSequential(
			MoveTemp(ToolCalls),
			[WeakThis = SharedThis(this).ToWeakPtr()](const FToolCallContent& ToolCall)
				-> TFuture<TValueOrError<void, FString>>
			{
				auto This = WeakThis.Pin();
				return This
					? This->ProcessToolCallContent(ToolCall)
					:  MakeFulfilledPromise<TValueOrError<void, FString>>(
						MakeError(WebApplicationShutDownMessage)).GetFuture();
			}).Next([Message](const TValueOrError<void, FString>& FinalResult)
				{
					if (FinalResult.HasError())
					{
						UE_LOG(
							LogAIAssistant, Error,
							TEXT("Error processing tool call for message %s: %s"),
							*Message.MessageId.Get(FMessageId()).Id,
							*FinalResult.GetError());
					}
				});
	}

	TFuture<TValueOrError<void, FString>> FWebApplication::ProcessToolCallContent(
		const FToolCallContent& ToolCall)
	{
		UE::ToolsetRegistry::FToolsetRegistry& ToolsetRegistry = GetToolsetRegistry();
		auto ToolCallId = ToolCall.ToolCallId;
		auto Name = ToolCall.Name;
		// Tool call must have an ID if a response is required.
		if (!ToolCallId.IsSet())
		{
			FString ErrorMessage = FString::Printf(
				TEXT("Tool call '%s' with arguments '%s' requires a response but has no ID"),
				*Name, *ToolCall.ArgumentsRawJson);
			return MakeFulfilledPromise<TValueOrError<void, FString>>(
				MakeError(ErrorMessage)).GetFuture();
		}
		// Execute the tool and add the response to the conversation when the tool call completes.
		return ToolsetRegistry.ExecuteTool(Name, ToolCall.ArgumentsRawJson).Next(
			[WeakThis = SharedThis(this).ToWeakPtr(), Name, ToolCallId](
				const TValueOrError<FString, FString>& ToolResult) -> TValueOrError<void, FString>
			{
				auto This = WeakThis.Pin();
				if (!This) return MakeError(WebApplicationShutDownMessage);

				This->AddUserMessageToConversation(
					CreateToolResponseMessage(Name, *ToolCallId, ToolResult));
				if (ToolResult.HasError()) return MakeError(ToolResult.GetError());
				return MakeValue();
			});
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

		// Subscribe to editor mode updates.
		if (!UefnModeSubscription.IsSet())
		{
			UefnModeSubscription.Emplace(
				[WeakThis = SharedThis(this).ToWeakPtr()](bool bIsUefnMode) -> void
				{
					auto This = WeakThis.Pin();
					if (This) This->TryUpdateAgentEnvironment(bIsUefnMode);
				});
		}

		// Register for toolset changes.
		auto& Delegate = GetToolsetRegistry().OnToolsetRegistered();
		OnToolsetRegisteredCallbackHandle = UE::ToolsetRegistry::FDelegateHandleRaii::Create(
				Delegate,
				Delegate.AddLambda([WeakThis = SharedThis(this).ToWeakPtr()]()
				{
					auto This = WeakThis.Pin();
					if (!This) return;

					UE_LOG(
						LogAIAssistant, Display,
						TEXT("New toolset detected, reloading environment"));
					This->TryUpdateAgentEnvironment(
						This->bRequestedAgentEnvironmentIsUefn, true);
				}));
	}

	void FWebApplication::RegisterForConversationUpdates()
	{
		if (OnConversationUpdateHandle.IsSet())
		{
			return;
		}

		(void)WithWebApi(
			[WeakThis = SharedThis(this).ToWeakPtr()](FWebApi& WebApi)
			{
				auto This = WeakThis.Pin();
				if (!This) return;

				WebApi.RegisterOnConversationUpdate(
					[WeakThis](FConversationId Id) ->
						UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus
					{
						auto This = WeakThis.Pin();
						if (!This)
						{
							return
								UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Unregister;
						}

						This->OnConversationUpdate(Id).Next(
							[WeakThis](const auto& Result) {
								auto This = WeakThis.Pin();
								return This && !This->HandleErrorResult(
									TEXT("OnConversationUpdate"), Result);
							});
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
		ConversationReadyExecutor.ExecuteWhenReady(
			[WeakThis = SharedThis(this).ToWeakPtr(),
			UsingWebApi = MoveTemp(UsingWebApi)]() mutable -> void
			{
				auto This = WeakThis.Pin();
				if (This) (void)This->WithWebApi(MoveTemp(UsingWebApi));
			});
	}

	void FWebApplication::ResetConversationState()
	{
		if (MaybeWebApi.IsValid() && OnConversationUpdateHandle.IsSet())
		{
			MaybeWebApi->UnregisterOnConversationUpdate(*OnConversationUpdateHandle);
		}
		OnConversationUpdateHandle.Reset();
	}

	void FWebApplication::ResetState(const TOptional<ELoadState>&& NewLoadState)
	{
		UE::TUniqueLock StateLock(StateMutex);
		ResetConversationState();
		OnToolsetRegisteredCallbackHandle.Reset();
		ProcessedMessageIds.Empty();
		MaybeWebApi.Reset();
		bAgentEnvironmentIsUefn.Reset();
		ConversationReadyExecutor.Reset();
		bPageLoaded = false;
		bApplicationAvailable = false;
		if (NewLoadState.IsSet()) LoadState = NewLoadState.GetValue();
	}

	bool FWebApplication::IsLoaded() const
	{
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
		Descriptor.EnvironmentName = bUseUefnMode ? TEXT("UEFN") : TEXT("UE");
		Descriptor.EnvironmentVersion = FEngineVersion::Current().ToString();
		Descriptor.DevOptionsRawJson = DevOptionsRawJson.IsEmpty() ? TEXT("{}") : DevOptionsRawJson;

		auto& Schema = AgentEnvironment->Schema.Emplace();
		Schema.ToolsetsRawJson = GetToolsetRegistry().GetToolsetJsonSchemas();
		return AgentEnvironment;
	}
}
