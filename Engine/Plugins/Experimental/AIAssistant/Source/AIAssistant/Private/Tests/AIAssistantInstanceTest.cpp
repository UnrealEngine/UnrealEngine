// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"
#include "UObject/StrongObjectPtr.h"

#include "AIAssistantConversationId.h"
#include "AIAssistantInstance.h"
#include "AIAssistantInstanceState.h"
#include "AIAssistantMessageUtils.h"
#include "AIAssistantTextMessage.h"
#include "AIAssistantTypes.h"
#include "AIAssistantWebApi.h"
#include "AIAssistantWebApplication.h"
#include "Tests/AIAssistantTestFlags.h"
#include "Tests/AIAssistantTestObject.h"

#include "ToolsetRegistry/ToolCallAsyncResultString.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	class FAIAssistantInstanceAccessor
	{
	public:
		static void Bind(
			UAIAssistantInstance& Instance, FSimpleMulticastDelegate& UnbindDelegate)
		{
			Instance.Bind(UnbindDelegate);
		}

		static void BindToWebApplication(
			UAIAssistantInstance& Instance, TSharedRef<FWebApplication> NewWebApplication)
		{
			Instance.BindToWebApplication(MoveTemp(NewWebApplication));
		}

		static FAIAssistantInstanceState& GetState(UAIAssistantInstance& Instance)
		{
			return Instance.GetState();
		}
	};

	// Overrides the virtual methods UAIAssistantInstance calls so tests can drive
	// messaging, generation events, and conversation fetches without a web API layer.
	class FFakeWebApplication : public FWebApplication
	{
	public:
		FFakeWebApplication()
			: FWebApplication([]() -> TSharedPtr<FWebApi> { return nullptr; })
		{}
		virtual ~FFakeWebApplication() override = default;

		TArray<FAddMessageToConversationOptions> AddedMessages;
		TOptional<FConversationId> LastGetConversationId;

		// Conversation that GetConversation() will resolve with (default: empty).
		FConversation GetConversationReturn;
		// ID that AddUserMessageToConversation resolves with when NewConversation is true.
		FString MintedConversationId = TEXT("minted-id");
		// When set, AddUserMessageToConversation returns this promise's future instead
		// of resolving immediately, letting tests drive async edges.
		TSharedPtr<TPromise<TValueOrError<FConversationId, FString>>> PendingAddPromise;

		virtual TFuture<TValueOrError<FConversation, FString>> GetConversation(
			const TOptional<FConversationId>& InConversationId) override
		{
			LastGetConversationId = InConversationId;
			TPromise<TValueOrError<FConversation, FString>> Promise;
			Promise.SetValue(MakeValue(GetConversationReturn));
			return Promise.GetFuture();
		}

		virtual TFuture<TValueOrError<FConversationId, FString>> AddUserMessageToConversation(
			FAddMessageToConversationOptions&& Options) override
		{
			FConversationId ResolveTo = Options.NewConversation
				? MakeConversationId(MintedConversationId)
				: Options.ConversationId.Get(FConversationId{});
			AddedMessages.Add(MoveTemp(Options));
			if (PendingAddPromise.IsValid())
			{
				return PendingAddPromise->GetFuture();
			}
			TPromise<TValueOrError<FConversationId, FString>> Promise;
			Promise.SetValue(MakeValue(MoveTemp(ResolveTo)));
			return Promise.GetFuture();
		}

		void FireConversationUpdate(
			const FConversationId& ConvId, EAIAssistantConversationUpdateType UpdateType)
		{
			FConversationUpdateEvent Event;
			Event.ConversationId = ConvId;
			Event.UpdateType = UpdateType;
			OnConversationUpdated.Broadcast(*this, Event);
		}
	};

	// Helper: build an FConversation modeling the realistic shape of a
	// user prompt followed by the agent's text reply. ExtractLatestAgentText
	// returns unset when no preceding user message exists, so tests that drive
	// the reply path must always include one.
	static FConversation MakeAgentReplyConversation(const FString& AgentText)
	{
		FConversation Conv;

		FMessage UserMessage;
		UserMessage.MessageRole = EMessageRole::User;
		{
			FMessageContent UserContent;
			UserContent.ContentType = EMessageContentType::Text;
			FTextMessageContent UserText;
			UserText.Text = TEXT("user prompt");
			UserContent.Content.Set<FTextMessageContent>(MoveTemp(UserText));
			UserMessage.MessageContent.Add(MoveTemp(UserContent));
		}
		Conv.Messages.Add(MoveTemp(UserMessage));

		FMessage AgentMessage;
		AgentMessage.MessageRole = EMessageRole::Agent;
		{
			FMessageContent Content;
			Content.ContentType = EMessageContentType::Text;
			FTextMessageContent Text;
			Text.Text = AgentText;
			Content.Content.Set<FTextMessageContent>(MoveTemp(Text));
			AgentMessage.MessageContent.Add(MoveTemp(Content));
		}
		Conv.Messages.Add(MoveTemp(AgentMessage));

		return Conv;
	}
}

