// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Regex.h"
#include "Misc/AutomationTest.h"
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

BEGIN_DEFINE_SPEC(AIAssistantWebApiTextMessageContent, "AI.Assistant.WebApi.TextMessageContent",
	AIAssistantTest::Flags)
	FTextMessageContent Message;
	FTextMessageContent Markdown;
END_DEFINE_SPEC(AIAssistantWebApiTextMessageContent)

void AIAssistantWebApiTextMessageContent::Define()
{
	BeforeEach([this]
		{
			Message.Text = TEXT("Hello");
			Message.Format.Reset();

			Markdown.Text = TEXT("Hello");
			Markdown.Format = FString(TEXT("markdown"));
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FTextMessageContent Same;
					Same.Text = TEXT("Hello");
					Same.Format.Reset();
					// Intentional self-compare in test.
					TestTrue(TEXT("Message should be equal to itself"), Message == Message); //-V501
					TestTrue(TEXT("Messages with same Text and unset Format should be equal"), Message == Same);
				});
			It("returns false when text is different", [this]
				{
					FTextMessageContent DifferentText;
					DifferentText.Text = TEXT("Different");
					DifferentText.Format.Reset();
					TestFalse(TEXT("Messages with different Text should not be equal"), Message == DifferentText);
				});
			It("returns true when formats are present and identical", [this]
				{
					FTextMessageContent MarkdownSame;
					MarkdownSame.Text = TEXT("Hello");
					MarkdownSame.Format = FString(TEXT("markdown"));
					TestTrue(TEXT("Messages with same Text and same Format should be equal"),
						Markdown == MarkdownSame);
				});
			It("returns false when formats are present and different", [this]
				{
					FTextMessageContent Plain;
					Plain.Text = TEXT("Hello");
					Plain.Format = FString(TEXT("plain"));
					TestFalse(TEXT("Messages with same Text but different Format should not be equal"),
						Markdown == Plain);
				});
			It("treats unset formats as equal to 'markdown'", [this]
				{
					FTextMessageContent WithoutFormat;
					WithoutFormat.Text = TEXT("Hello");
					WithoutFormat.Format.Reset();

					TestTrue(TEXT("Messages with absent Format should be treated as markdown"),
						Markdown == WithoutFormat);
					TestTrue(TEXT("Messages with absent Format should be treated as markdown"),
						WithoutFormat == Markdown);
				});
		});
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
			ToolCall.JsonArguments = TEXT(R"json({"foo": 1})json");
			ToolCall.ToolCallId.Reset();
			ToolCall.ResponseRequired.Reset();

			WithIdAndResponse.Name = TEXT("agent_status");
			WithIdAndResponse.JsonArguments = TEXT(R"json({"foo": 1})json");
			WithIdAndResponse.ToolCallId = TEXT("ToolCall1-0");
			WithIdAndResponse.ResponseRequired = true;
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FToolCallContent ToolCallSame;
					ToolCallSame.Name = TEXT("agent_status");
					ToolCallSame.JsonArguments = TEXT(R"json({"foo": 1})json");
					ToolCallSame.ToolCallId.Reset();
					ToolCallSame.ResponseRequired.Reset();
					// Intentional self-compare in test.
					TestTrue(TEXT("Tool call should be equal to itself"), ToolCall == ToolCall); //-V501
					TestTrue(TEXT("Tool calls with same fields and unset optionals should be equal"),
						ToolCall == ToolCallSame);
				});
			It("returns false when the name is different", [this]
				{
					FToolCallContent DifferentName;
					DifferentName.Name = TEXT("other_tool");
					DifferentName.JsonArguments = TEXT(R"json({"foo": 1})json");
					DifferentName.ToolCallId.Reset();
					DifferentName.ResponseRequired.Reset();
					TestFalse(TEXT("Tool calls with different Name should not be equal"),
						ToolCall == DifferentName);
				});
			It("returns false when the JsonArguments are different", [this]
				{
					FToolCallContent DifferentArguments;
					DifferentArguments.Name = TEXT("agent_status");
					DifferentArguments.JsonArguments = TEXT(R"json({"foo": 2})json");
					DifferentArguments.ToolCallId.Reset();
					DifferentArguments.ResponseRequired.Reset();
					TestFalse(TEXT("Tool calls with different JsonArguments should not be equal"),
						ToolCall == DifferentArguments);
				});
			It("returns true when the ToolCallId and ResponseRequired are set", [this]
				{
					FToolCallContent WithIdAndResponseSame;
					WithIdAndResponseSame.Name = TEXT("agent_status");
					WithIdAndResponseSame.JsonArguments = TEXT(R"json({"foo": 1})json");
					WithIdAndResponseSame.ToolCallId = TEXT("ToolCall1-0");
					WithIdAndResponseSame.ResponseRequired = true;
					TestTrue(TEXT("Tool calls with same ToolCallId and ResponseRequired should be equal"),
						WithIdAndResponse == WithIdAndResponseSame);
				});
			It("returns false when the ToolCallIds are different", [this]
				{
					FToolCallContent DifferentToolCallId;
					DifferentToolCallId.Name = TEXT("agent_status");
					DifferentToolCallId.JsonArguments = TEXT(R"json({"foo": 1})json");
					DifferentToolCallId.ToolCallId = TEXT("ToolCall1-1");
					DifferentToolCallId.ResponseRequired = true;
					TestFalse(TEXT("Tool calls with different ToolCallId should not be equal"),
						WithIdAndResponse == DifferentToolCallId);
				});
			It("returns false when the ResponseRequireds are different", [this]
				{
					FToolCallContent DifferentResponseRequired;
					DifferentResponseRequired.Name = TEXT("agent_status");
					DifferentResponseRequired.JsonArguments = TEXT(R"json({"foo": 1})json");
					DifferentResponseRequired.ToolCallId = TEXT("ToolCall1-0");
					DifferentResponseRequired.ResponseRequired = false;
					TestFalse(TEXT("Tool calls with different ResponseRequired should not be equal"),
						WithIdAndResponse == DifferentResponseRequired);
				});
			It("returns false when one ResponseRequired is set and the other is absent", [this]
				{
					FToolCallContent WithResponseRequired;
					WithResponseRequired.Name = TEXT("agent_status");
					WithResponseRequired.JsonArguments = TEXT(R"json({"foo": 1})json");
					WithResponseRequired.ToolCallId.Reset();
					WithResponseRequired.ResponseRequired = true;

					FToolCallContent WithoutResponseRequired = WithResponseRequired;
					WithoutResponseRequired.ResponseRequired.Reset();

					TestFalse(
						TEXT("Presence/absence of ResponseRequired should affect equality"),
						WithResponseRequired == WithoutResponseRequired);
				});
			It("returns false when one ToolCallId is set and the other is absent", [this]
				{
					FToolCallContent WithIdOnly;
					WithIdOnly.Name = TEXT("agent_status");
					WithIdOnly.JsonArguments = TEXT(R"json({"foo": 1})json");
					WithIdOnly.ToolCallId = TEXT("ToolCall1-0");
					WithIdOnly.ResponseRequired.Reset();
					TestFalse(TEXT("Presence/absence of ToolCallId should affect equality"),
						WithIdOnly == ToolCall);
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
			Response.JsonResponse = TEXT(R"json({"ok": true})json");
			Response.Success.Reset();
			Response.ErrorMessage.Reset();
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FToolResponseContent ResponseSame;
					ResponseSame.ToolCallId = TEXT("ToolCall1-0");
					ResponseSame.Name = TEXT("agent_status");
					ResponseSame.JsonResponse = TEXT(R"json({"ok": true})json");
					ResponseSame.Success.Reset();
					ResponseSame.ErrorMessage.Reset();
					
					// Intentional self-compare in test.
					TestTrue(TEXT("Tool response should be equal to itself"), Response == Response); //-V501
					TestTrue(TEXT("Tool responses with same basic fields and unset optionals should be equal"),
						Response == ResponseSame);
				});
			It("returns false when the ToolCallId differs", [this]
				{
					FToolResponseContent DifferentToolCallId;
					DifferentToolCallId.ToolCallId = TEXT("ToolCall1-1");
					DifferentToolCallId.Name = TEXT("agent_status");
					DifferentToolCallId.JsonResponse = TEXT(R"json({"ok": true})json");
					DifferentToolCallId.Success.Reset();
					DifferentToolCallId.ErrorMessage.Reset();
					TestFalse(TEXT("Tool responses with different ToolCallId should not be equal"),
						Response == DifferentToolCallId);
				});
			It("returns false when the name differs", [this]
				{
					FToolResponseContent DifferentName;
					DifferentName.ToolCallId = TEXT("ToolCall1-0");
					DifferentName.Name = TEXT("other_tool");
					DifferentName.JsonResponse = TEXT(R"json({"ok": true})json");
					DifferentName.Success.Reset();
					DifferentName.ErrorMessage.Reset();
					TestFalse(TEXT("Tool responses with different Name should not be equal"),
						Response == DifferentName);
				});
			It("returns false when the JsonResponse differs", [this]
				{
					FToolResponseContent DifferentJson;
					DifferentJson.ToolCallId = TEXT("ToolCall1-0");
					DifferentJson.Name = TEXT("agent_status");
					DifferentJson.JsonResponse = TEXT(R"json({"ok": false})json");
					DifferentJson.Success.Reset();
					DifferentJson.ErrorMessage.Reset();
					TestFalse(TEXT("Tool responses with different JsonResponse should not be equal"),
						Response == DifferentJson);
				});
			It("returns true because it treats unset Success value as true", [this]
				{
					FToolResponseContent SuccessTrue;
					SuccessTrue.ToolCallId = TEXT("ToolCall1-0");
					SuccessTrue.Name = TEXT("agent_status");
					SuccessTrue.JsonResponse = TEXT(R"json({"ok": true})json");
					SuccessTrue.Success = true;
					SuccessTrue.ErrorMessage.Reset();
					TestTrue(TEXT("Tool responses with unset Success and a Success set to true should be equal"),
						Response == SuccessTrue);

					FToolResponseContent SuccessTrueSame = SuccessTrue;
					TestTrue(TEXT("Tool responses with same Success and ErrorMessage should be equal"),
						SuccessTrue == SuccessTrueSame);
				});
			It("returns false when Success does not match", [this]
				{
					FToolResponseContent SuccessTrue;
					SuccessTrue.ToolCallId = TEXT("ToolCall1-0");
					SuccessTrue.Name = TEXT("agent_status");
					SuccessTrue.JsonResponse = TEXT(R"json({"ok": true})json");
					SuccessTrue.Success = true;
					SuccessTrue.ErrorMessage.Reset();

					FToolResponseContent SuccessFalse;
					SuccessFalse.ToolCallId = TEXT("ToolCall1-0");
					SuccessFalse.Name = TEXT("agent_status");
					SuccessFalse.JsonResponse = TEXT(R"json({"ok": true})json");
					SuccessFalse.Success = false;
					SuccessFalse.ErrorMessage.Reset();
					TestFalse(TEXT("Tool responses with different Success should not be equal"),
						Response == SuccessFalse);
					TestFalse(TEXT("Tool responses with different Success should not be equal"),
						SuccessTrue == SuccessFalse);
				});
			It("returns true with identical ErrorMessages", [this]
				{
					FToolResponseContent WithError;
					WithError.ToolCallId = TEXT("ToolCall1-0");
					WithError.Name = TEXT("agent_status");
					WithError.JsonResponse = TEXT(R"json({"ok": false})json");
					WithError.Success = false;
					WithError.ErrorMessage = FString(TEXT("error"));
					
					FToolResponseContent WithErrorSame = WithError;

					TestTrue(TEXT("Tool responses with same ErrorMessage should be equal"),
						WithError == WithErrorSame);
				});
			It("returns false when error messages differ", [this]
				{
					FToolResponseContent WithError;
					WithError.ToolCallId = TEXT("ToolCall1-0");
					WithError.Name = TEXT("agent_status");
					WithError.JsonResponse = TEXT(R"json({"ok": false})json");
					WithError.Success = false;
					WithError.ErrorMessage = FString(TEXT("error"));

					FToolResponseContent DifferentError = WithError;
					DifferentError.ErrorMessage = FString(TEXT("other error"));
					
					TestFalse(TEXT("Tool responses with different ErrorMessage should not be equal"),
						WithError == DifferentError);
				});
		});
}


