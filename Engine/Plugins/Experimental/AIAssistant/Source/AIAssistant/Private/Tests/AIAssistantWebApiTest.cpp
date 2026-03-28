// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Regex.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/Tuple.h"

#include "AIAssistantFakeWebApi.h"
#include "AIAssistantFakeWebJavaScriptExecutor.h"
#include "AIAssistantFakeWebJavaScriptDelegateBinder.h"
#include "AIAssistantMessageUtils.h"
#include "AIAssistantTestFlags.h"
#include "AIAssistantWebApi.h"
#include "AIAssistantWebJavaScriptResultDelegateAccessor.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

namespace UE::AIAssistant
{
	struct FFakeWebApiContainer
	{
		FFakeWebApiContainer() :
			WebApi(WebJavaScriptExecutor, WebJavaScriptDelegateBinder, UnbindDelegate) {}

		FFakeWebJavaScriptExecutor WebJavaScriptExecutor;
		FFakeWebJavaScriptDelegateBinder WebJavaScriptDelegateBinder;
		FSimpleMulticastDelegate UnbindDelegate;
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

		static const FString& GetConvertErrorToString()
		{
			return FWebApi::ConvertErrorToString;
		}
	};
}

BEGIN_DEFINE_SPEC(AIAssistantWebApiToolCallContent, "AI.Assistant.WebApi.ToolCallContent",
	AIAssistantTest::Flags)
	FToolCallContent ToolCall;
	FToolCallContent WithIdAndResponse;
END_DEFINE_SPEC(AIAssistantWebApiToolCallContent)

void AIAssistantWebApiToolCallContent::Define()
{
	BeforeEach([this]
		{
			ToolCall.Name = TEXT("agent_status");
			ToolCall.ArgumentsRawJson = TEXT(R"json({"foo": 1})json");
			ToolCall.ToolCallId.Reset();
			ToolCall.ResponseRequired.Reset();

			WithIdAndResponse.Name = TEXT("agent_status");
			WithIdAndResponse.ArgumentsRawJson = TEXT(R"json({"foo": 1})json");
			WithIdAndResponse.ToolCallId = TEXT("ToolCall1-0");
			WithIdAndResponse.ResponseRequired = true;
		});

	Describe("JSON Serialization", [this]
	{
		It("parses arguments as a JSON object and stores it as a raw json string", [this]
		{
			const FString Input = TEXT(R"json(
			{
				"name": "agent_status",
				"arguments": {"foo":1,"bar":true,"nested":{"x":"y"}}
			})json");
			FToolCallContent Content;
			const bool bParsedOk = Content.FromJson(Input);
			TestTrue(TEXT("FromJson should succeed"), bParsedOk);
			TestEqual(TEXT("Name parsed"), Content.Name, FString(TEXT("agent_status")));
			TestEqual(
				TEXT("ArgumentsRawJson preserved as-is"),
				Content.ArgumentsRawJson,
				TEXT(R"json({"foo":1,"bar":true,"nested":{"x":"y"}})json"));
		});

		It("emits arguments as a raw json string", [this]
		{
			// Now serialize it back and verify the JSON type is Object, not String.
			const FString Json = ToolCall.ToJson();
			TSharedPtr<FJsonObject> Object;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
			if (!TestTrue(
				TEXT("Serialized output should be valid JSON object"),
				FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid()))
			{
				return;
			}
			const TSharedPtr<FJsonValue> Arguments = Object->TryGetField(TEXT("arguments"));
			if (!TestTrue(TEXT("'arguments' field should exist"), Arguments.IsValid()))
			{
				return;
			}
			TestEqual(
				TEXT("'arguments' should be a JSON object (not a string)"),
				Arguments->Type, EJson::Object);
			const TSharedPtr<FJsonObject> ArgumentsObject = Arguments->AsObject();
			if (!TestTrue(TEXT("'arguments' object should be valid"), ArgumentsObject.IsValid()))
			{
				return;
			}
			TestEqual(TEXT("foo == 1"), ArgumentsObject->GetIntegerField(TEXT("foo")), 1);
		});
	});
}


