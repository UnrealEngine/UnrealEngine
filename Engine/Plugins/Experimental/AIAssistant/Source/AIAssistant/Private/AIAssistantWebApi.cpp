// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantWebApi.h"

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Misc/AssertionMacros.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"

#define UE_AIASSISTANT_WEB_API_PARENT_OBJECT_NAME TEXT("window")
#define UE_AIASSISTANT_WEB_API_CHILD_OBJECT_NAME TEXT("eda")

namespace UE::AIAssistant
{
	UE_ENUM_METADATA_DEFINE(EMessageRole, UE_AI_ASSISTANT_MESSAGE_ROLE_ENUM);
	UE_ENUM_METADATA_DEFINE(EMessageContentType, UE_AI_ASSISTANT_MESSAGE_CONTENT_TYPE_ENUM);
	UE_ENUM_METADATA_DEFINE(EPendingFileStatus, UE_AI_ASSISTANT_PENDING_FILE_STATUS_ENUM);

	const FString FWebApi::WebApiObjectName =
		UE_AIASSISTANT_WEB_API_PARENT_OBJECT_NAME TEXT(".")
		UE_AIASSISTANT_WEB_API_CHILD_OBJECT_NAME;
	const FString FWebApi::WebApiAvailableFunction = FString::Format(
		TEXT("(() => { return {value: Object.hasOwn({0}, '{1}')}; })"),
		{
			UE_AIASSISTANT_WEB_API_PARENT_OBJECT_NAME,
			UE_AIASSISTANT_WEB_API_CHILD_OBJECT_NAME
		});

	const FString FWebApi::FunctionCallFormatTemplate = TEXT(R"js(
try {
  Promise.resolve({Function}({Arguments})).then(
    (result) => {
      {NotifyHandlerOfResult}
    },
    (error) => {
      {NotifyHandlerOfError}
    });
} catch (error) {
  {NotifyHandlerOfError}
}
)js");

	const FString FWebApi::FunctionCallbackFormatTemplate = TEXT(R"js(
(result) => {
  {NotifyHandlerOfResult}
}
)js");

	const FString FWebApi::ConvertErrorToString =
		TEXT(R"js(error instanceof Error ? error.toString() : error)js");

	FWebApi::FWebApi(
		IWebJavaScriptExecutor& JavaScriptExecutor,
		IWebJavaScriptDelegateBinder& JavaScriptDelegateBinder,
		FSimpleMulticastDelegate& UnbindDelegate) :
		WebJavaScriptExecutor(JavaScriptExecutor),
		WebJavaScriptDelegateBinder(JavaScriptDelegateBinder),
		WebJavaScriptResultDelegate(NewObject<UAIAssistantWebJavaScriptResultDelegate>())
	{
		WebJavaScriptResultDelegate->Bind(*this, UnbindDelegate);
	}

	FWebApi::~FWebApi()
	{
		// Unfortunately on shutdown the delegate can be garbage collected even though a strong
		// reference to it is held.
		if (WebJavaScriptResultDelegate.IsValid())
		{
			WebJavaScriptResultDelegate->Unbind();
		}
	}

	TFuture<TValueOrError<FWebApiBoolResult, FString>> FWebApi::IsAvailable()
	{
		return ExecutionFunctionParseJson<FWebApiBoolResult>(nullptr, *WebApiAvailableFunction);
	}

	void FWebApi::AddMessageToConversation(const FAddMessageToConversationOptions& Options)
	{
		(void)ExecuteFunctionWithJsonArgument(
			*WebApiObjectName, TEXT("addMessageToConversation"), Options);
	}

	TFuture<TValueOrError<void, FString>> FWebApi::CreateConversation()
	{
		return ExecutionFunctionParseJson<void>(*WebApiObjectName, TEXT("createConversation"));
	}

	TFuture<TValueOrError<FConversation, FString>> FWebApi::GetConversation(
		const TOptional<FConversationId>& ConversationId)
	{
		if (ConversationId.IsSet())
		{
			return ExecutionFunctionParseJson<FConversation>(
				*WebApiObjectName, TEXT("getConversation"), *ConversationId);
		}
		else
		{
			return ExecutionFunctionParseJson<FConversation>(
				*WebApiObjectName, TEXT("getConversation"), nullptr);
		}
	}