BEGIN_DEFINE_SPEC(AIAssistantWebApiMessageContent, "AI.Assistant.WebApi.MessageContent",
	AIAssistantTest::Flags)
	FTextMessageContent HelloText;
	FMessageContent TextContent;
END_DEFINE_SPEC(AIAssistantWebApiMessageContent)

void AIAssistantWebApiMessageContent::Define()
{
	BeforeEach([this]
		{
			HelloText.Text = TEXT("Hello");
			HelloText.Format.Reset();

			TextContent.ContentType = EMessageContentType::Text;
			TextContent.bVisibleToUser = true;
			TextContent.Content.Emplace<FTextMessageContent>(HelloText);
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FMessageContent TextContentSame;
					TextContentSame.ContentType = EMessageContentType::Text;
					TextContentSame.bVisibleToUser = true;
					TextContentSame.Content.Emplace<FTextMessageContent>(HelloText);
					
					// Intentional self-compare in test.
					TestTrue(TEXT("Message content should be equal to itself"),
						TextContent == TextContent); //-V501
					TestTrue(TEXT("Message contents with same Text variant and visibility should be equal"),
						TextContent == TextContentSame);
				});
			It("returns false when text is different", [this]
				{
					FTextMessageContent DifferentText;
					DifferentText.Text = TEXT("Different");
					DifferentText.Format.Reset();

					FMessageContent DifferentTextContent;
					DifferentTextContent.ContentType = EMessageContentType::Text;
					DifferentTextContent.bVisibleToUser = true;
					DifferentTextContent.Content.Emplace<FTextMessageContent>(DifferentText);

					TestFalse(TEXT("Message contents with different Text should not be equal"),
						TextContent == DifferentTextContent);
				});
			It("returns false when visibility is different", [this]
				{
					FMessageContent DifferentVisibility;
					DifferentVisibility.ContentType = EMessageContentType::Text;
					DifferentVisibility.bVisibleToUser = false;
					DifferentVisibility.Content.Emplace<FTextMessageContent>(HelloText);

					TestFalse(TEXT("Message contents with different visibility should not be equal"),
						TextContent == DifferentVisibility);
				});
			It("returns false when the content type is different", [this]
				{
					FToolCallContent ToolCall;
					ToolCall.Name = TEXT("tool");
					ToolCall.JsonArguments = TEXT(R"json({})json");
					ToolCall.ToolCallId.Reset();
					ToolCall.ResponseRequired.Reset();

					FMessageContent ToolCallContent;
					ToolCallContent.ContentType = EMessageContentType::ToolCall;
					ToolCallContent.bVisibleToUser = false;
					ToolCallContent.Content.Emplace<FToolCallContent>(ToolCall);

					TestFalse(TEXT("Message contents with different ContentType should not be equal"),
						TextContent == ToolCallContent);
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
					// Intentional self-compare in test.
					TestTrue(TEXT("MessageId should be equal to itself"), MessageId == MessageId); //-V501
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

BEGIN_DEFINE_SPEC(AIAssistantWebApiMessage, "AI.Assistant.WebApi.Message", AIAssistantTest::Flags)
	FMessage Message;
END_DEFINE_SPEC(AIAssistantWebApiMessage)

void AIAssistantWebApiMessage::Define()
{
	BeforeEach([this]
		{
			Message = MakeAgentTextMessage(1, TEXT("Hello"));
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FMessage MessageSame = MakeAgentTextMessage(1, TEXT("Hello"));
					// Intentional self-compare in test.
					TestTrue(TEXT("Message should be equal to itself"), Message == Message); //-V501
					TestTrue(TEXT("Messages created with same helper parameters should be equal"),
						Message == MessageSame);
				});

			It("returns false when the MessageId differs", [this]
				{
					FMessage DifferentMessageId = MakeAgentTextMessage(2, TEXT("Hello"));
					TestFalse(TEXT("Messages with different MessageId should not be equal"),
						Message == DifferentMessageId);
				});

			It("returns false when a present MessageId is compared to an absent MessageId", [this]
				{
					FMessage NoMessageId = MakeAgentTextMessage(1, TEXT("Hello"));
					NoMessageId.MessageId.Reset();

					TestFalse(TEXT("Messages differing by presence/absence of MessageId should not be equal"),
						Message == NoMessageId);
				});

			It("returns false when the roles differ", [this]
				{
					FMessage DifferentRole = MakeTextMessage(EMessageRole::User, TEXT("Hello"));
					DifferentRole.MessageId = MakeMessageId(1);
					TestFalse(TEXT("Messages with different MessageRole should not be equal"),
						Message == DifferentRole);
				});

			It("returns false when the text content differs", [this]
				{
					FMessage DifferentText = MakeAgentTextMessage(1, TEXT("Other text"));
					TestFalse(TEXT("Messages with different text content should not be equal"),
						Message == DifferentText);
				});

			It("returns false when the content count differs", [this]
				{
					FMessage ExtraContent = MakeAgentTextMessage(1, TEXT("Hello"));
					// Add an extra content entry so the counts differ
					ExtraContent.MessageContent.Add(Message.MessageContent[0]);

					TestFalse(TEXT("Messages with different number of MessageContents should not be equal"),
						Message == ExtraContent);
				});

			It("returns true when the date matches", [this]
				{
					FMessage WithDate = MakeAgentTextMessage(1, TEXT("Hello"));
					WithDate.Date = FDateTime(2024, 1, 1);
					FMessage WithDateSame = MakeAgentTextMessage(1, TEXT("Hello"));
					WithDateSame.Date = FDateTime(2024, 1, 1);
					TestTrue(TEXT("Messages with same Date should be equal"), WithDate == WithDateSame);
				});

			It("returns false when the date differs", [this]
				{
					FMessage WithDate = MakeAgentTextMessage(1, TEXT("Hello"));
					WithDate.Date = FDateTime(2024, 1, 1);
					FMessage DifferentDate = MakeAgentTextMessage(1, TEXT("Hello"));
					DifferentDate.Date = FDateTime(2024, 1, 2);
					TestFalse(TEXT("Messages with different Date should not be equal"),
						WithDate == DifferentDate);
				});

			It("returns false when one date is set and the other is absent", [this]
				{
					FMessage WithDate = MakeAgentTextMessage(1, TEXT("Hello"));
					WithDate.Date = FDateTime(2024, 1, 1);
					FMessage DateUnset = MakeAgentTextMessage(1, TEXT("Hello"));
					DateUnset.Date.Reset();
					TestFalse(TEXT("Messages differing by presence/absence of Date should not be equal"),
						WithDate == DateUnset);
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
					// Intentional self-compare in test.
					TestTrue(TEXT("ConversationId should be equal to itself"),
						ConversationId == ConversationId); //-V501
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

BEGIN_DEFINE_SPEC(AIAssistantWebApiConversationDescriptor,
	"AI.Assistant.WebApi.ConversationDescriptor", AIAssistantTest::Flags)
	FConversationDescriptor Descriptor;
	FConversationDescriptor DescriptorWithConversationId;
END_DEFINE_SPEC(AIAssistantWebApiConversationDescriptor)

void AIAssistantWebApiConversationDescriptor::Define()
{
	BeforeEach([this]
		{
			// Base descriptor without ConversationId
			Descriptor.ConversationId.Reset();
			Descriptor.DisplayName = TEXT("My Conversation");
			Descriptor.Labels = { TEXT("red"), TEXT("blue") };
			Descriptor.CreatedAt = FDateTime(2000, 1, 1);
			Descriptor.UpdatedAt = FDateTime(2025, 1, 1);

			// Descriptor with ConversationId
			DescriptorWithConversationId = Descriptor;
			DescriptorWithConversationId.ConversationId = MakeConversationId(1);
		});

	Describe("Equality operator", [this]
		{
			It("returns true when descriptors have same values and no ConversationId", [this]
				{
					FConversationDescriptor DescriptorSame = Descriptor;
					
					// Intentional self-compare in test.
					TestTrue(TEXT("ConversationDescriptor should be equal to itself"),
						Descriptor == Descriptor); //-V501
					TestTrue(TEXT("Descriptors with same values and no ConversationId should be equal"),
						Descriptor == DescriptorSame);
				});

			It("returns true when descriptors have same ConversationId", [this]
				{
					FConversationDescriptor WithConversationIdSame = DescriptorWithConversationId;

					TestTrue(TEXT("Descriptors with same ConversationId should be equal"),
						DescriptorWithConversationId == WithConversationIdSame);
				});

			It("returns false when the ConversationId differs", [this]
				{
					FConversationDescriptor DifferentConversationId = DescriptorWithConversationId;
					DifferentConversationId.ConversationId->Id = TEXT("Conversation2");

					TestFalse(TEXT("Descriptors with different ConversationId should not be equal"),
						DescriptorWithConversationId == DifferentConversationId);
				});

			It("returns false when one ConversationId is set and the other is absent", [this]
				{
					FConversationDescriptor ConversationIdMissing = DescriptorWithConversationId;
					ConversationIdMissing.ConversationId.Reset();

					TestFalse(TEXT("Presence/absence of ConversationId should affect equality"),
						DescriptorWithConversationId == ConversationIdMissing);
				});

			It("returns false when the DisplayName differs", [this]
				{
					FConversationDescriptor DifferentDisplayName = Descriptor;
					DifferentDisplayName.DisplayName = TEXT("Other Conversation");
					TestFalse(TEXT("Descriptors with different DisplayName should not be equal"),
						Descriptor == DifferentDisplayName);
				});

			It("returns false when Labels content differs", [this]
				{
					FConversationDescriptor DifferentLabels = Descriptor;
					DifferentLabels.Labels[0] = TEXT("green");
					TestFalse(TEXT("Descriptors with different Labels content should not be equal"),
						Descriptor == DifferentLabels);
				});

			It("returns false when Labels size differs", [this]
				{
					FConversationDescriptor ExtraLabel = Descriptor;
					ExtraLabel.Labels.Add(TEXT("yellow"));
					TestFalse(TEXT("Descriptors with different Labels size should not be equal"),
						Descriptor == ExtraLabel);
				});

			It("returns false when CreatedAt differs", [this]
				{
					FConversationDescriptor DifferentCreatedAt = Descriptor;
					DifferentCreatedAt.CreatedAt = FDateTime(2000, 1, 2);
					TestFalse(TEXT("Descriptors with different CreatedAt should not be equal"),
						Descriptor == DifferentCreatedAt);
				});

			It("returns false when UpdatedAt differs", [this]
				{
					FConversationDescriptor DifferentUpdatedAt = Descriptor;
					DifferentUpdatedAt.UpdatedAt = FDateTime(2025, 1, 2);
					TestFalse(TEXT("Descriptors with different UpdatedAt should not be equal"),
						Descriptor == DifferentUpdatedAt);
				});
		});
}

BEGIN_DEFINE_SPEC(AIAssistantWebApiConversation, "AI.Assistant.WebApi.Conversation",
	AIAssistantTest::Flags)
	FConversationDescriptor Descriptor;
	FMessage AgentMessage;
	FMessage UserMessage;
	FConversation Conversation;
END_DEFINE_SPEC(AIAssistantWebApiConversation)

void AIAssistantWebApiConversation::Define()
{
	BeforeEach([this]
		{
			// Base descriptor
			Descriptor.ConversationId = MakeConversationId(1);
			Descriptor.DisplayName = TEXT("My Conversation");
			Descriptor.Labels = { TEXT("red") };
			Descriptor.CreatedAt = FDateTime(2000, 1, 1);
			Descriptor.UpdatedAt = FDateTime(2025, 1, 1);

			// Base messages
			AgentMessage = MakeAgentTextMessage(1, TEXT("Hello"));
			UserMessage = MakeUserTextMessage(TEXT("Hi"));

			// Base conversation
			Conversation.Descriptor = Descriptor;
			Conversation.Messages = { AgentMessage, UserMessage };
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FConversationDescriptor DescriptorSame = Descriptor;

					FConversation ConversationSame;
					ConversationSame.Descriptor = DescriptorSame;
					ConversationSame.Messages = {
						MakeAgentTextMessage(1, TEXT("Hello")),
						MakeUserTextMessage(TEXT("Hi")),
					};
					
					// Intentional self-compare in test.
					TestTrue(TEXT("Conversation should be equal to itself"),
						Conversation == Conversation); //-V501
					TestTrue(TEXT("Conversations with same descriptor and messages should be equal"),
						Conversation == ConversationSame);
				});

			It("returns false when the descriptor differs", [this]
				{
					FConversationDescriptor DifferentDescriptor = Descriptor;
					DifferentDescriptor.DisplayName = TEXT("Other Conversation");

					FConversation ConversationDifferentDescriptor;
					ConversationDifferentDescriptor.Descriptor = DifferentDescriptor;
					ConversationDifferentDescriptor.Messages = { AgentMessage, UserMessage };

					TestFalse(TEXT("Conversations with different descriptor should not be equal"),
						Conversation == ConversationDifferentDescriptor);
				});

			It("returns false when the message contents differ", [this]
				{
					FConversation ConversationDifferentMessages;
					ConversationDifferentMessages.Descriptor = Descriptor;
					ConversationDifferentMessages.Messages = {
						MakeAgentTextMessage(1, TEXT("Other text")),
						UserMessage
					};

					TestFalse(TEXT("Conversations with different message content should not be equal"),
						Conversation == ConversationDifferentMessages);
				});

			It("returns false when the number of messages differs", [this]
				{
					FConversation ConversationExtraMessage;
					ConversationExtraMessage.Descriptor = Descriptor;
					ConversationExtraMessage.Messages = {
						AgentMessage,
						UserMessage,
						MakeUserTextMessage(TEXT("Extra"))
					};

					TestFalse(TEXT("Conversations with different number of messages should not be equal"),
						Conversation == ConversationExtraMessage);
				});
		});
}

BEGIN_DEFINE_SPEC(AIAssistantWebApiAddMessageToConversationOptions,
	"AI.Assistant.WebApi.AddMessageToConversationOptions", AIAssistantTest::Flags)
	FAddMessageToConversationOptions Options;
END_DEFINE_SPEC(AIAssistantWebApiAddMessageToConversationOptions)

void AIAssistantWebApiAddMessageToConversationOptions::Define()
{
	BeforeEach([this]
		{
			// Base options
			Options.ConversationId = MakeConversationId(1);
			Options.Message = MakeAgentTextMessage(1, TEXT("Hello"));
		});

	Describe("Equality operator", [this]
		{
			It("returns true when the object is identical", [this]
				{
					FAddMessageToConversationOptions OptionsSame;
					OptionsSame.ConversationId = MakeConversationId(1);
					OptionsSame.Message = MakeAgentTextMessage(1, TEXT("Hello"));
					
					// Intentional self-compare in test.
					TestTrue(TEXT("Options should be equal to itself"), Options == Options); //-V501
					TestTrue(TEXT("Options with same ConversationId and Message should be equal"),
						Options == OptionsSame);
				});

			It("returns false when the ConversationId differs", [this]
				{
					FAddMessageToConversationOptions DifferentConversationId;
					DifferentConversationId.ConversationId = MakeConversationId(2);
					DifferentConversationId.Message = MakeAgentTextMessage(1, TEXT("Hello"));

					TestFalse(TEXT("Options with different ConversationId should not be equal"),
						Options == DifferentConversationId);
				});

			It("returns false when one ConversationId is set and the other is absent", [this]
				{
					FAddMessageToConversationOptions ConversationIdMissing;
					ConversationIdMissing.ConversationId.Reset();
					ConversationIdMissing.Message = MakeAgentTextMessage(1, TEXT("Hello"));

					TestFalse(TEXT("Options differing by presence/absence of ConversationId should not be equal"),
						Options == ConversationIdMissing);
				});

			It("returns false when the Message differs", [this]
				{
					FAddMessageToConversationOptions DifferentMessage;
					DifferentMessage.ConversationId = MakeConversationId(1);
					DifferentMessage.Message = MakeAgentTextMessage(1, TEXT("Other text"));

					TestFalse(TEXT("Options with different Message should not be equal"),
						Options == DifferentMessage);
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