BEGIN_DEFINE_SPEC(AIAssistantWebApiToolResponseContent, "AI.Assistant.WebApi.ToolResponseContent",
	AIAssistantTest::Flags)
	FToolResponseContent Response;
END_DEFINE_SPEC(AIAssistantWebApiToolResponseContent)

void AIAssistantWebApiToolResponseContent::Define()
{
	BeforeEach([this]
		{
			Response.ToolCallId = TEXT("ToolCall1-0");
			Response.Name = TEXT("agent_status");
			Response.ResponseRawJson = TEXT(R"json({"ok": true})json");
			Response.Success.Reset();
			Response.ErrorMessage.Reset();
		});

	Describe("JSON Serialization", [this]
	{
		It("parses response as a JSON object and stores it as a raw json string", [this]
		{
			const FString Input = TEXT(R"json(
			{
				"toolCallId": "ToolCall1-0",
				"name": "agent_status",
				"response": {"ok":true}
			})json");

			FToolResponseContent Content;
			const bool bParsedOk = Content.FromJson(Input);
			TestTrue(TEXT("FromJson should succeed"), bParsedOk);

			TestEqual(TEXT("ToolCallId parsed"), Content.ToolCallId, FString(TEXT("ToolCall1-0")));
			TestEqual(TEXT("Name parsed"), Content.Name, FString(TEXT("agent_status")));

			// Raw field should be stored as JSON text (object), not a quoted JSON string.
			TestEqual(
				TEXT("ResponseRawJson preserved as-is"),
				Content.ResponseRawJson,
				TEXT(R"json({"ok":true})json"));
		});

		It("emits response as a raw json string", [this]
		{
			// Now serialize it back and verify the JSON type is Object, not String.
			const FString Output = Response.ToJson();
			TSharedPtr<FJsonObject> Object;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Output);
			if (!TestTrue(
				TEXT("Serialized output should be valid JSON object"),
				FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid()))
			{
				return;
			}
			const TSharedPtr<FJsonValue> ResponseField = Object->TryGetField(TEXT("response"));
			if (!TestTrue(TEXT("'response' field should exist"), ResponseField.IsValid()))
			{
				return;
			}
			TestEqual(TEXT("'response' should be a JSON object (not a string)"),
				ResponseField->Type, EJson::Object);
			const TSharedPtr<FJsonObject> ResponseObject = ResponseField->AsObject();
			if (!TestTrue(TEXT("'response' object should be valid"), ResponseObject.IsValid()))
			{
				return;
			}
			TestTrue(TEXT("ok == true"), ResponseObject->GetBoolField(TEXT("ok")));
		});
	});
}

BEGIN_DEFINE_SPEC(AIAssistantWebApiMessageId, "AI.Assistant.WebApi.MessageId",
	AIAssistantTest::Flags)
	FMessageId MessageId;
END_DEFINE_SPEC(AIAssistantWebApiMessageId)

void AIAssistantWebApiMessageId::Define()
{
	BeforeEach([this]
		{
			MessageId = MakeMessageId(1);
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FMessageId MessageIdSame = MakeMessageId(1);
					TestTrue(TEXT("MessageIds created with same index should be equal"),
						MessageId == MessageIdSame);
				});
			It("returns false when the Id is different", [this]
				{
					FMessageId MessageIdDifferentIndex = MakeMessageId(2);
					TestFalse(TEXT("MessageIds with different Id should not be equal"),
						MessageId == MessageIdDifferentIndex);
				});
			It("returns false when the Type is different", [this]
				{
					FMessageId MessageIdDifferentType = MakeMessageId(1);
					MessageIdDifferentType.Type = TEXT("OtherType");
					TestFalse(TEXT("MessageIds with different Type should not be equal"),
						MessageId == MessageIdDifferentType);
				});
		});

	Describe("hash function", [this]
		{
			It("produces same hash for same MessageId", [this]
				{
					FMessageId MessageIdSame = MakeMessageId(1);

					const uint32 Hash = GetTypeHash(MessageId);
					const uint32 HashSame = GetTypeHash(MessageIdSame);

					TestEqual(TEXT("Same MessageId value should produce same hash"), Hash, HashSame);
				});
			It("produces different hash for different MessageId", [this]
				{
					FMessageId MessageIdDifferent = MakeMessageId(2);

					const uint32 Hash = GetTypeHash(MessageId);
					const uint32 HashDifferent = GetTypeHash(MessageIdDifferent);

					TestNotEqual(TEXT("Different MessageId value should produce different hash"),
						Hash, HashDifferent);
				});
		});
}

