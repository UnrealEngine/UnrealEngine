// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Regex.h"
#include "Misc/AutomationTest.h"
#include "Templates/Tuple.h"

#include "AIAssistantFakeWebApi.h"
#include "AIAssistantFakeWebJavaScriptExecutor.h"
#include "AIAssistantFakeWebJavaScriptDelegateBinder.h"
#include "AIAssistantTestFlags.h"
#include "AIAssistantWebApi.h"
#include "AIAssistantWebJavaScriptResultDelegateAccessor.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

namespace UE::AIAssistant
{
	struct FFakeWebApiContainer
	{
		FFakeWebApiContainer() : WebApi(WebJavaScriptExecutor, WebJavaScriptDelegateBinder) {}

		FFakeWebJavaScriptExecutor WebJavaScriptExecutor;
		FFakeWebJavaScriptDelegateBinder WebJavaScriptDelegateBinder;
		FFakeWebApi WebApi;

		FFakeWebApi& operator*() { return WebApi; }
		FFakeWebApi* operator->() { return &WebApi; }
	};

	class FWebApiAccessor
	{
	public:
		static FString FormatFunctionCall(
			FWebApi& WebApi, const TCHAR* InstanceName,
			const TCHAR* FunctionName, const TCHAR* Arguments = TEXT(""),
			const FString& HandlerId = FString())
		{
			return WebApi.FormatFunctionCall(InstanceName, FunctionName, Arguments, HandlerId);
		}

		static FString FormatFunctionCallback(
			FWebApi& WebApi, const FString& HandlerId) {
			return WebApi.FormatFunctionCallback(HandlerId);
		}

		static TPair<FString, FString> FormatResultAndErrorHandlers(
			FWebApi& WebApi, const FString& HandlerId)
		{
			return WebApi.FormatResultAndErrorHandlers(HandlerId);
		}