namespace UE::AIAssistant
{
	BEGIN_DEFINE_SPEC(
		FAssistantInstanceTest,
		"AIAssistant.Assistant.Instance",
		AIAssistantTest::Flags)

		TSharedPtr<FFakeWebApplication> FakeWebApp;
		TSharedPtr<FAIAssistantInstanceState> State;

	END_DEFINE_SPEC(FAssistantInstanceTest)

	void FAssistantInstanceTest::Define()
	{
		BeforeEach([this]()
		{
			FakeWebApp = MakeShared<FFakeWebApplication>();
			State = MakeShared<FAIAssistantInstanceState>(/*Owner=*/nullptr);
			State->Subscribe(*FakeWebApp);
		});

		AfterEach([this]()
		{
			State.Reset();
			FakeWebApp.Reset();
		});

		Describe(TEXT("SendTextMessage"), [this]()
		{
			It(TEXT("with an empty ConversationId should set NewConversation"), [this]()
			{
				State->SendTextMessage(TEXT(""), TEXT("Hello"), TEXT(""));

				if (!TestEqual(TEXT("MessageAdded"), FakeWebApp->AddedMessages.Num(), 1)) return;
				(void)TestTrue(
					TEXT("NewConversation"), *FakeWebApp->AddedMessages[0].NewConversation);
				(void)TestFalse(
					TEXT("ConversationIdNotSet"),
					FakeWebApp->AddedMessages[0].ConversationId.IsSet());
			});

			It(TEXT("with a ConversationId should route it through Options"), [this]()
			{
				State->SendTextMessage(TEXT("conv-existing"), TEXT("Hello"), TEXT(""));

				if (!TestEqual(TEXT("MessageAdded"), FakeWebApp->AddedMessages.Num(), 1)) return;
				(void)TestFalse(
					TEXT("NewConversation"), FakeWebApp->AddedMessages[0].NewConversation.IsSet());
				if (!TestTrue(
					TEXT("ConversationIdSet"),
					FakeWebApp->AddedMessages[0].ConversationId.IsSet())) return;
				(void)TestEqual(
					TEXT("ConversationIdValue"),
					FakeWebApp->AddedMessages[0].ConversationId->Id,
					TEXT("conv-existing"));
			});

			It(TEXT("should resolve with the minted ID for a new conversation"), [this]()
			{
				FakeWebApp->MintedConversationId = TEXT("minted-001");
				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessage(TEXT(""), TEXT("Hello"), TEXT(""));

				if (!TestTrue(TEXT("ResultObject"), Result.IsValid())) return;
				if (!TestTrue(TEXT("IsComplete"), Result->bIsComplete)) return;
				(void)TestEqual(TEXT("Error"), Result->Error, FString());
				(void)TestEqual(TEXT("Id"), Result->Value, TEXT("minted-001"));
			});

			It(TEXT("should resolve with the supplied ID for an existing conversation"), [this]()
			{
				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessage(TEXT("conv-supplied"), TEXT("Hi"), TEXT(""));

				if (!TestTrue(TEXT("IsComplete"), Result->bIsComplete)) return;
				(void)TestEqual(TEXT("Id"), Result->Value, TEXT("conv-supplied"));
			});
		});

		Describe(TEXT("SendTextMessageAndGetReply"), [this]()
		{
			It(TEXT("should send the message and remain pending until generation completes"),
				[this]()
			{
				FakeWebApp->MintedConversationId = TEXT("conv-stmagr-001");
				FakeWebApp->GetConversationReturn =
					MakeAgentReplyConversation(TEXT("Hi from agent"));

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessageAndGetReply(
						TEXT(""), TEXT("ping"), TEXT(""));

				(void)TestFalse(TEXT("PendingBeforeBroadcast"), Result->bIsComplete);
				(void)TestEqual(TEXT("MessageSent"), FakeWebApp->AddedMessages.Num(), 1);

				// Drain by firing a Complete event so the session resolves
				// rather than outliving the test.
				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-stmagr-001")),
					EAIAssistantConversationUpdateType::Complete);
			});

			It(TEXT("should resolve with the latest agent text after generation completes"),
				[this]()
			{
				FakeWebApp->MintedConversationId = TEXT("conv-stmagr-002");
				FakeWebApp->GetConversationReturn =
					MakeAgentReplyConversation(TEXT("Hi from agent"));

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessageAndGetReply(
						TEXT(""), TEXT("ping"), TEXT(""));

				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-stmagr-002")),
					EAIAssistantConversationUpdateType::Complete);

				if (!TestTrue(TEXT("IsComplete"), Result->bIsComplete)) return;
				(void)TestEqual(TEXT("NoError"), Result->Error, FString());
				FSendTextMessageReply Parsed;
				if (!TestTrue(TEXT("ResultParses"), Parsed.FromJson(Result->Value))) return;
				(void)TestEqual(
					TEXT("ConversationId"), Parsed.ConversationId, TEXT("conv-stmagr-002"));
				(void)TestEqual(TEXT("Reply"), Parsed.Reply, TEXT("Hi from agent"));
			});

			It(TEXT("should resolve with error when generation is stopped before reply"), [this]()
			{
				FakeWebApp->MintedConversationId = TEXT("conv-stmagr-stop");

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessageAndGetReply(
						TEXT(""), TEXT("ping"), TEXT(""));

				(void)TestFalse(TEXT("PendingBeforeStop"), Result->bIsComplete);

				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-stmagr-stop")),
					EAIAssistantConversationUpdateType::Stopped);

				if (!TestTrue(TEXT("IsComplete"), Result->bIsComplete)) return;
				(void)TestFalse(TEXT("HasError"), Result->Error.IsEmpty());
			});