BEGIN_DEFINE_SPEC(AIAssistantWebApiConversationId, "AI.Assistant.WebApi.ConversationId",
	AIAssistantTest::Flags)
	FConversationId ConversationId;
END_DEFINE_SPEC(AIAssistantWebApiConversationId)

void AIAssistantWebApiConversationId::Define()
{
	BeforeEach([this]
		{
			ConversationId = MakeConversationId(1);
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FConversationId ConversationIdSame = MakeConversationId(1);
					TestTrue(TEXT("ConversationIds with same Id should be equal"),
						ConversationId == ConversationIdSame);
				});

			It("returns false when the Id is different", [this]
				{
					FConversationId ConversationIdDifferent = MakeConversationId(2);
					TestFalse(TEXT("ConversationIds with different Id should not be equal"),
						ConversationId == ConversationIdDifferent);
				});
		});

	Describe("hash function", [this]
		{
			It("produces same hash for same ConversationId", [this]
				{
					FConversationId ConversationIdSame = MakeConversationId(1);

					const uint32 Hash = GetTypeHash(ConversationId);
					const uint32 HashSame = GetTypeHash(ConversationIdSame);

					TestEqual(TEXT("Same ConversationId value should produce same hash"), Hash, HashSame);
				});

			It("produces different hash for different ConversationId", [this]
				{
					FConversationId ConversationIdDifferent = MakeConversationId(2);

					const uint32 Hash = GetTypeHash(ConversationId);
					const uint32 HashDifferent = GetTypeHash(ConversationIdDifferent);

					TestNotEqual(TEXT("Different ConversationId value should produce different hash"),
						Hash, HashDifferent);
				});
		});
}

BEGIN_DEFINE_SPEC(AIAssistantWebApiMessage, "AI.Assistant.WebApi.Message",
	AIAssistantTest::Flags)
END_DEFINE_SPEC(AIAssistantWebApiMessage)

void AIAssistantWebApiMessage::Define()
{
	Describe(TEXT("messageRole deserialization"), [this]
	{
		It(TEXT("maps 'unknown' to EMessageRole::Unknown"), [this]
		{
			FMessage Message;
			const bool bOk = Message.FromJson(
				TEXT(R"json({"messageRole":"unknown","messageContent":[]})json"));
			(void)TestTrue(TEXT("FromJson succeeds"), bOk);
			(void)TestEqual(TEXT("MessageRole"), Message.MessageRole, EMessageRole::Unknown);
		});

		It(TEXT("maps an unrecognized role string to EMessageRole::Unknown"), [this]
		{
			FMessage Message;
			const bool bOk = Message.FromJson(
				TEXT(R"json({"messageRole":"system","messageContent":[]})json"));
			(void)TestTrue(TEXT("FromJson succeeds"), bOk);
			(void)TestEqual(TEXT("MessageRole"), Message.MessageRole, EMessageRole::Unknown);
		});
	});

	Describe(TEXT("messageContent contentType deserialization"), [this]
	{
		It(TEXT("maps 'unknown' contentType to EMessageContentType::Unknown"), [this]
		{
			FMessage Message;
			const bool bOk = Message.FromJson(
				TEXT(R"json({"messageRole":"user","messageContent":[{"contentType":"unknown","content":{}}]})json"));
			(void)TestTrue(TEXT("FromJson succeeds"), bOk);
			if (!TestEqual(TEXT("ContentCount"), Message.MessageContent.Num(), 1))
			{
				return;
			}
			(void)TestEqual(TEXT("ContentType"),
				Message.MessageContent[0].ContentType, EMessageContentType::Unknown);
			(void)TestTrue(TEXT("HoldsUnknownContent"),
				Message.MessageContent[0].Content.IsType<FUnknownMessageContent>());
		});

		It(TEXT("maps an unrecognized contentType string to EMessageContentType::Unknown"), [this]
		{
			FMessage Message;
			const bool bOk = Message.FromJson(
				TEXT(R"json({"messageRole":"user","messageContent":[{"contentType":"image","content":{}}]})json"));
			(void)TestTrue(TEXT("FromJson succeeds"), bOk);
			if (!TestEqual(TEXT("ContentCount"), Message.MessageContent.Num(), 1))
			{
				return;
			}
			(void)TestEqual(TEXT("ContentType"),
				Message.MessageContent[0].ContentType, EMessageContentType::Unknown);
			(void)TestTrue(TEXT("HoldsUnknownContent"),
				Message.MessageContent[0].Content.IsType<FUnknownMessageContent>());
		});
	});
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
			{ *FWebApiAccessor::GetConvertErrorToString(), TEXT("true")}));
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