	TFuture<TValueOrError<FAgentEnvironmentHandle, FString>> FWebApi::AddAgentEnvironment(
		const FAgentEnvironment& AgentEnvironment)
	{
		return ExecutionFunctionParseJson<FAgentEnvironmentHandle>(
			*WebApiObjectName, TEXT("addAgentEnvironment"), AgentEnvironment);
	}

	void FWebApi::SetAgentEnvironment(const FAgentEnvironmentId& AgentEnvironmentId)
	{
		(void)ExecuteFunctionWithJsonArgument(
			*WebApiObjectName, TEXT("setAgentEnvironment"), AgentEnvironmentId);
	}

	void FWebApi::UpdateGlobalLocale(const FString& LocaleString)
	{
		(void)ExecuteFunction(
			*WebApiObjectName, TEXT("updateGlobalLocale"),
			*FString::Printf(TEXT("\"%s\""), *LocaleString));
	}

	TFuture<TValueOrError<FWebApi::FConversationUpdateHandle, FString>>
		FWebApi::RegisterOnConversationUpdate(
		FOnConversationUpdateCallback OnConversationUpdate)
	{
		using FResult = UAIAssistantWebJavaScriptResultDelegate::FResult;
		FString HandlerId = RegisterCallback(
			[OnConversationUpdate = MoveTemp(OnConversationUpdate)](FResult Result) {
				FConversationId Id;
				if (Result.bJsonIsError || !Id.FromJson(Result.Json))
				{
					UE_LOG(
						LogAIAssistant, Error, TEXT("Javascript Error running callback: %s"),
						*Result.Json);
					return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Unregister;
				}
				return OnConversationUpdate(Id);
			});

		TFuture<FResult> Future = ExecuteFunction(
			*WebApiObjectName, TEXT("registerOnConversationUpdate"),
			*FormatFunctionCallback(HandlerId));

		return Future.Next(
			[HandlerId](const FResult& Result) -> TValueOrError<FConversationUpdateHandle, FString>
			{
				if (Result.bJsonIsError)
				{
					return MakeError(Result.Json);
				}
				return MakeValue(FConversationUpdateHandle
					{
						HandlerId,
						Result.Json
					});
			});
	}

	void FWebApi::UnregisterOnConversationUpdate(const FConversationUpdateHandle& Handle)
	{
		auto& [HandlerId, CallbackHandle] = Handle;
		// Unfortunately on shutdown the delegate can be garbage collected even though a strong
		// reference to it is held.
		if (!WebJavaScriptResultDelegate.IsValid())
		{
			return;
		}
		(void)ExecuteFunction(
			*WebApiObjectName, TEXT("unregisterOnConversationUpdate"),
			*FString::Printf(TEXT("%s"), *CallbackHandle));
		WebJavaScriptResultDelegate->UnregisterResultHandler(HandlerId);
	}

	void FWebApi::UpdatePendingFileList(const FUpdatePendingFileListOptions& Options)
	{
		(void)ExecuteFunctionWithJsonArgument(
			*WebApiObjectName, TEXT("updatePendingFileList"), Options);
	}

	TFuture<TValueOrError<FWebApi::FPendingFileDecisionHandle, FString>>
		FWebApi::RegisterOnPendingFileDecision(
		FOnPendingFileDecisionCallback OnPendingFileDecision)
	{
		using FResult = UAIAssistantWebJavaScriptResultDelegate::FResult;
		FString HandlerId = RegisterCallback(
			[OnPendingFileDecision = MoveTemp(OnPendingFileDecision)](FResult Result) {
				FOnPendingFileDecisionOptions Options;
				if (Result.bJsonIsError || !Options.FromJson(Result.Json))
				{
					UE_LOG(
						LogAIAssistant, Error, TEXT("Javascript Error running callback: %s"),
						*Result.Json);
					return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Unregister;
				}
				OnPendingFileDecision(Options);
				return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Continue;
			});

		TFuture<FResult> Future = ExecuteFunction(
			*WebApiObjectName, TEXT("registerOnPendingFileDecision"),
			*FormatFunctionCallback(HandlerId));

		return Future.Next(
			[HandlerId](const FResult& Result) -> TValueOrError<FPendingFileDecisionHandle, FString>
			{
				if (Result.bJsonIsError)
				{
					return MakeError(Result.Json);
				}
				return MakeValue(FPendingFileDecisionHandle
					{
						HandlerId,
						Result.Json
					});
			});
	}

