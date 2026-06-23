// Copyright Epic Games, Inc. All Rights Reserved.

#include "MessageBusInputDebugSession.h"

#include "MessageEndpointBuilder.h"
#include "Misc/App.h"

#define LOCTEXT_NAMESPACE "MessageBusInputDebugSession"

DEFINE_LOG_CATEGORY_STATIC(LogPlayerInputDebuggerUI, Log, All);

namespace UE::PlayerInputDebugger
{
	TSharedRef<IInputDebugSession> CreateMessageBusSession(
		const FPlayerInputDebuggerServicePong& InstanceInfo, const FMessageAddress& ServiceAddress)
	{
		return MakeShared<FMessageBusInputDebugSession>(InstanceInfo, ServiceAddress);
	}
}

FMessageBusInputDebugSession::FMessageBusInputDebugSession(const FPlayerInputDebuggerServicePong& InInstanceInfo, const FMessageAddress& InServiceAddress)
	: InstanceInfo(InInstanceInfo)
	, ServiceAddress(InServiceAddress)
{
	CapabilityFlags = InInstanceInfo.CapabilityFlags;
}

FMessageBusInputDebugSession::~FMessageBusInputDebugSession()
{
	Disconnect();
}

void FMessageBusInputDebugSession::Connect()
{
	check(IsInGameThread());

	if (Endpoint.IsValid())
	{
		return;
	}

	Endpoint = FMessageEndpoint::Builder(TEXT("FMessageBusInputDebugSession"))
		.Handling<FPlayerInputDebuggerSubscribeAck>(this, &FMessageBusInputDebugSession::HandleSubscribeAck)
		.Handling<FPlayerInputDebuggerEventBatch>(this, &FMessageBusInputDebugSession::HandleEventBatch)
		.Handling<FPlayerInputDebuggerDeviceSnapshot>(this, &FMessageBusInputDebugSession::HandleDeviceSnapshot)
		.Handling<FPlayerInputDebuggerEnhancedInputSnapshot>(this, &FMessageBusInputDebugSession::HandleEnhancedInputSnapshot)
		.Handling<FPlayerInputDebuggerGlobalSnapshot>(this, &FMessageBusInputDebugSession::HandleGlobalSnapshot)
		.Handling<FPlayerInputDebuggerPlayerControllerList>(this, &FMessageBusInputDebugSession::HandlePlayerControllerList)
		.Handling<FPlayerInputDebuggerCommandAck>(this, &FMessageBusInputDebugSession::HandleCommandAck)
		.ReceivingOnThread(ENamedThreads::GameThread);

	if (!Endpoint.IsValid())
	{
		LastError = TEXT("Failed to create a message endpoint (is messaging available?).");
		SetState(EInputDebugSessionState::Disconnected);
		return;
	}

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateSP(this, &FMessageBusInputDebugSession::Tick), 0.5f);

	LastReceiveTime = FPlatformTime::Seconds();
	SetState(EInputDebugSessionState::Connecting);
	SendSubscribeRequest();
}

void FMessageBusInputDebugSession::Disconnect()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	if (Endpoint.IsValid())
	{
		if (State == EInputDebugSessionState::Connected || State == EInputDebugSessionState::Connecting)
		{
			Endpoint->Send(FMessageEndpoint::MakeMessage<FPlayerInputDebuggerUnsubscribe>(), ServiceAddress);
		}
		FMessageEndpoint::SafeRelease(Endpoint);
	}

	if (State != EInputDebugSessionState::Disconnected)
	{
		SetState(EInputDebugSessionState::Disconnected);
	}
}