		static UAIAssistantWebJavaScriptResultDelegate& GetJavaScriptResultDelegate(
			FWebApi& WebApi)
		{
			return *WebApi.WebJavaScriptResultDelegate;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestFormatFunctionCallGlobalNoArgs,
	"AI.Assistant.WebApi.FormatFunctionCallGlobalNoArgs",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestFormatFunctionCallGlobalNoArgs::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	return TestEqual(
		TEXT("FormatFunctionCallGlobalNoArgs"),
		FWebApiAccessor::FormatFunctionCall(*WebApi, nullptr, TEXT("test"), TEXT("")),
		TEXT(R"js(
try {
  Promise.resolve(test()).then(
    (result) => {
      
    },
    (error) => {
      
    });
} catch (error) {
  
}
)js"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestFormatFunctionCallNoArgs,
	"AI.Assistant.WebApi.FormatFunctionCallNoArgs",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestFormatFunctionCallNoArgs::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	return TestEqual(
		TEXT("FormatFunctionCallNoArgs"),
		FWebApiAccessor::FormatFunctionCall(*WebApi, TEXT("window.eda"), TEXT("test"), TEXT("")),
		TEXT(R"js(
try {
  Promise.resolve(window.eda.test()).then(
    (result) => {
      
    },
    (error) => {
      
    });
} catch (error) {
  
}
)js"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestFormatFunctionCallWithArgs,
	"AI.Assistant.WebApi.FormatFunctionCallWithArgs",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestFormatFunctionCallWithArgs::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	return TestEqual(
		TEXT("FormatFunctionCallWithArgs"),
		FWebApiAccessor::FormatFunctionCall(
			*WebApi, TEXT("window.eda"), TEXT("test"), TEXT("{foo: 'bar'}")),
		TEXT(R"js(
try {
  Promise.resolve(window.eda.test({foo: 'bar'})).then(
    (result) => {
      
    },
    (error) => {
      
    });
} catch (error) {
  
}
)js"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestFormatResultAndErrorHandlers,
	"AI.Assistant.WebApi.FormatResultAndErrorHandlers",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestFormatResultAndErrorHandlers::RunTest(
	const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	const FString FakeHandlerId = TEXT("foobar");
	const auto Handlers = FWebApiAccessor::FormatResultAndErrorHandlers(*WebApi, FakeHandlerId);
	const auto& JavaScriptResultDelegate = FWebApiAccessor::GetJavaScriptResultDelegate(*WebApi);
	(void)TestEqual(
		TEXT("ResultHandler"),
		Handlers.Key,
		FString::Format(
			*JavaScriptResultDelegate.FormatJavaScriptHandler(FakeHandlerId),
			{ TEXT("result"), TEXT("false") }));
	(void)TestEqual(
		TEXT("ErrorHandler"),
		Handlers.Value,
		FString::Format(
			*JavaScriptResultDelegate.FormatJavaScriptHandler(FakeHandlerId),
			{ TEXT("error"), TEXT("true") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestFormatFunctionCallWithResultHandler,
	"AI.Assistant.WebApi.FormatFunctionCallWithResultHandler",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestFormatFunctionCallWithResultHandler::RunTest(
	const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	const FString FakeHandlerId = TEXT("foobar");
	const auto Handlers = FWebApiAccessor::FormatResultAndErrorHandlers(*WebApi, FakeHandlerId);
	return TestEqual(
		TEXT("FormatFunctionCallWithResultHandler"),
		FWebApiAccessor::FormatFunctionCall(
			*WebApi, TEXT("window.eda"), TEXT("test"), TEXT(""), FakeHandlerId),
		FString::Format(
			TEXT(R"js(
try {
  Promise.resolve(window.eda.test()).then(
    (result) => {
      {HandleResult}
    },
    (error) => {
      {HandleError}
    });
} catch (error) {
  {HandleError}
}
)js"),
			{
				{ TEXT("HandleResult"), *Handlers.Key },
				{ TEXT("HandleError"), *Handlers.Value },
			}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestFormatFunctionCallback,
	"AI.Assistant.WebApi.FormatFunctionCallback",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestFormatFunctionCallback::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	return TestEqual(
		TEXT("FormatFunctionCallback"),
		FWebApiAccessor::FormatFunctionCallback(*WebApi, TEXT("")),
		TEXT(R"js(
(result) => {
  
}
)js"));
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestFormatFunctionCallbackWithResultHandler,
	"AI.Assistant.WebApi.FormatFunctionCallbackWithResultHandler",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestFormatFunctionCallbackWithResultHandler::RunTest(
	const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	const FString FakeHandlerId = TEXT("foobar");
	const auto Handlers = FWebApiAccessor::FormatResultAndErrorHandlers(*WebApi, FakeHandlerId);
	return TestEqual(
		TEXT("FormatFunctionCallWithResultHandler"),
		FWebApiAccessor::FormatFunctionCallback(*WebApi, FakeHandlerId),
		FString::Format(
			TEXT(R"js(
(result) => {
  {HandleResult}
}
)js"),
			{
				{ TEXT("HandleResult"), *Handlers.Key },
				{ TEXT("HandleError"), *Handlers.Value },
			}));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestIsAvailable,
	"AI.Assistant.WebApi.IsAvailable",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestIsAvailable::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	auto Result = WebApi->IsAvailable();
	FWebApiBoolResult ExpectedResult;
	ExpectedResult.bValue = true;
	return WebApi->TestExpectAsyncFunctionCallAndComplete(
		*this, TEXT(""),
		TEXT("(() => { return {value: Object.hasOwn(window, 'eda')}; })"),
		TEXT(""), Result, *ExpectedResult.ToJson(false), false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestCreateConversation,
	"AI.Assistant.WebApi.CreateConversation",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestCreateConversation::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	auto Result = WebApi->CreateConversation();
	return WebApi->TestExpectAsyncFunctionCallAndComplete(
		*this, nullptr, TEXT("createConversation"), TEXT(""), Result, TEXT(""), false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestAddMessageToConversation,
	"AI.Assistant.WebApi.AddMessageToConversation",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestAddMessageToConversation::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	FAddMessageToConversationOptions Options;
	Options.ConversationId.Emplace().Id = TEXT("convo");
	Options.Message.MessageRole = EMessageRole::User;
	FMessageContent& MessageContent = Options.Message.MessageContent.AddDefaulted_GetRef();
	MessageContent.ContentType = EMessageContentType::Text;
	MessageContent.Content.Emplace<FTextMessageContent>();
	MessageContent.Content.Get<FTextMessageContent>().Text = TEXT("Hello");
	WebApi->AddMessageToConversation(Options);
	return WebApi->TestExpectAsyncFunctionCall(
		*this, nullptr, TEXT("addMessageToConversation"), *Options.ToJson(false)).IsValid();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestAddAgentEnvironment,
	"AI.Assistant.WebApi.AddAgentEnvironment",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestAddAgentEnvironment::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	FAgentEnvironment AgentEnvironment;
	AgentEnvironment.Descriptor.EnvironmentName = TEXT("UE");
	AgentEnvironment.Descriptor.EnvironmentVersion = TEXT("5.7.0");
	auto Result = WebApi->AddAgentEnvironment(AgentEnvironment);

	FAgentEnvironmentHandle AgentEnvironmentHandle;
	AgentEnvironmentHandle.Id.Id = TEXT("fakeId");
	AgentEnvironmentHandle.Hash.Hash = TEXT("fakeHash");

	return WebApi->TestExpectAsyncFunctionCallAndComplete(
		*this, nullptr, TEXT("addAgentEnvironment"), *AgentEnvironment.ToJson(false),
		Result, *AgentEnvironmentHandle.ToJson(false), false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestAddAgentEnvironmentFailed,
	"AI.Assistant.WebApi.AddAgentEnvironmentFailed",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestAddAgentEnvironmentFailed::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	FAgentEnvironment AgentEnvironment;
	auto Result = WebApi->AddAgentEnvironment(AgentEnvironment);

	return WebApi->TestExpectAsyncFunctionCallAndComplete(
		*this, nullptr, TEXT("addAgentEnvironment"), *AgentEnvironment.ToJson(false),
		Result, TEXT("failed"), true);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestSetAgentEnvironment,
	"AI.Assistant.WebApi.SetAgentEnvironment",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestSetAgentEnvironment::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	FAgentEnvironmentId Id;
	Id.Id = TEXT("fakeId");
	WebApi->SetAgentEnvironment(Id);
	return WebApi->TestExpectAsyncFunctionCall(
		*this, nullptr, TEXT("setAgentEnvironment"), *Id.ToJson(false)).IsValid();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestUpdateGlobalLocale,
	"AI.Assistant.WebApi.UpdateGlobalLocale",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestUpdateGlobalLocale::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	FString LocaleFromSetting = TEXT("fr");
	WebApi->UpdateGlobalLocale(LocaleFromSetting);
	return WebApi->TestExpectAsyncFunctionCall(
		*this, nullptr, TEXT("updateGlobalLocale"), *FString::Printf(TEXT("\"%s\""),
		*LocaleFromSetting)).IsValid();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestRegisterOnConversationUpdate,
	"AI.Assistant.WebApi.RegisterOnConversationUpdate",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestRegisterOnConversationUpdate::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	int CallCount = 0;
	auto Future =
		WebApi->RegisterOnConversationUpdate([&CallCount](FConversationId ConversationId)
		{
			CallCount += 1;
			return false;
		});
	const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();
	return
		WebApi->TestExpectAsyncFunctionCallAndComplete(
			*this,
			nullptr,
			TEXT("registerOnConversationUpdate"),
			*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
			TEXT(""),
			false)
		&& TestEqual(TEXT("RegisterOnConversationUpdate_NoCalls"), CallCount, 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestRegisterOnConversationUpdateAndInvoke,
	"AI.Assistant.WebApi.RegisterOnConversationUpdateAndInvoke",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestRegisterOnConversationUpdateAndInvoke::RunTest(
	const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	FString ActualConversationId;
	int CallCount = 0;
	auto Result = WebApi->RegisterOnConversationUpdate(
		[&ActualConversationId, &CallCount](FConversationId ConversationId)
		{
			ActualConversationId = ConversationId.Id;
			CallCount += 1;
			return false;
		});
	const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();
	if (!WebApi->TestExpectAsyncFunctionCallAndComplete(
		*this,
		nullptr,
		TEXT("registerOnConversationUpdate"),
		*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
		TEXT(""),
		false))
	{
		return false;
	}

	auto& Registration = Result.Get().GetValue();
	auto& CallbackHandle = Registration.Get<1>();

	FString ExpectedConversationId = TEXT("foobar");
	WebApi->InvokeCallback(
		HandlerId,
		*FString::Printf(TEXT(R"js({ "id": "%s" })js"), *ExpectedConversationId),
		false);
	return
		TestEqual(
			TEXT("RegisterOnConversationUpdate_ConversationId"),
			ActualConversationId,
			ExpectedConversationId)
		&& TestEqual(TEXT("RegisterOnConversationUpdate_CallCount"), CallCount, 1);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestRegisterOnConversationUpdateAndInvokeTwice,
	"AI.Assistant.WebApi.RegisterOnConversationUpdateAndInvokeTwice",
	AIAssistantTest::Flags);

bool FAIAssistantWebApiTestRegisterOnConversationUpdateAndInvokeTwice::RunTest(
	const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	TArray<FString> ActualConversationIds;
	int CallCount = 0;
	auto Result = WebApi->RegisterOnConversationUpdate(
		[&ActualConversationIds, &CallCount](FConversationId ConversationId)
		{
			ActualConversationIds.Push(ConversationId.Id);
			CallCount += 1;
			return false;
		});

	const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();

	if (!WebApi->TestExpectAsyncFunctionCallAndComplete(
		*this,
		nullptr,
		TEXT("registerOnConversationUpdate"),
		*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
		TEXT(""),
		false))
	{
		return false;
	}

	auto& Registration = Result.Get().GetValue();
	auto& CallbackHandle = Registration.Get<1>();

	TArray<FString> ExpectedConversationIds = { TEXT("foo"), TEXT("bar") };
	for (const auto& ConversationId : ExpectedConversationIds)
	{
		WebApi->InvokeCallback(
			HandlerId,
			*FString::Printf(TEXT(R"js({ "id": "%s" })js"), *ConversationId),
			false);
	}
	return
		TestEqual(
			TEXT("RegisterOnConversationUpdateTwice_ConversationIds"),
			ActualConversationIds,
			ExpectedConversationIds)
		&& TestEqual(TEXT("RegisterOnConversationUpdateTwice_CallCount"), CallCount, 2);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestUnegisterOnConversationUpdateViaReturnValue,
	"AI.Assistant.WebApi.UnregisterOnConversationUpdateViaReturnValue",
	AIAssistantTest::Flags);


bool FAIAssistantWebApiTestUnegisterOnConversationUpdateViaReturnValue::RunTest(
	const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;
	TArray<FString> ActualConversationIds;
	int CallCount = 0;
	auto Result = WebApi->RegisterOnConversationUpdate(
		[&ActualConversationIds, &CallCount](FConversationId ConversationId)
		{
			ActualConversationIds.Push(ConversationId.Id);
			CallCount += 1;
			return true;
		});
	const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();
	if (!WebApi->TestExpectAsyncFunctionCallAndComplete(
		*this,
		nullptr,
		TEXT("registerOnConversationUpdate"),
		*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
		TEXT(""),
		false))
	{
		return false;
	}

	auto& Registration = Result.Get().GetValue();
	auto& CallbackHandle = Registration.Get<1>();

	TArray<FString> ExpectedConversationIds = { TEXT("foo") };
	for (const auto& ConversationId : ExpectedConversationIds)
	{
		WebApi->InvokeCallback(
			*HandlerId,
			*FString::Printf(TEXT(R"js({ "id": "%s" })js"), *ConversationId),
			false);
	}
	return
		TestEqual(
			TEXT("RegisterOnConversationUpdateTwice_ConversationIds"),
			ActualConversationIds,
			ExpectedConversationIds)
		&& TestEqual(TEXT("RegisterOnConversationUpdateTwice_CallCount"), CallCount, 1);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAIAssistantWebApiTestUnregisterOnConversationUpdate,
	"AI.Assistant.WebApi.UnregisterOnConversationUpdate",
	AIAssistantTest::Flags);
bool FAIAssistantWebApiTestUnregisterOnConversationUpdate::RunTest(const FString& UnusedParameters)
{
	FFakeWebApiContainer WebApi;

	// Register a callback.
	TArray<FString> ActualConversationIds;
	int CallCount = 0;
	auto Result = WebApi->RegisterOnConversationUpdate(
		[&ActualConversationIds, &CallCount](FConversationId ConversationId)
		{
			ActualConversationIds.Push(ConversationId.Id);
			CallCount += 1;
			return false;
		});
	const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();
	if (!WebApi->TestExpectAsyncFunctionCallAndComplete(
		*this,
		nullptr,
		TEXT("registerOnConversationUpdate"),
		*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
		TEXT(""),
		false))
	{
		return false;
	}

	auto& Registration = Result.Get().GetValue();
	auto& CallbackHandle = Registration.Get<1>();

	// Invoke callback once.
	WebApi->InvokeCallback(
		HandlerId,
		*FString::Printf(TEXT(R"js({ "id": "%s" })js"), TEXT("foo")),
		false);

	// Unregister the callback.
	WebApi->UnregisterOnConversationUpdate(Registration);
	if (!WebApi->TestExpectAsyncFunctionCall(
		*this, nullptr, TEXT("unregisterOnConversationUpdate"),
		*FString::Printf(TEXT("%s"), *CallbackHandle)).IsValid())
	{
		return false;
	}

	// Try to invoke callback again.
	WebApi->InvokeCallback(
		HandlerId,
		*FString::Printf(TEXT(R"js({ "id": "%s" })js"), TEXT("bar")),
		false);

	// Ensure callback was only called the first time.
	TArray<FString> ExpectedConversationIds = { TEXT("foo") };
	return
		TestEqual(
			TEXT("UnregisterOnConversationUpdate_IdsMatch"),
			ActualConversationIds,
			ExpectedConversationIds)
		&& TestEqual(TEXT("UnregisterOnConversationUpdate_CallCount"), CallCount, 1);
}

#endif  // WITH_DEV_AUTOMATION_TESTS