	void FWebApi::UnregisterOnPendingFileDecision(const FPendingFileDecisionHandle& Handle)
	{
		auto& [HandlerId, CallbackHandle] = Handle;
		if (!WebJavaScriptResultDelegate.IsValid())
		{
			return;
		}
		(void)ExecuteFunction(
			*WebApiObjectName, TEXT("unregisterOnPendingFileDecision"),
			*FString::Printf(TEXT("%s"), *CallbackHandle));
		WebJavaScriptResultDelegate->UnregisterResultHandler(HandlerId);
	}

	FString FWebApi::FormatFunctionCall(
		const TCHAR* InstanceName, const TCHAR* FunctionName, const TCHAR* Arguments,
		const FString& HandlerId) const
	{
		check(FunctionName);
		check(Arguments);
		auto Handlers = FormatResultAndErrorHandlers(HandlerId);
		FString Function =
			InstanceName && *InstanceName != '\0'
			? FString(InstanceName) + TEXT(".") + FunctionName
			: FunctionName;
		return FString::Format(
			*FunctionCallFormatTemplate,
			{
				{ TEXT("Function"), Function },
				{ TEXT("Arguments"), Arguments },
				{ TEXT("NotifyHandlerOfResult"), Handlers.Key },
				{ TEXT("NotifyHandlerOfError"), Handlers.Value },
			});
	}

	FString FWebApi::FormatFunctionCallback(const FString& HandlerId) const
	{
		auto Handlers = FormatResultAndErrorHandlers(HandlerId);
		return FString::Format(
			*FunctionCallbackFormatTemplate,
			FStringFormatNamedArguments {
				{ TEXT("NotifyHandlerOfResult"), Handlers.Key }
			});
	}

	TPair<FString, FString> FWebApi::FormatResultAndErrorHandlers(const FString& HandlerId) const
	{
		if (!HandlerId.IsEmpty())
		{
			FString HandlerFormat =
				WebJavaScriptResultDelegate->FormatJavaScriptHandler(HandlerId);
			return TPair<FString, FString>(
				FString::Format(*HandlerFormat, { TEXT("result"), TEXT("false") }),
				FString::Format(*HandlerFormat, { *ConvertErrorToString, TEXT("true") }));
		}
		return TPair<FString, FString>();
	}

	TFuture<UAIAssistantWebJavaScriptResultDelegate::FResult> FWebApi::ExecuteFunction(
		const TCHAR* InstanceName, const TCHAR* FunctionName, const TCHAR* Arguments)
	{
		auto HandlerIdAndFuture = WebJavaScriptResultDelegate->RegisterResultHandlerForFuture();
		ExecuteAsyncFunction(InstanceName, FunctionName, Arguments, *HandlerIdAndFuture.Key);
		return MoveTemp(HandlerIdAndFuture.Value);
	}

	FString FWebApi::RegisterCallback(
		TFunction<UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus(
			UAIAssistantWebJavaScriptResultDelegate::FResult)> Callback)
	{
		return WebJavaScriptResultDelegate->RegisterResultHandlerForCallback(Callback);
	}

	void FWebApi::ExecuteAsyncFunction(
		const TCHAR* InstanceName, const TCHAR* FunctionName, const TCHAR* Arguments,
		const TCHAR* HandlerId)
	{
		WebJavaScriptExecutor.ExecuteJavaScript(
			FormatFunctionCall(InstanceName, FunctionName, Arguments, HandlerId));
	}

	void FWebApi::BindUObject(const FString& Name, UObject* Object, bool bIsPermanent)
	{
		WebJavaScriptDelegateBinder.BindUObject(Name, Object, bIsPermanent);
	}

	void FWebApi::UnbindUObject(const FString& Name, UObject* Object, bool bIsPermanent)
	{
		WebJavaScriptDelegateBinder.UnbindUObject(Name, Object, bIsPermanent);
		WebJavaScriptResultDelegate.Reset();
	}

}  // namespace UE::AIAssistant