FText FMessageBusInputDebugSession::GetStatusText() const
{
	switch (State)
	{
	case EInputDebugSessionState::Connecting:
		return LOCTEXT("StatusConnecting", "Connecting...");
	case EInputDebugSessionState::Connected:
		return LOCTEXT("StatusConnected", "Connected");
	case EInputDebugSessionState::Lost:
		return LOCTEXT("StatusLost", "Connection lost — waiting for the instance to respond...");
	case EInputDebugSessionState::Disconnected:
	default:
		return LastError.IsEmpty()
			? LOCTEXT("StatusDisconnected", "Disconnected")
			: FText::Format(LOCTEXT("StatusDisconnectedErrorFmt", "Disconnected: {0}"), FText::FromString(LastError));
	}
}

void FMessageBusInputDebugSession::SetTargetPlayerController(int32 PlayerControllerId)
{
	if (TargetPlayerControllerId != PlayerControllerId)
	{
		TargetPlayerControllerId = PlayerControllerId;
		SendSubscriptionUpdate();
	}
}

void FMessageBusInputDebugSession::SetEventFilterFlags(uint32 InEventFilterFlags)
{
	if (EventFilterFlags != InEventFilterFlags)
	{
		EventFilterFlags = InEventFilterFlags;
		SendSubscriptionUpdate();
	}
}

void FMessageBusInputDebugSession::SetSimulatedDeviceDescriptor(int32 InputDeviceId, FName InputClassName, FName HardwareDeviceIdentifierName, bool bClear)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerSetSimulatedDeviceRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSetSimulatedDeviceRequest>();
		Request->CommandId                    = FGuid::NewGuid();
		Request->InputDeviceId                = InputDeviceId;
		Request->InputClassName               = InputClassName;
		Request->HardwareDeviceIdentifierName = HardwareDeviceIdentifierName;
		Request->bClear                       = bClear;
		Endpoint->Send(Request, ServiceAddress);
	}
}

void FMessageBusInputDebugSession::SetKeyProfile(int32 PlayerControllerId, const FString& ProfileId, bool bResetToDefault)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerSetKeyProfileRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSetKeyProfileRequest>();
		Request->CommandId          = FGuid::NewGuid();
		Request->PlayerControllerId = PlayerControllerId;
		Request->ProfileId          = ProfileId;
		Request->bResetToDefault    = bResetToDefault;
		Endpoint->Send(Request, ServiceAddress);
	}
}

void FMessageBusInputDebugSession::ExecuteConsoleCommand(const FString& Command)
{
	if (Endpoint.IsValid())
	{
		FPlayerInputDebuggerConsoleCommandRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerConsoleCommandRequest>();
		Request->CommandId = FGuid::NewGuid();
		Request->Command   = Command;
		Endpoint->Send(Request, ServiceAddress);
	}
}

/* Message handlers
 *****************************************************************************/