			It(TEXT("should resolve with error when Stopped fires before the send resolves "
				"for an existing conversation"), [this]()
			{
				FakeWebApp->PendingAddPromise =
					MakeShared<TPromise<TValueOrError<FConversationId, FString>>>();

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessageAndGetReply(
						TEXT("conv-existing-stop"), TEXT("ping"), TEXT(""));

				(void)TestFalse(TEXT("PendingBeforeStop"), Result->bIsComplete);

				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-existing-stop")),
					EAIAssistantConversationUpdateType::Stopped);

				if (!TestTrue(TEXT("IsCompleteAfterStop"), Result->bIsComplete)) return;
				(void)TestFalse(TEXT("HasError"), Result->Error.IsEmpty());

				FakeWebApp->PendingAddPromise->SetValue(
					MakeValue(MakeConversationId(TEXT("conv-existing-stop"))));
			});

			It(TEXT("should keep waiting on a tool-call round that has no agent text yet"), [this]()
			{
				// First GetConversation returns an empty conversation (no agent text yet),
				// modeling a tool-call-only round. The second Complete event supplies a
				// conversation with an actual reply.
				FakeWebApp->MintedConversationId = TEXT("conv-stmagr-tool-001");
				FakeWebApp->GetConversationReturn = FConversation{};

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessageAndGetReply(
						TEXT(""), TEXT("call a tool"), TEXT(""));

				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-stmagr-tool-001")),
					EAIAssistantConversationUpdateType::Complete);
				(void)TestFalse(TEXT("StillPendingAfterToolRound"), Result->bIsComplete);

				FakeWebApp->GetConversationReturn =
					MakeAgentReplyConversation(TEXT("Done"));
				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-stmagr-tool-001")),
					EAIAssistantConversationUpdateType::Complete);

				if (!TestTrue(TEXT("IsComplete"), Result->bIsComplete)) return;
				(void)TestEqual(TEXT("NoError"), Result->Error, FString());
				FSendTextMessageReply Parsed;
				if (!TestTrue(TEXT("ResultParses"), Parsed.FromJson(Result->Value))) return;
				(void)TestEqual(
					TEXT("ConversationId"), Parsed.ConversationId, TEXT("conv-stmagr-tool-001"));
				(void)TestEqual(TEXT("Reply"), Parsed.Reply, TEXT("Done"));
			});

			It(TEXT("should ignore generation events for other conversations"), [this]()
			{
				FakeWebApp->MintedConversationId = TEXT("conv-mine");
				FakeWebApp->GetConversationReturn =
					MakeAgentReplyConversation(TEXT("Mine"));

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessageAndGetReply(
						TEXT(""), TEXT("ping"), TEXT(""));

				// A foreign conversation completes, should not affect us.
				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-other")),
					EAIAssistantConversationUpdateType::Complete);
				(void)TestFalse(TEXT("StillPending"), Result->bIsComplete);

				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-mine")),
					EAIAssistantConversationUpdateType::Complete);
				(void)TestTrue(TEXT("IsComplete"), Result->bIsComplete);
			});

			It(TEXT("should resolve in-flight sessions with shutdown error on State destruction"),
				[this]()
			{
				FakeWebApp->MintedConversationId = TEXT("conv-shutdown");

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->SendTextMessageAndGetReply(
						TEXT(""), TEXT("ping"), TEXT(""));

				(void)TestFalse(TEXT("PendingBeforeShutdown"), Result->bIsComplete);

				// Destroy State: dtor must drain the in-flight session with an error.
				State.Reset();

				if (!TestTrue(TEXT("IsCompleteAfterShutdown"), Result->bIsComplete)) return;
				(void)TestFalse(TEXT("HasError"), Result->Error.IsEmpty());
			});
		});

		Describe(TEXT("GetConversationJson"), [this]()
		{
			It(TEXT("should serialize the conversation to JSON"), [this]()
			{
				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					State->GetConversationJson(TEXT("conv-json-001"));

				if (!TestTrue(TEXT("IsComplete"), Result->bIsComplete)) return;
				(void)TestEqual(TEXT("NoError"), Result->Error, FString());
				(void)TestFalse(TEXT("JsonNotEmpty"), Result->Value.IsEmpty());
			});

			It(TEXT("should pass the requested ID through to GetConversation"), [this]()
			{
				State->GetConversationJson(TEXT("conv-id-passed"));

				if (!TestTrue(TEXT("CalledWithId"),
					FakeWebApp->LastGetConversationId.IsSet())) return;
				(void)TestEqual(
					TEXT("Id"),
					FakeWebApp->LastGetConversationId->Id,
					TEXT("conv-id-passed"));
			});

			It(TEXT("should pass an unset ID when called with empty string"), [this]()
			{
				State->GetConversationJson(TEXT(""));

				(void)TestFalse(
					TEXT("IdUnset"), FakeWebApp->LastGetConversationId.IsSet());
			});
		});

		// Exercise FAIAssistantInstanceState's forwarding lambda directly. The constructor
		// subscribes to FWebApplication::OnConversationUpdated; events received
		// are rebroadcast as (ConversationId, UpdateType) on the Owner's
		// BlueprintAssignable delegate. The subscription is severed when the
		// FWebApplication owning the multicast is destroyed.
		Describe(TEXT("OnConversationUpdated forwarding"), [this]()
		{
			It(TEXT("should forward each update event with conversation ID and type"),
				[this]()
			{
				TStrongObjectPtr<UAIAssistantInstance> Instance(
					NewObject<UAIAssistantInstance>());
				TStrongObjectPtr<UAIAssistantTestObject> Listener(
					NewObject<UAIAssistantTestObject>());
				Instance->OnConversationUpdated.AddDynamic(
					Listener.Get(), &UAIAssistantTestObject::ReceiveConversationUpdate);

				State->SetOwner(Instance.Get());

				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-fwd-001")),
					EAIAssistantConversationUpdateType::Started);
				FakeWebApp->FireConversationUpdate(
					MakeConversationId(TEXT("conv-fwd-001")),
					EAIAssistantConversationUpdateType::Complete);

				if (!TestEqual(
					TEXT("ReceivedCount"),
					Listener->ReceivedConversationUpdates.Num(), 2)) return;
				(void)TestEqual(
					TEXT("FirstId"),
					Listener->ReceivedConversationUpdates[0].ConversationId,
					TEXT("conv-fwd-001"));
				(void)TestEqual(
					TEXT("FirstType"),
					Listener->ReceivedConversationUpdates[0].UpdateType,
					EAIAssistantConversationUpdateType::Started);
				(void)TestEqual(
					TEXT("SecondType"),
					Listener->ReceivedConversationUpdates[1].UpdateType,
					EAIAssistantConversationUpdateType::Complete);
			});

		});

		// Exercise UAIAssistantInstance::Bind / Unbind by injecting a local
		// FSimpleMulticastDelegate in place of FCoreDelegates::OnPreExit. This
		// is the production wiring for letting OnPreExit drain in-flight work
		// before engine teardown; broadcasting a local delegate lets the same
		// flow run in a unit test without side-effecting the real OnPreExit.
		Describe(TEXT("UAIAssistantInstance Bind/Unbind"), [this]()
		{
			It(TEXT("should drain in-flight sessions when UnbindDelegate broadcasts"),
				[this]()
			{
				TStrongObjectPtr<UAIAssistantInstance> Instance(
					NewObject<UAIAssistantInstance>());
				FSimpleMulticastDelegate UnbindDelegate;
				FAIAssistantInstanceAccessor::Bind(*Instance, UnbindDelegate);
				FAIAssistantInstanceAccessor::BindToWebApplication(
					*Instance, FakeWebApp.ToSharedRef());

				FakeWebApp->MintedConversationId = TEXT("conv-unbind-001");

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					FAIAssistantInstanceAccessor::GetState(*Instance).SendTextMessageAndGetReply(
						TEXT(""), TEXT("ping"), TEXT(""));

				(void)TestFalse(TEXT("PendingBeforeUnbind"), Result->bIsComplete);

				UnbindDelegate.Broadcast();

				if (!TestTrue(TEXT("IsCompleteAfterUnbind"), Result->bIsComplete)) return;
				(void)TestFalse(TEXT("HasError"), Result->Error.IsEmpty());
			});

			It(TEXT("should drain in-flight sessions when the bound WebApplication is destroyed"),
				[this]()
			{
				TStrongObjectPtr<UAIAssistantInstance> Instance(
					NewObject<UAIAssistantInstance>());
				FSimpleMulticastDelegate UnbindDelegate;
				FAIAssistantInstanceAccessor::Bind(*Instance, UnbindDelegate);

				TSharedPtr<FFakeWebApplication> EphemeralWebApp =
					MakeShared<FFakeWebApplication>();
				FAIAssistantInstanceAccessor::BindToWebApplication(
					*Instance, EphemeralWebApp.ToSharedRef());

				EphemeralWebApp->MintedConversationId = TEXT("conv-webapp-shutdown");

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					FAIAssistantInstanceAccessor::GetState(*Instance).SendTextMessageAndGetReply(
						TEXT(""), TEXT("ping"), TEXT(""));

				(void)TestFalse(TEXT("PendingBeforeShutdown"), Result->bIsComplete);

				// Destroying the WebApplication broadcasts OnShutdown, which the
				// instance's HandleBoundWebApplicationShutdown subscriber drains.
				EphemeralWebApp.Reset();

				if (!TestTrue(TEXT("IsCompleteAfterShutdown"), Result->bIsComplete)) return;
				(void)TestFalse(TEXT("HasError"), Result->Error.IsEmpty());

				// Follow-on Unbind() must be safe even though the OnShutdown
				// delegate it was subscribed to is gone.
				UnbindDelegate.Broadcast();
			});

			It(TEXT("should be no-op when the same WebApplication is rebound"), [this]()
			{
				TStrongObjectPtr<UAIAssistantInstance> Instance(
					NewObject<UAIAssistantInstance>());
				FSimpleMulticastDelegate UnbindDelegate;
				FAIAssistantInstanceAccessor::Bind(*Instance, UnbindDelegate);
				FAIAssistantInstanceAccessor::BindToWebApplication(
					*Instance, FakeWebApp.ToSharedRef());

				FakeWebApp->MintedConversationId = TEXT("conv-rebind");

				TStrongObjectPtr<UToolCallAsyncResultString> Result =
					FAIAssistantInstanceAccessor::GetState(*Instance).SendTextMessageAndGetReply(
						TEXT(""), TEXT("ping"), TEXT(""));

				// Rebinding to the same WebApplication must not drain pending sessions.
				FAIAssistantInstanceAccessor::BindToWebApplication(
					*Instance, FakeWebApp.ToSharedRef());

				(void)TestFalse(TEXT("StillPending"), Result->bIsComplete);

				UnbindDelegate.Broadcast();
			});
		});
	}
}

#endif  // WITH_DEV_AUTOMATION_TESTS
