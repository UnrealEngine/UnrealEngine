// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EngineServiceMessages.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IMessageBus.h"
#include "IMessageContext.h"
#include "IMessagingModule.h"
#include "MessageOrigin.h"
#include "MessageEndpoint.h"
#include "MessageEndpointBuilder.h"
#include "Misc/App.h"

namespace UE::EngineServiceTest::Private
{
	/** Set by the console commands the test asks the engine service to run. */
	static TAutoConsoleVariable<int32> CVarSentinel(
		TEXT("EngineService.Test.Sentinel"),
		0,
		TEXT("Written by the engine service automation test to see whether a requested console command ran."));

	static const double StepTimeoutSeconds = 10.0;

	/**
	 * Frames to wait after the refusal before checking that the command did not run. The engine service only queues a
	 * command on GEngine->DeferredCommands, which runs later in the engine tick.
	 */
	static const int32 DeferredCommandFrames = 3;

	/**
	 * A message context as a transport would hand it to the bus: it has no original context, the sender filled in every field,
	 * and the transport reports whether the peer address was loopback.
	 */
	class FTransportContext : public IMessageContext
	{
	public:

		FTransportContext(const FEngineServiceExecuteCommand& InMessage, const FMessageAddress& InSender, const FMessageAddress& InRecipient, bool bInReceivedOverLoopback)
			: Message(InMessage)
			, TypeInfo(FEngineServiceExecuteCommand::StaticStruct())
			, Sender(InSender)
			, Expiration(FDateTime::MaxValue())
			, TimeSent(FDateTime::UtcNow())
			, bReceivedOverLoopback(bInReceivedOverLoopback)
		{
			Recipients.Add(InRecipient);
		}

		//~ Begin IMessageContext interface
		virtual const TMap<FName, FString>& GetAnnotations() const override { return Annotations; }
		virtual TSharedPtr<IMessageAttachment, ESPMode::ThreadSafe> GetAttachment() const override { return nullptr; }
		virtual const FDateTime& GetExpiration() const override { return Expiration; }
		virtual const void* GetMessage() const override { return &Message; }
		virtual const TWeakObjectPtr<UScriptStruct>& GetMessageTypeInfo() const override { return TypeInfo; }
		virtual TSharedPtr<IMessageContext, ESPMode::ThreadSafe> GetOriginalContext() const override { return nullptr; }
		virtual const TArray<FMessageAddress>& GetRecipients() const override { return Recipients; }
		// A remote sender chooses the scope it writes. Process is the value that would look most local.
		virtual EMessageScope GetScope() const override { return EMessageScope::Process; }
		virtual EMessageFlags GetFlags() const override { return EMessageFlags::None; }
		virtual const FMessageAddress& GetSender() const override { return Sender; }
		virtual const FMessageAddress& GetForwarder() const override { return Sender; }
		virtual ENamedThreads::Type GetSenderThread() const override { return ENamedThreads::AnyThread; }
		virtual const FDateTime& GetTimeForwarded() const override { return TimeSent; }
		virtual const FDateTime& GetTimeSent() const override { return TimeSent; }
		virtual bool IsReceivedOverLoopback() const override { return bReceivedOverLoopback; }
		//~ End IMessageContext interface

	private:

		FEngineServiceExecuteCommand Message;
		TWeakObjectPtr<UScriptStruct> TypeInfo;
		FMessageAddress Sender;
		TArray<FMessageAddress> Recipients;
		TMap<FName, FString> Annotations;
		FDateTime Expiration;
		FDateTime TimeSent;
		bool bReceivedOverLoopback;
	};

	enum class EStep : uint8
	{
		FindEngineService,
		ExpectRefusal,
		ExpectLoopbackCommand,
		ExpectLocalCommand,
	};

	/** Shared between the test and its latent command. Only touched on the game thread. */
	struct FTestState
	{
		FAutomationTestBase* Test = nullptr;
		TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> Endpoint;
		FMessageAddress EngineServiceAddress;
		TArray<FString> Notifications;
		EStep Step = EStep::FindEngineService;
		double StepStartSeconds = 0.0;
		int32 FramesSinceRefusal = 0;

		/** Delivers a console command request to the engine service the way a transport bridge would. */
		bool ForwardAsTransport(const TCHAR* Command, bool bReceivedOverLoopback)
		{
			TSharedPtr<IMessageBus, ESPMode::ThreadSafe> Bus = IMessagingModule::Get().GetDefaultBus();
			if (!Bus.IsValid())
			{
				Test->AddError(TEXT("The default message bus is not available."));
				return false;
			}

			const FEngineServiceExecuteCommand Request(Command, FPlatformProcess::UserName(false));
			Bus->Forward(
				MakeShared<FTransportContext, ESPMode::ThreadSafe>(Request, Endpoint->GetAddress(), EngineServiceAddress, bReceivedOverLoopback),
				{ EngineServiceAddress },
				FTimespan::Zero(),
				Endpoint.ToSharedRef());
			return true;
		}

		~FTestState()
		{
			CVarSentinel->Set(0, ECVF_SetByConsole);
		}
	};

	DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FEngineServiceOriginCommand, TSharedRef<FTestState>, State);

	bool FEngineServiceOriginCommand::Update()
	{
		const double Now = FPlatformTime::Seconds();
		const bool bTimedOut = (Now - State->StepStartSeconds) > StepTimeoutSeconds;

		switch (State->Step)
		{
		case EStep::FindEngineService:
			if (State->EngineServiceAddress.IsValid())
			{
				// The same request a peer on another host would make, entering the bus the way a transport bridge delivers it.
				if (!State->ForwardAsTransport(TEXT("EngineService.Test.Sentinel 1"), false))
				{
					return true;
				}

				State->Step = EStep::ExpectRefusal;
				State->StepStartSeconds = Now;
			}
			else if (bTimedOut)
			{
				State->Test->AddError(TEXT("No engine service in this process answered a ping."));
				return true;
			}
			return false;

		case EStep::ExpectRefusal:
			if (State->Notifications.Num() > 0 && ++State->FramesSinceRefusal >= DeferredCommandFrames)
			{
				State->Test->TestEqual(TEXT("The forwarded request is refused with the remote-control notification"),
					State->Notifications[0], FString(TEXT("Remote control of this instance is disabled.")));
				State->Test->TestEqual(TEXT("The forwarded request's command did not run"), CVarSentinel.GetValueOnGameThread(), 0);

				// The same request from a process on this host, received over loopback, is acted on.
				if (!State->ForwardAsTransport(TEXT("EngineService.Test.Sentinel 3"), true))
				{
					return true;
				}

				State->Step = EStep::ExpectLoopbackCommand;
				State->StepStartSeconds = Now;
			}
			else if (bTimedOut)
			{
				State->Test->AddError(FString::Printf(
					TEXT("The forwarded request was not refused (sentinel is %d). This test expects an instance that has not opted in to remote control "
						"(-Messaging, -MessagingAllowRemoteControl, or bAllowRemoteControl under [Messaging])."),
					CVarSentinel.GetValueOnGameThread()));
				return true;
			}
			return false;

		case EStep::ExpectLoopbackCommand:
			if (CVarSentinel.GetValueOnGameThread() == 3)
			{
				State->Test->TestEqual(TEXT("The loopback request drew no further notification"), State->Notifications.Num(), 1);

				// The same request sent by a local endpoint is acted on.
				State->Endpoint->Send(
					FMessageEndpoint::MakeMessage<FEngineServiceExecuteCommand>(TEXT("EngineService.Test.Sentinel 2"), FPlatformProcess::UserName(false)),
					State->EngineServiceAddress);

				State->Step = EStep::ExpectLocalCommand;
				State->StepStartSeconds = Now;
			}
			else if (bTimedOut)
			{
				State->Test->AddError(FString::Printf(TEXT("The loopback request's command did not run (sentinel is %d, %d notifications)."),
					CVarSentinel.GetValueOnGameThread(), State->Notifications.Num()));
				return true;
			}
			return false;

		case EStep::ExpectLocalCommand:
			if (CVarSentinel.GetValueOnGameThread() == 2)
			{
				State->Test->TestEqual(TEXT("The local request drew no further notification"), State->Notifications.Num(), 1);
				return true;
			}
			else if (bTimedOut)
			{
				State->Test->AddError(FString::Printf(TEXT("The local request's command did not run (sentinel is %d, %d notifications)."),
					CVarSentinel.GetValueOnGameThread(), State->Notifications.Num()));
				return true;
			}
			return false;
		}

		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEngineServiceRequestOriginTest, "System.Engine.EngineService.RequestOrigin", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FEngineServiceRequestOriginTest::RunTest(const FString& Parameters)
{
	using namespace UE::EngineServiceTest::Private;

	if (UE::Messaging::IsRemoteControlAllowed())
	{
		AddInfo(TEXT("Skipped: this process opted in to remote control (-Messaging, -MessagingAllowRemoteControl, or bAllowRemoteControl under [Messaging]), so forwarded requests are accepted by design."));
		return true;
	}

	// Only the first refusal in a process is logged as a Warning, so it may or may not appear in this run.
	AddExpectedMessage(TEXT("Refused a"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

	TSharedRef<FTestState> State = MakeShared<FTestState>();
	State->Test = this;
	State->StepStartSeconds = FPlatformTime::Seconds();
	CVarSentinel->Set(0, ECVF_SetByConsole);

	// The handlers hold the state weakly: the endpoint can outlive the latent command by a message or two.
	TWeakPtr<FTestState> WeakState = State;
	State->Endpoint = FMessageEndpoint::Builder("EngineServiceRequestOriginTest")
		.Handling<FEngineServicePong>([WeakState](const FEngineServicePong& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
		{
			TSharedPtr<FTestState> Pinned = WeakState.Pin();
			if (Pinned.IsValid() && Message.InstanceId == FApp::GetInstanceId())
			{
				Pinned->EngineServiceAddress = Context->GetSender();
			}
		})
		.Handling<FEngineServiceNotification>([WeakState](const FEngineServiceNotification& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
		{
			if (TSharedPtr<FTestState> Pinned = WeakState.Pin())
			{
				Pinned->Notifications.Add(Message.Text);
			}
		})
		.ReceivingOnThread(ENamedThreads::GameThread);

	if (!TestTrue(TEXT("The test endpoint was created"), State->Endpoint.IsValid()))
	{
		return false;
	}

	// Process scope keeps the ping away from other instances on the network.
	State->Endpoint->Publish(FMessageEndpoint::MakeMessage<FEngineServicePing>(), EMessageScope::Process);

	ADD_LATENT_AUTOMATION_COMMAND(FEngineServiceOriginCommand(State));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