void FMessageBusInputDebugSession::HandleSubscribeAck(const FPlayerInputDebuggerSubscribeAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	if (!Message.bAccepted)
	{
		LastError = Message.Error;
		UE_LOG(LogPlayerInputDebuggerUI, Warning, TEXT("Subscription rejected by %s: %s"), *InstanceInfo.InstanceName, *Message.Error);
		Disconnect();
		return;
	}

	CapabilityFlags = Message.CapabilityFlags;
	PlayerControllers = Message.PlayerControllers;
	SetState(EInputDebugSessionState::Connected);
	PlayerControllersChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleEventBatch(const FPlayerInputDebuggerEventBatch& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	if (Message.DroppedEventCount > 0)
	{
		UE_LOG(LogPlayerInputDebuggerUI, Verbose, TEXT("Capture dropped %u events before batch %llu."), Message.DroppedEventCount, Message.BatchSerial);
	}
	LastEventBatchSerial = Message.BatchSerial;

	EventRecordsEvent.Broadcast(MakeArrayView(Message.Events));
}

void FMessageBusInputDebugSession::HandleDeviceSnapshot(const FPlayerInputDebuggerDeviceSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	DeviceSnapshot = Message;
	DevicesChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleEnhancedInputSnapshot(const FPlayerInputDebuggerEnhancedInputSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	EnhancedInputSnapshot = Message;
	EnhancedInputChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleGlobalSnapshot(const FPlayerInputDebuggerGlobalSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	GlobalSnapshot = Message;
	GlobalInfoChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandlePlayerControllerList(const FPlayerInputDebuggerPlayerControllerList& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();
	PlayerControllers = Message.PlayerControllers;
	PlayerControllersChangedEvent.Broadcast();
}

void FMessageBusInputDebugSession::HandleCommandAck(const FPlayerInputDebuggerCommandAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	NoteTraffic();

	// Successful commands are reflected by follow-up snapshots; failures only get logged.
	if (!Message.bSuccess)
	{
		UE_LOG(LogPlayerInputDebuggerUI, Warning, TEXT("Command %s failed on %s: %s"),
			*Message.CommandId.ToString(), *InstanceInfo.InstanceName, *Message.Error);
	}
}

/* Connection upkeep
 *****************************************************************************/

bool FMessageBusInputDebugSession::Tick(float DeltaTime)
{
	const double Now = FPlatformTime::Seconds();

	if (State == EInputDebugSessionState::Connected && (Now - LastReceiveTime) > TrafficTimeoutSeconds)
	{
		// Keep buffers — a frozen client is exactly what we may be debugging.
		SetState(EInputDebugSessionState::Lost);
	}

	if (Endpoint.IsValid())
	{
		if ((Now - LastHeartbeatSendTime) >= HeartbeatIntervalSeconds)
		{
			LastHeartbeatSendTime = Now;
			Endpoint->Send(FMessageEndpoint::MakeMessage<FPlayerInputDebuggerHeartbeat>(), ServiceAddress);
		}

		// While unacknowledged or lost, keep re-subscribing; the service treats it as an upsert.
		if ((State == EInputDebugSessionState::Connecting || State == EInputDebugSessionState::Lost)
			&& (Now - LastSubscribeSendTime) >= ResubscribeIntervalSeconds)
		{
			SendSubscribeRequest();
		}
	}

	return true;
}

void FMessageBusInputDebugSession::SetState(EInputDebugSessionState NewState)
{
	if (State != NewState)
	{
		State = NewState;
		StateChangedEvent.Broadcast();
	}
}

void FMessageBusInputDebugSession::SendSubscribeRequest()
{
	if (Endpoint.IsValid())
	{
		LastSubscribeSendTime = FPlatformTime::Seconds();

		FPlayerInputDebuggerSubscribeRequest* Request = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSubscribeRequest>();
		Request->ProtocolVersion          = UE::PlayerInputDebugger::ProtocolVersion;
		Request->TopicMask                = UE::PlayerInputDebugger::ETopic::All;
		Request->EventFilterFlags         = EventFilterFlags;
		Request->SnapshotRateHz           = SnapshotRateHz;
		Request->TargetPlayerControllerId = TargetPlayerControllerId;
		Endpoint->Send(Request, ServiceAddress);
	}
}

void FMessageBusInputDebugSession::SendSubscriptionUpdate()
{
	if (Endpoint.IsValid() && State != EInputDebugSessionState::Disconnected)
	{
		FPlayerInputDebuggerSubscriptionUpdate* Update = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSubscriptionUpdate>();
		Update->TopicMask                = UE::PlayerInputDebugger::ETopic::All;
		Update->EventFilterFlags         = EventFilterFlags;
		Update->SnapshotRateHz           = SnapshotRateHz;
		Update->TargetPlayerControllerId = TargetPlayerControllerId;
		Endpoint->Send(Update, ServiceAddress);
	}
}

void FMessageBusInputDebugSession::NoteTraffic()
{
	LastReceiveTime = FPlatformTime::Seconds();

	if (State == EInputDebugSessionState::Lost)
	{
		SetState(EInputDebugSessionState::Connected);
	}
}

#undef LOCTEXT_NAMESPACE