BEGIN_DEFINE_SPEC(FAIAssistantWebApiTest, "AI.Assistant.WebApi", AIAssistantTest::Flags);
	FConversation Conversation;
END_DEFINE_SPEC(FAIAssistantWebApiTest)

void FAIAssistantWebApiTest::Define()
{
	Describe("GetConversation", [this]
		{
			It("passes the ConversationId to getConversation when supplied", [this]
				{
					FFakeWebApiContainer WebApi;
					TOptional<FConversationId> ConversationId = MakeConversationId(123);
					auto Result = WebApi->GetConversation(ConversationId);
					return WebApi->TestExpectAsyncFunctionCallAndComplete(
						*this, nullptr, TEXT("getConversation"),
						TEXT(R"json({"id":"Conversation123","type":"ConversationId"})json"),
						Result, *Conversation.ToJson(false), false);
				});
			It("passes null to getConversation when the optional is a nullopt", [this]
				{
					FFakeWebApiContainer WebApi;
					TOptional<FConversationId> ConversationId;
					auto Result = WebApi->GetConversation(ConversationId);
					return WebApi->TestExpectAsyncFunctionCallAndComplete(
						*this, nullptr, TEXT("getConversation"),
						TEXT(R"json(null)json"), Result, *Conversation.ToJson(false), false);
				});
		});

	Describe(TEXT("UnbindDelegate"), [this]
		{
			It(TEXT("Should cancel callbacks on broadcast"), [this]
				{
					FFakeWebApiContainer WebApi;					
					auto Result = WebApi->CreateConversation();
					WebApi.UnbindDelegate.Broadcast();
					auto NothingOrError = Result.Consume();
					if (!TestTrue(TEXT("HasError"), NothingOrError.HasError())) return;
					(void)TestEqual(
						TEXT("Canceled"), NothingOrError.GetError(),
						UAIAssistantWebJavaScriptResultDelegate::CanceledError);
				});
		}
	);

	Describe("UpdatePendingFileList", [this]
	{
		It("calls updatePendingFileList with options", [this]
		{
			FFakeWebApiContainer WebApi;
			FUpdatePendingFileListOptions Options;
			Options.ConversationId.Emplace();
			Options.ConversationId->Id = TEXT("conv-1");
			Options.ConversationId->Type = TEXT("ConversationId");

			FPendingFileMetadata& File = Options.Files.AddDefaulted_GetRef();
			File.DisplayName = TEXT("main.cpp");
			File.FullPath = TEXT("/src/main.cpp");
			File.Status = EPendingFileStatus::Modified;

			WebApi->UpdatePendingFileList(Options);
			TestTrue(TEXT("Expected updatePendingFileList call"),
				WebApi->TestExpectAsyncFunctionCall(
					*this, nullptr, TEXT("updatePendingFileList"), *Options.ToJson(false)).IsValid());
		});
	});

	Describe("RegisterOnPendingFileDecision", [this]
	{
		It("registers callback without invoking", [this]
		{
			FFakeWebApiContainer WebApi;
			int CallCount = 0;
			auto Future =
				WebApi->RegisterOnPendingFileDecision(
					[&CallCount](FOnPendingFileDecisionOptions Options)
					{
						CallCount += 1;
					});
			const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();
			WebApi->TestExpectAsyncFunctionCallAndComplete(
				*this,
				nullptr,
				TEXT("registerOnPendingFileDecision"),
				*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
				TEXT(""),
				false);
			TestEqual(TEXT("RegisterOnPendingFileDecision_NoCalls"), CallCount, 0);
		});

		It("invokes callback with accepted decision", [this]
		{
			FFakeWebApiContainer WebApi;
			FString ActualConversationId;
			bool bActualAccepted = false;
			int CallCount = 0;
			auto Result = WebApi->RegisterOnPendingFileDecision(
				[&ActualConversationId, &bActualAccepted, &CallCount](FOnPendingFileDecisionOptions Options)
				{
					ActualConversationId = Options.ConversationId.Id;
					bActualAccepted = Options.bAccepted;
					CallCount += 1;
				});
			const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();
			if (!WebApi->TestExpectAsyncFunctionCallAndComplete(
				*this,
				nullptr,
				TEXT("registerOnPendingFileDecision"),
				*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
				TEXT(""),
				false))
			{
				return;
			}

			FString ExpectedConversationId = TEXT("conv-123");
			WebApi->InvokeCallback(
				HandlerId,
				TEXT(R"js({ "conversationId": { "id": "conv-123", "type": "ConversationId" }, "accepted": true })js"),
				false);
			TestEqual(
				TEXT("RegisterOnPendingFileDecision_ConversationId"),
				ActualConversationId,
				ExpectedConversationId);
			TestTrue(TEXT("RegisterOnPendingFileDecision_Accepted"), bActualAccepted);
			TestEqual(TEXT("RegisterOnPendingFileDecision_CallCount"), CallCount, 1);
		});

		It("invokes callback with rejected decision", [this]
		{
			FFakeWebApiContainer WebApi;
			bool bActualAccepted = true;
			auto Result = WebApi->RegisterOnPendingFileDecision(
				[&bActualAccepted](FOnPendingFileDecisionOptions Options)
				{
					bActualAccepted = Options.bAccepted;
				});
			const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();
			if (!WebApi->TestExpectAsyncFunctionCallAndComplete(
				*this,
				nullptr,
				TEXT("registerOnPendingFileDecision"),
				*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
				TEXT(""),
				false))
			{
				return;
			}

			WebApi->InvokeCallback(
				HandlerId,
				TEXT(R"js({ "conversationId": { "id": "conv-1", "type": "ConversationId" }, "accepted": false })js"),
				false);
			TestFalse(TEXT("RegisterOnPendingFileDecision_Rejected"), bActualAccepted);
		});

		It("unregisters via UnregisterOnPendingFileDecision", [this]
		{
			FFakeWebApiContainer WebApi;

			// Register a callback.
			int CallCount = 0;
			auto Result = WebApi->RegisterOnPendingFileDecision(
				[&CallCount](FOnPendingFileDecisionOptions Options)
				{
					CallCount += 1;
				});
			const FString& HandlerId = WebApi->RegisteredCallbackHandlerIds.Last();
			if (!WebApi->TestExpectAsyncFunctionCallAndComplete(
				*this,
				nullptr,
				TEXT("registerOnPendingFileDecision"),
				*FWebApiAccessor::FormatFunctionCallback(*WebApi, *HandlerId),
				TEXT(""),
				false))
			{
				return;
			}

			auto& Registration = Result.Get().GetValue();
			auto& CallbackHandle = Registration.Get<1>();

			// Invoke callback once.
			WebApi->InvokeCallback(
				HandlerId,
				TEXT(R"js({ "conversationId": { "id": "conv-1", "type": "ConversationId" }, "accepted": true })js"),
				false);

			// Unregister the callback.
			WebApi->UnregisterOnPendingFileDecision(Registration);
			if (!WebApi->TestExpectAsyncFunctionCall(
				*this, nullptr, TEXT("unregisterOnPendingFileDecision"),
				*FString::Printf(TEXT("%s"), *CallbackHandle)).IsValid())
			{
				return;
			}

			// Try to invoke callback again.
			WebApi->InvokeCallback(
				HandlerId,
				TEXT(R"js({ "conversationId": { "id": "conv-2", "type": "ConversationId" }, "accepted": false })js"),
				false);

			// Ensure callback was only called the first time.
			TestEqual(TEXT("UnregisterOnPendingFileDecision_CallCount"), CallCount, 1);
		});
	});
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
		WebApi->RegisterOnConversationUpdate([&CallCount](FConversationUpdateEvent Event)
		{
			CallCount += 1;
			return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Continue;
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
		[&ActualConversationId, &CallCount](FConversationUpdateEvent Event)
		{
			ActualConversationId = Event.ConversationId.Id;
			CallCount += 1;
			return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Continue;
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
		*MakeConversationUpdateEventJson(*ExpectedConversationId),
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
		[&ActualConversationIds, &CallCount](FConversationUpdateEvent Event)
		{
			ActualConversationIds.Push(Event.ConversationId.Id);
			CallCount += 1;
			return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Continue;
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
			*MakeConversationUpdateEventJson(*ConversationId),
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
		[&ActualConversationIds, &CallCount](FConversationUpdateEvent Event)
		{
			ActualConversationIds.Push(Event.ConversationId.Id);
			CallCount += 1;
			return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Unregister;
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
			*MakeConversationUpdateEventJson(*ConversationId),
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
		[&ActualConversationIds, &CallCount](FConversationUpdateEvent Event)
		{
			ActualConversationIds.Push(Event.ConversationId.Id);
			CallCount += 1;
			return UAIAssistantWebJavaScriptResultDelegate::EHandlerStatus::Continue;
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
		*MakeConversationUpdateEventJson(TEXT("foo")),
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
		*MakeConversationUpdateEventJson(TEXT("bar")),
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

BEGIN_DEFINE_SPEC(AIAssistantWebApiPendingFileMetadata, "AI.Assistant.WebApi.PendingFileMetadata",
	AIAssistantTest::Flags)
END_DEFINE_SPEC(AIAssistantWebApiPendingFileMetadata)

void AIAssistantWebApiPendingFileMetadata::Define()
{
	Describe("JSON Serialization", [this]
	{
		It("serializes all fields correctly", [this]
		{
			FPendingFileMetadata Metadata;
			Metadata.DisplayName = TEXT("main.cpp");
			Metadata.FullPath = TEXT("/src/main.cpp");
			Metadata.Status = EPendingFileStatus::Modified;

			const FString Json = Metadata.ToJson(false);
			TSharedPtr<FJsonObject> Object;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
			if (!TestTrue(TEXT("Should parse as valid JSON"),
				FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid()))
			{
				return;
			}

			FString DisplayName, FullPath, Status;
			if (!TestTrue(TEXT("displayName exists"), Object->TryGetStringField(TEXT("displayName"), DisplayName)) ||
				!TestTrue(TEXT("fullPath exists"), Object->TryGetStringField(TEXT("fullPath"), FullPath)) ||
				!TestTrue(TEXT("status exists"), Object->TryGetStringField(TEXT("status"), Status)))
			{
				return;
			}
			TestEqual(TEXT("displayName"), DisplayName, TEXT("main.cpp"));
			TestEqual(TEXT("fullPath"), FullPath, TEXT("/src/main.cpp"));
			TestEqual(TEXT("status"), Status, TEXT("modified"));
		});

		It("serializes optional originalPath when set", [this]
		{
			FPendingFileMetadata Metadata;
			Metadata.DisplayName = TEXT("config.json");
			Metadata.FullPath = TEXT("/new/config.json");
			Metadata.Status = EPendingFileStatus::Moved;
			Metadata.OriginalPath = TEXT("/old/config.json");

			const FString Json = Metadata.ToJson(false);
			TSharedPtr<FJsonObject> Object;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
			if (!TestTrue(TEXT("Should parse as valid JSON"),
				FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid()))
			{
				return;
			}

			TestEqual(TEXT("status"), Object->GetStringField(TEXT("status")), TEXT("moved"));
			FString OriginalPath;
			if (!TestTrue(TEXT("originalPath exists"), Object->TryGetStringField(TEXT("originalPath"), OriginalPath)))
			{
				return;
			}
			TestEqual(TEXT("originalPath"), OriginalPath, TEXT("/old/config.json"));
		});

		It("parses all status values correctly", [this]
		{
			auto TestStatus = [this](const TCHAR* StatusStr, EPendingFileStatus ExpectedStatus)
			{
				const FString Input = FString::Printf(
					TEXT(R"json({"displayName":"test","fullPath":"/test","status":"%s"})json"),
					StatusStr);
				FPendingFileMetadata Metadata;
				if (!TestTrue(FString::Printf(TEXT("FromJson should succeed for %s"), StatusStr),
					Metadata.FromJson(Input)))
				{
					return;
				}
				TestEqual(FString::Printf(TEXT("Status should be %s"), StatusStr),
					Metadata.Status, ExpectedStatus);
			};

			TestStatus(TEXT("added"), EPendingFileStatus::Added);
			TestStatus(TEXT("removed"), EPendingFileStatus::Removed);
			TestStatus(TEXT("modified"), EPendingFileStatus::Modified);
			TestStatus(TEXT("moved"), EPendingFileStatus::Moved);
		});
	});
}

BEGIN_DEFINE_SPEC(AIAssistantWebApiUpdatePendingFileListOptions,
	"AI.Assistant.WebApi.UpdatePendingFileListOptions", AIAssistantTest::Flags)
END_DEFINE_SPEC(AIAssistantWebApiUpdatePendingFileListOptions)

void AIAssistantWebApiUpdatePendingFileListOptions::Define()
{
	Describe("JSON Serialization", [this]
	{
		It("serializes with conversationId when set", [this]
		{
			FUpdatePendingFileListOptions Options;
			Options.ConversationId.Emplace();
			Options.ConversationId->Id = TEXT("conv-123");
			Options.ConversationId->Type = TEXT("ConversationId");

			FPendingFileMetadata& File = Options.Files.AddDefaulted_GetRef();
			File.DisplayName = TEXT("test.cpp");
			File.FullPath = TEXT("/src/test.cpp");
			File.Status = EPendingFileStatus::Added;

			const FString Json = Options.ToJson(false);
			TSharedPtr<FJsonObject> Object;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
			if (!TestTrue(TEXT("Should parse as valid JSON"),
				FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid()))
			{
				return;
			}

			const TSharedPtr<FJsonObject>* ConvIdObj;
			if (!TestTrue(TEXT("conversationId exists"), Object->TryGetObjectField(TEXT("conversationId"), ConvIdObj)))
			{
				return;
			}
			TestEqual(TEXT("conversationId.id"), (*ConvIdObj)->GetStringField(TEXT("id")), TEXT("conv-123"));

			const TArray<TSharedPtr<FJsonValue>>* FilesArray;
			if (!TestTrue(TEXT("files array exists"), Object->TryGetArrayField(TEXT("files"), FilesArray)))
			{
				return;
			}
			TestEqual(TEXT("files count"), FilesArray->Num(), 1);
		});

		It("serializes without conversationId when not set", [this]
		{
			FUpdatePendingFileListOptions Options;
			// ConversationId not set

			FPendingFileMetadata& File = Options.Files.AddDefaulted_GetRef();
			File.DisplayName = TEXT("test.cpp");
			File.FullPath = TEXT("/src/test.cpp");
			File.Status = EPendingFileStatus::Removed;

			const FString Json = Options.ToJson(false);
			TSharedPtr<FJsonObject> Object;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
			if (!TestTrue(TEXT("Should parse as valid JSON"),
				FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid()))
			{
				return;
			}

			TestFalse(TEXT("conversationId should not exist"), Object->HasField(TEXT("conversationId")));

			const TArray<TSharedPtr<FJsonValue>>* FilesArray;
			if (!TestTrue(TEXT("files array exists"), Object->TryGetArrayField(TEXT("files"), FilesArray)))
			{
				return;
			}
			TestEqual(TEXT("files count"), FilesArray->Num(), 1);
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
