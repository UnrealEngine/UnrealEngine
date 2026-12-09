// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputDebugCaptureService.h"

#include "Debugging/SlateDebugging.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/InputDeviceSubsystem.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/InputDeviceRegistry.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformProperties.h"
#include "InputDebugEnhancedInputCommands.h"
#include "InputDebugEventCollector.h"
#include "InputDebugSnapshotBuilder.h"
#include "MessageEndpointBuilder.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "UserSettings/EnhancedInputUserSettings.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayerInputDebugger, Log, All);

namespace UE::PlayerInputDebugger::Private
{
	// Capture-side event filtering shared by the enqueue fast path (union of all
	// subscriber flags) and the per-subscriber batch flush.
	static bool PassesEventFilter(const FInputDebugEventRecord& Record, uint32 EventFilterFlags, uint32 ToolFeatureFlags)
	{
		if (!(ToolFeatureFlags & EToolFeature::SlateRoutingSources)
			&& (Record.Source == EInputDebugEventSource::SlateFocus
				|| Record.Source == EInputDebugEventSource::SlateNavigation
				|| Record.Source == EInputDebugEventSource::SlateCursor))
		{
			return false;
		}

		if (!(EventFilterFlags & EEventFilter::IncludeMouseFocusEvents)
			&& (Record.Source == EInputDebugEventSource::Slate || Record.Source == EInputDebugEventSource::SlatePreProcess)
			&& (Record.SlateEventTypeOrdinal == static_cast<uint8>(ESlateDebuggingInputEvent::MouseEnter)
				|| Record.SlateEventTypeOrdinal == static_cast<uint8>(ESlateDebuggingInputEvent::MouseLeave)))
		{
			return false;
		}

		if (!(EventFilterFlags & EEventFilter::IncludeCursorEvents)
			&& Record.Source == EInputDebugEventSource::SlateCursor)
		{
			return false;
		}

		// Legacy (non-Enhanced-Input) bindings fire every tick with zero values while unpressed.
		if (!(EventFilterFlags & EEventFilter::IncludeZeroValueLegacyEvents)
			&& Record.Source == EInputDebugEventSource::Player
			&& Record.ActionAssetPath.IsNull()
			&& Record.InputValue.IsNearlyZero())
		{
			return false;
		}

		return true;
	}
}

FInputDebugCaptureService::~FInputDebugCaptureService()
{
	Shutdown();
}

void FInputDebugCaptureService::Initialize()
{
	check(IsInGameThread());

	Endpoint = FMessageEndpoint::Builder(TEXT("FInputDebugCaptureService"))
		.Handling<FPlayerInputDebuggerServicePing>(this, &FInputDebugCaptureService::HandlePing)
		.Handling<FPlayerInputDebuggerSubscribeRequest>(this, &FInputDebugCaptureService::HandleSubscribe)
		.Handling<FPlayerInputDebuggerSubscriptionUpdate>(this, &FInputDebugCaptureService::HandleSubscriptionUpdate)
		.Handling<FPlayerInputDebuggerUnsubscribe>(this, &FInputDebugCaptureService::HandleUnsubscribe)
		.Handling<FPlayerInputDebuggerHeartbeat>(this, &FInputDebugCaptureService::HandleHeartbeat)
		.Handling<FPlayerInputDebuggerSetSimulatedDeviceRequest>(this, &FInputDebugCaptureService::HandleSetSimulatedDevice)
		.Handling<FPlayerInputDebuggerSetKeyProfileRequest>(this, &FInputDebugCaptureService::HandleSetKeyProfile)
		.Handling<FPlayerInputDebuggerConsoleCommandRequest>(this, &FInputDebugCaptureService::HandleConsoleCommand)
		.Handling<FPlayerInputDebuggerEnhancedInputCommandRequest>(this, &FInputDebugCaptureService::HandleEnhancedInputCommand)
		.NotificationHandling(FOnBusNotification::CreateRaw(this, &FInputDebugCaptureService::HandleBusNotification))
		.ReceivingOnThread(ENamedThreads::GameThread);

	if (Endpoint.IsValid())
	{
		Endpoint->Subscribe<FPlayerInputDebuggerServicePing>();
		UE_LOGF(LogPlayerInputDebugger, Log, "Player Input Debugger capture service listening (instance %ls).",
			*FApp::GetInstanceId().ToString());
	}
	else
	{
		UE_LOGF(LogPlayerInputDebugger, Warning, "Player Input Debugger capture service failed to create a message endpoint.");
	}
}

void FInputDebugCaptureService::Shutdown()
{
	if (bActive)
	{
		Deactivate();
	}

	if (Endpoint.IsValid())
	{
		FMessageEndpoint::SafeRelease(Endpoint);
	}

	Subscribers.Reset();
}

/* Message handlers
 *****************************************************************************/

void FInputDebugCaptureService::HandlePing(const FPlayerInputDebuggerServicePing& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!Endpoint.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerServicePong* Pong = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerServicePong>();
	Pong->ProtocolVersion    = UE::PlayerInputDebugger::ProtocolVersion;
	Pong->InstanceId         = FApp::GetInstanceId();
	Pong->SessionId          = FApp::GetSessionId();
	Pong->InstanceName       = FApp::GetInstanceName();
	Pong->SessionName        = FApp::GetSessionName();
	Pong->ProjectName        = FApp::GetProjectName();
	Pong->DeviceName         = FPlatformProcess::ComputerName();
	Pong->PlatformName       = FPlatformProperties::IniPlatformName();
	Pong->BuildConfiguration = LexToString(FApp::GetBuildConfiguration());
	Pong->bIsEditor          = GIsEditor;
	Pong->EngineVersion      = static_cast<int32>(FEngineVersion::Current().GetChangelist());
	Pong->CapabilityFlags    = GetCapabilityFlags();

	TArray<FInputDebugPlayerControllerInfo> Controllers;
	UE::PlayerInputDebugger::BuildPlayerControllerList(Controllers);
	Pong->NumPlayerControllers = Controllers.Num();

	Endpoint->Send(Pong, Context->GetSender());
}

void FInputDebugCaptureService::HandleSubscribe(const FPlayerInputDebuggerSubscribeRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!Endpoint.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerSubscribeAck* Ack = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerSubscribeAck>();

	if (Message.ProtocolVersion != UE::PlayerInputDebugger::ProtocolVersion)
	{
		Ack->bAccepted = false;
		Ack->Error = FString::Printf(TEXT("Protocol version mismatch: tool is %u, instance is %u."),
			Message.ProtocolVersion, UE::PlayerInputDebugger::ProtocolVersion);
		Endpoint->Send(Ack, Context->GetSender());
		return;
	}

	FSubscriberState* Subscriber = FindSubscriber(Context->GetSender());
	if (!Subscriber)
	{
		Subscriber = &Subscribers.AddDefaulted_GetRef();
		Subscriber->Address = Context->GetSender();
		UE_LOGF(LogPlayerInputDebugger, Log, "Debugger tool subscribed: %ls", *Context->GetSender().ToString());
	}

	Subscriber->TopicMask                = Message.TopicMask;
	Subscriber->EventFilterFlags         = Message.EventFilterFlags;
	Subscriber->SnapshotRateHz           = Message.SnapshotRateHz;
	Subscriber->TargetPlayerControllerId = Message.TargetPlayerControllerId;
	Subscriber->ToolFeatureFlags         = Message.ToolFeatureFlags;
	Subscriber->LastHeartbeatTime        = FPlatformTime::Seconds();

	if (!bActive)
	{
		Activate();
	}

	RecomputeSubscriberUnion();

	// Snapshots flow on the next tick; the device list and PC list refresh for everyone.
	bDeviceSnapshotDirty = true;
	bPlayerControllerListDirty = true;

	Ack->bAccepted = true;
	Ack->CapabilityFlags = GetCapabilityFlags();
	UE::PlayerInputDebugger::BuildPlayerControllerList(Ack->PlayerControllers);
	Endpoint->Send(Ack, Context->GetSender());
}

void FInputDebugCaptureService::HandleSubscriptionUpdate(const FPlayerInputDebuggerSubscriptionUpdate& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (FSubscriberState* Subscriber = FindSubscriber(Context->GetSender()))
	{
		Subscriber->TopicMask                = Message.TopicMask;
		Subscriber->EventFilterFlags         = Message.EventFilterFlags;
		Subscriber->SnapshotRateHz           = Message.SnapshotRateHz;
		Subscriber->TargetPlayerControllerId = Message.TargetPlayerControllerId;
		Subscriber->LastHeartbeatTime        = FPlatformTime::Seconds();

		// Force fresh snapshots for the (possibly) new target.
		Subscriber->LastEnhancedInputHash = 0;
		Subscriber->LastGlobalHash = 0;
		Subscriber->LastEnhancedInputSendTime = 0.0;
		Subscriber->LastGlobalSendTime = 0.0;

		RecomputeSubscriberUnion();
	}
}

void FInputDebugCaptureService::HandleUnsubscribe(const FPlayerInputDebuggerUnsubscribe& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	RemoveSubscriber(Context->GetSender());
}

void FInputDebugCaptureService::HandleHeartbeat(const FPlayerInputDebuggerHeartbeat& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (FSubscriberState* Subscriber = FindSubscriber(Context->GetSender()))
	{
		Subscriber->LastHeartbeatTime = FPlatformTime::Seconds();
	}
}

void FInputDebugCaptureService::HandleSetSimulatedDevice(const FPlayerInputDebuggerSetSimulatedDeviceRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
#if !UE_BUILD_SHIPPING
	const FInputDeviceId DeviceId = FInputDeviceId::CreateFromInternalId(Message.InputDeviceId);

	if (Message.bClear)
	{
		FInputDeviceRegistry::ClearSimulatedDescriptor(DeviceId);
		ActiveSimulatedDescriptors.Remove(DeviceId);
		bDeviceSnapshotDirty = true;
		SendCommandAck(Message.CommandId, true, FString(), Context->GetSender());
		return;
	}

	const FHardwareDeviceIdentifier* Found = nullptr;
	const TArray<FHardwareDeviceIdentifier> KnownDeviceIdentifiers = UE::PlayerInputDebugger::GetKnownHardwareDeviceIdentifiers();
	for (const FHardwareDeviceIdentifier& HardwareId : KnownDeviceIdentifiers)
	{
		if (HardwareId.InputClassName == Message.InputClassName
			&& HardwareId.HardwareDeviceIdentifier == Message.HardwareDeviceIdentifierName)
		{
			Found = &HardwareId;
			break;
		}
	}

	if (!Found)
	{
		SendCommandAck(Message.CommandId, false,
			FString::Printf(TEXT("Unknown hardware device identifier '%s' ('%s')."),
				*Message.HardwareDeviceIdentifierName.ToString(), *Message.InputClassName.ToString()),
			Context->GetSender());
		return;
	}

	FInputDeviceDescriptor Descriptor;
	Descriptor.HardwareDeviceHandle     = DeviceId;
	Descriptor.InputDeviceName          = Found->InputClassName;
	Descriptor.HardwareDeviceIdentifier = Found->HardwareDeviceIdentifier;
	FInputDeviceRegistry::SetSimulatedDescriptor(DeviceId, Descriptor);

	ActiveSimulatedDescriptors.Add(DeviceId, *Found);
	bDeviceSnapshotDirty = true;
	SendCommandAck(Message.CommandId, true, FString(), Context->GetSender());
#else
	SendCommandAck(Message.CommandId, false, TEXT("Simulated device descriptors are not available in Shipping builds."), Context->GetSender());
#endif // !UE_BUILD_SHIPPING
}

void FInputDebugCaptureService::HandleSetKeyProfile(const FPlayerInputDebuggerSetKeyProfileRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	APlayerController* PC = UE::PlayerInputDebugger::ResolvePlayerController(Message.PlayerControllerId);
	ULocalPlayer* LocalPlayer = PC ? PC->GetLocalPlayer() : nullptr;
	UEnhancedInputLocalPlayerSubsystem* Subsystem = LocalPlayer
		? LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	UEnhancedInputUserSettings* UserSettings = Subsystem ? Subsystem->GetUserSettings() : nullptr;

	if (!UserSettings)
	{
		SendCommandAck(Message.CommandId, false,
			TEXT("No Enhanced Input user settings available for the targeted player controller."), Context->GetSender());
		return;
	}

	if (Message.bResetToDefault)
	{
		UserSettings->SetKeyProfileToDefault();
	}
	else if (Message.ProfileId.IsEmpty())
	{
		SendCommandAck(Message.CommandId, false, TEXT("Profile id must not be empty."), Context->GetSender());
		return;
	}
	else
	{
		UserSettings->SetActiveKeyProfile(Message.ProfileId);
	}

	SendCommandAck(Message.CommandId, true, FString(), Context->GetSender());
}

void FInputDebugCaptureService::HandleConsoleCommand(const FPlayerInputDebuggerConsoleCommandRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	// Only the attached debugger may drive the console: requires a live
	// subscription, the same gate that lets data stream back to this address.
	if (!FindSubscriber(Context->GetSender()))
	{
		SendCommandAck(Message.CommandId, false, TEXT("Not subscribed; cannot run console commands."), Context->GetSender());
		return;
	}

	const FString Command = Message.Command.TrimStartAndEnd();
	if (Command.IsEmpty())
	{
		SendCommandAck(Message.CommandId, false, TEXT("Empty command."), Context->GetSender());
		return;
	}

	if (GEngine == nullptr)
	{
		SendCommandAck(Message.CommandId, false, TEXT("Engine not available yet."), Context->GetSender());
		return;
	}

	// Queue for the next tick so it runs in the normal deferred-command context
	// rather than mid message-dispatch.
	GEngine->DeferredCommands.Add(Command);
	UE_LOGF(LogPlayerInputDebugger, Log, "Remote console command queued: %ls", *Command);
	SendCommandAck(Message.CommandId, true, FString(), Context->GetSender());
}

void FInputDebugCaptureService::HandleEnhancedInputCommand(const FPlayerInputDebuggerEnhancedInputCommandRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (!Endpoint.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerEnhancedInputCommandResponse* Response = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerEnhancedInputCommandResponse>();

	// Same gate as console commands: only the attached debugger may change game state.
	if (const FSubscriberState* Subscriber = FindSubscriber(Context->GetSender()))
	{
		FPlayerInputDebuggerEnhancedInputCommandRequest Resolved = Message;
		if (Resolved.PlayerControllerId == INDEX_NONE)
		{
			Resolved.PlayerControllerId = Subscriber->TargetPlayerControllerId;
		}
		APlayerController* PC = UE::PlayerInputDebugger::ResolvePlayerController(Resolved.PlayerControllerId);
		UE::PlayerInputDebugger::ExecuteEnhancedInputCommand(Resolved, PC, *Response);
	}
	else
	{
		Response->CommandId = Message.CommandId;
		Response->Operation = Message.Operation;
		Response->Error     = TEXT("Not subscribed; cannot run Enhanced Input commands.");
	}

	if (!Response->bSuccess)
	{
		UE_LOGF(LogPlayerInputDebugger, Warning, "Enhanced Input command %ls failed: %ls",
			*StaticEnum<EInputDebugEnhancedInputOperation>()->GetNameStringByValue(static_cast<int64>(Message.Operation)), *Response->Error);
	}
	Endpoint->Send(Response, Context->GetSender());
}

void FInputDebugCaptureService::HandleBusNotification(const FMessageBusNotification& Notification)
{
	if (Notification.NotificationType == EMessageBusNotification::Unregistered)
	{
		RemoveSubscriber(Notification.RegistrationAddress);
	}
}

/* Active-state lifecycle
 *****************************************************************************/

void FInputDebugCaptureService::Activate()
{
	check(!bActive);
	bActive = true;

	EventCollector = MakeUnique<FInputDebugEventCollector>(
		FInputDebugEventCollector::FOnEventRecord::CreateSP(this, &FInputDebugCaptureService::OnEventRecord));

	SeedKnownDevices();

	IPlatformInputDeviceMapper& DeviceMapper = IPlatformInputDeviceMapper::Get();
	DeviceConnectionChangedHandle = DeviceMapper.GetOnInputDeviceConnectionChange().AddSP(
		this, &FInputDebugCaptureService::OnDeviceConnectionChanged);
	DevicePairingChangedHandle = DeviceMapper.GetOnInputDevicePairingChange().AddSP(
		this, &FInputDebugCaptureService::OnDevicePairingChanged);

	if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
	{
		HardwareDeviceChangedHandle = DeviceSubsystem->OnInputHardwareDeviceChangedNative.AddSP(
			this, &FInputDebugCaptureService::OnHardwareDeviceChanged);
	}

	PostLoginHandle    = FGameModeEvents::OnGameModePostLoginEvent().AddSP(this, &FInputDebugCaptureService::OnGameModePostLogin);
	LogoutHandle       = FGameModeEvents::OnGameModeLogoutEvent().AddSP(this, &FInputDebugCaptureService::OnGameModeLogout);
	WorldInitHandle    = FWorldDelegates::OnPostWorldInitialization.AddSP(this, &FInputDebugCaptureService::OnPostWorldInitialization);
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddSP(this, &FInputDebugCaptureService::OnWorldCleanup);

	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateSP(this, &FInputDebugCaptureService::TickActive));

	const double Now = FPlatformTime::Seconds();
	LastHeartbeatSweepTime = Now;
	LastPlayerControllerRevalidateTime = Now;
	LastSentPlayerControllers.Reset();

	UE_LOGF(LogPlayerInputDebugger, Log, "Player Input Debugger capture activated.");
}

void FInputDebugCaptureService::Deactivate()
{
	check(bActive);
	bActive = false;

	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	EventCollector.Reset();

	IPlatformInputDeviceMapper& DeviceMapper = IPlatformInputDeviceMapper::Get();
	DeviceMapper.GetOnInputDeviceConnectionChange().Remove(DeviceConnectionChangedHandle);
	DeviceMapper.GetOnInputDevicePairingChange().Remove(DevicePairingChangedHandle);

	if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
	{
		DeviceSubsystem->OnInputHardwareDeviceChangedNative.Remove(HardwareDeviceChangedHandle);
	}

	FGameModeEvents::OnGameModePostLoginEvent().Remove(PostLoginHandle);
	FGameModeEvents::OnGameModeLogoutEvent().Remove(LogoutHandle);
	FWorldDelegates::OnPostWorldInitialization.Remove(WorldInitHandle);
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);

#if !UE_BUILD_SHIPPING
	// Don't leave a debugging tool's overrides active on an instance nobody is debugging anymore.
	for (const TPair<FInputDeviceId, FHardwareDeviceIdentifier>& Pair : ActiveSimulatedDescriptors)
	{
		FInputDeviceRegistry::ClearSimulatedDescriptor(Pair.Key);
	}
#endif
	ActiveSimulatedDescriptors.Empty();

	PendingEvents.Reset();
	DroppedEventCount = 0;
	KnownDevices.Empty();
	LastSentPlayerControllers.Reset();
	bDeviceSnapshotDirty = false;
	bPlayerControllerListDirty = false;

	UE_LOGF(LogPlayerInputDebugger, Log, "Player Input Debugger capture deactivated.");
}

bool FInputDebugCaptureService::TickActive(float DeltaTime)
{
	const double Now = FPlatformTime::Seconds();

	if (Now - LastHeartbeatSweepTime >= HeartbeatSweepIntervalSeconds)
	{
		LastHeartbeatSweepTime = Now;

		bool bRemovedAny = false;
		for (int32 Index = Subscribers.Num() - 1; Index >= 0; --Index)
		{
			if (Now - Subscribers[Index].LastHeartbeatTime > HeartbeatTimeoutSeconds)
			{
				UE_LOGF(LogPlayerInputDebugger, Log, "Debugger tool timed out: %ls", *Subscribers[Index].Address.ToString());
				Subscribers.RemoveAt(Index);
				bRemovedAny = true;
			}
		}

		if (Subscribers.IsEmpty())
		{
			TickerHandle.Reset();
			Deactivate();
			return false;
		}

		if (bRemovedAny)
		{
			RecomputeSubscriberUnion();
		}
	}

	FlushEventBatches();

	if (bDeviceSnapshotDirty)
	{
		bDeviceSnapshotDirty = false;
		SendDeviceSnapshot();
	}

	if (bPlayerControllerListDirty || (Now - LastPlayerControllerRevalidateTime) >= PlayerControllerRevalidateIntervalSeconds)
	{
		bPlayerControllerListDirty = false;
		LastPlayerControllerRevalidateTime = Now;
		SendPlayerControllerListIfChanged();
	}

	SendSnapshots(Now);

	return true;
}

/* Streaming
 *****************************************************************************/

void FInputDebugCaptureService::OnEventRecord(FInputDebugEventRecord&& Record)
{
	using namespace UE::PlayerInputDebugger;

	if (!(UnionTopicMask & ETopic::Events) || !Private::PassesEventFilter(Record, UnionEventFilterFlags, UnionToolFeatureFlags))
	{
		return;
	}

	if (PendingEvents.Num() >= MaxPendingEvents)
	{
		++DroppedEventCount;
		return;
	}

	PendingEvents.Add(MoveTemp(Record));
}

void FInputDebugCaptureService::FlushEventBatches()
{
	using namespace UE::PlayerInputDebugger;

	if (PendingEvents.IsEmpty() && DroppedEventCount == 0)
	{
		return;
	}

	for (FSubscriberState& Subscriber : Subscribers)
	{
		if (!(Subscriber.TopicMask & ETopic::Events))
		{
			continue;
		}

		TArray<FInputDebugEventRecord> Filtered;
		Filtered.Reserve(PendingEvents.Num());
		for (const FInputDebugEventRecord& Record : PendingEvents)
		{
			if (Private::PassesEventFilter(Record, Subscriber.EventFilterFlags, Subscriber.ToolFeatureFlags))
			{
				Filtered.Add(Record);
			}
		}

		if (Filtered.IsEmpty() && DroppedEventCount == 0)
		{
			continue;
		}

		FPlayerInputDebuggerEventBatch* Batch = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerEventBatch>();
		Batch->BatchSerial       = Subscriber.NextEventBatchSerial++;
		Batch->DroppedEventCount = DroppedEventCount;
		Batch->Events            = MoveTemp(Filtered);
		Endpoint->Send(Batch, Subscriber.Address);
	}

	PendingEvents.Reset();
	DroppedEventCount = 0;
}

void FInputDebugCaptureService::SendSnapshots(double Now)
{
	using namespace UE::PlayerInputDebugger;

	for (FSubscriberState& Subscriber : Subscribers)
	{
		const double MinInterval = (Subscriber.SnapshotRateHz > 0.f) ? (1.0 / Subscriber.SnapshotRateHz) : 0.0;

		if ((Subscriber.TopicMask & ETopic::EnhancedInput) && (Now - Subscriber.LastEnhancedInputSendTime) >= MinInterval)
		{
			APlayerController* TargetPC = ResolvePlayerController(Subscriber.TargetPlayerControllerId);

			FPlayerInputDebuggerEnhancedInputSnapshot Snapshot;
			BuildEnhancedInputSnapshot(TargetPC, Snapshot);

			const uint32 Hash = HashEnhancedInputSnapshot(Snapshot);
			if (Hash != Subscriber.LastEnhancedInputHash)
			{
				Subscriber.LastEnhancedInputHash = Hash;
				Subscriber.LastEnhancedInputSendTime = Now;
				Endpoint->Send(FMessageEndpoint::MakeMessage<FPlayerInputDebuggerEnhancedInputSnapshot>(MoveTemp(Snapshot)), Subscriber.Address);
			}
		}

		if ((Subscriber.TopicMask & ETopic::GlobalInfo) && (Now - Subscriber.LastGlobalSendTime) >= MinInterval)
		{
			APlayerController* TargetPC = ResolvePlayerController(Subscriber.TargetPlayerControllerId);

			FPlayerInputDebuggerGlobalSnapshot Snapshot;
			BuildGlobalSnapshot(TargetPC, Snapshot);

			const uint32 Hash = HashGlobalSnapshot(Snapshot);
			if (Hash != Subscriber.LastGlobalHash)
			{
				Subscriber.LastGlobalHash = Hash;
				Subscriber.LastGlobalSendTime = Now;
				Endpoint->Send(FMessageEndpoint::MakeMessage<FPlayerInputDebuggerGlobalSnapshot>(MoveTemp(Snapshot)), Subscriber.Address);
			}
		}
	}
}

void FInputDebugCaptureService::SendDeviceSnapshot()
{
	using namespace UE::PlayerInputDebugger;

	FPlayerInputDebuggerDeviceSnapshot Snapshot;
	FillDeviceSnapshotPlatformInfo(Snapshot);

	Snapshot.Devices.Reserve(KnownDevices.Num());
	for (const TPair<FInputDeviceId, FKnownDeviceState>& Pair : KnownDevices)
	{
		FInputDebugDeviceRecord& Record = Snapshot.Devices.AddDefaulted_GetRef();
		Record.PlatformUserId               = Pair.Value.UserId.GetInternalId();
		Record.InputDeviceId                = Pair.Key.GetId();
		Record.InputClassName               = Pair.Value.HardwareId.InputClassName;
		Record.HardwareDeviceIdentifierName = Pair.Value.HardwareId.HardwareDeviceIdentifier;
		Record.PrimaryDeviceType            = ConvertHardwareDeviceType(Pair.Value.HardwareId.PrimaryDeviceType);
		Record.SupportedFeaturesMask        = Pair.Value.HardwareId.SupportedFeaturesMask;
		Record.ConnectionState              = ConvertConnectionState(Pair.Value.LastState);

		if (const FHardwareDeviceIdentifier* Simulated = ActiveSimulatedDescriptors.Find(Pair.Key))
		{
			Record.bHasSimulatedDescriptor        = true;
			Record.SimulatedInputClassName        = Simulated->InputClassName;
			Record.SimulatedHardwareIdentifierName = Simulated->HardwareDeviceIdentifier;
		}
	}

	Snapshot.Devices.Sort([](const FInputDebugDeviceRecord& A, const FInputDebugDeviceRecord& B)
	{
		return (A.PlatformUserId != B.PlatformUserId) ? (A.PlatformUserId < B.PlatformUserId) : (A.InputDeviceId < B.InputDeviceId);
	});

	for (const FSubscriberState& Subscriber : Subscribers)
	{
		if (Subscriber.TopicMask & ETopic::Devices)
		{
			Endpoint->Send(FMessageEndpoint::MakeMessage<FPlayerInputDebuggerDeviceSnapshot>(Snapshot), Subscriber.Address);
		}
	}
}

void FInputDebugCaptureService::SendPlayerControllerListIfChanged()
{
	using namespace UE::PlayerInputDebugger;

	TArray<FInputDebugPlayerControllerInfo> Current;
	BuildPlayerControllerList(Current);

	const bool bChanged = (Current.Num() != LastSentPlayerControllers.Num())
		|| ![&Current, this]()
		{
			for (int32 Index = 0; Index < Current.Num(); ++Index)
			{
				const FInputDebugPlayerControllerInfo& A = Current[Index];
				const FInputDebugPlayerControllerInfo& B = LastSentPlayerControllers[Index];
				if (A.PlayerControllerId != B.PlayerControllerId
					|| A.DisplayName != B.DisplayName
					|| A.WorldName != B.WorldName
					|| A.PIEInstance != B.PIEInstance
					|| A.bIsLocalController != B.bIsLocalController
					|| A.PlatformUserId != B.PlatformUserId)
				{
					return false;
				}
			}
			return true;
		}();

	if (!bChanged)
	{
		return;
	}

	LastSentPlayerControllers = Current;

	for (const FSubscriberState& Subscriber : Subscribers)
	{
		if (Subscriber.TopicMask & ETopic::PlayerControllers)
		{
			FPlayerInputDebuggerPlayerControllerList* Message = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerPlayerControllerList>();
			Message->PlayerControllers = Current;
			Endpoint->Send(Message, Subscriber.Address);
		}
	}
}

void FInputDebugCaptureService::SendCommandAck(const FGuid& CommandId, bool bSuccess, FString&& Error, const FMessageAddress& Recipient)
{
	if (!Endpoint.IsValid())
	{
		return;
	}

	FPlayerInputDebuggerCommandAck* Ack = FMessageEndpoint::MakeMessage<FPlayerInputDebuggerCommandAck>();
	Ack->CommandId = CommandId;
	Ack->bSuccess  = bSuccess;
	Ack->Error     = MoveTemp(Error);
	Endpoint->Send(Ack, Recipient);
}

/* Device tracking
 *****************************************************************************/

void FInputDebugCaptureService::SeedKnownDevices()
{
	KnownDevices.Empty();

	IPlatformInputDeviceMapper& DeviceMapper = IPlatformInputDeviceMapper::Get();

	TArray<FPlatformUserId> ActiveUsers;
	DeviceMapper.GetAllActiveUsers(ActiveUsers);

	for (const FPlatformUserId& UserId : ActiveUsers)
	{
		TArray<FInputDeviceId> Devices;
		DeviceMapper.GetAllInputDevicesForUser(UserId, Devices);

		for (const FInputDeviceId& DeviceId : Devices)
		{
			UpsertKnownDevice(DeviceId, UserId, DeviceMapper.GetInputDeviceConnectionState(DeviceId));
		}
	}
}

void FInputDebugCaptureService::UpsertKnownDevice(FInputDeviceId DeviceId, FPlatformUserId UserId, EInputDeviceConnectionState State)
{
	FKnownDeviceState& Device = KnownDevices.FindOrAdd(DeviceId);
	Device.UserId = UserId;
	Device.LastState = State;

	if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
	{
		Device.HardwareId = DeviceSubsystem->GetInputDeviceHardwareIdentifier(DeviceId);
	}
}

void FInputDebugCaptureService::OnDeviceConnectionChanged(EInputDeviceConnectionState NewState, FPlatformUserId UserId, FInputDeviceId DeviceId)
{
	UpsertKnownDevice(DeviceId, UserId, NewState);
	bDeviceSnapshotDirty = true;

	FInputDebugEventRecord Record;
	Record.FrameNumber           = GFrameNumber;
	Record.Source                = EInputDebugEventSource::DeviceConnection;
	Record.InputDeviceId         = DeviceId.GetId();
	Record.PlatformUserId        = UserId.GetInternalId();
	Record.DeviceConnectionState = UE::PlayerInputDebugger::ConvertConnectionState(NewState);

	if (const FKnownDeviceState* Device = KnownDevices.Find(DeviceId))
	{
		Record.InputClassName               = Device->HardwareId.InputClassName;
		Record.HardwareDeviceIdentifierName = Device->HardwareId.HardwareDeviceIdentifier;
	}

	OnEventRecord(MoveTemp(Record));
}

void FInputDebugCaptureService::OnDevicePairingChanged(FInputDeviceId DeviceId, FPlatformUserId NewUserId, FPlatformUserId OldUserId)
{
	UpsertKnownDevice(DeviceId, NewUserId, IPlatformInputDeviceMapper::Get().GetInputDeviceConnectionState(DeviceId));
	bDeviceSnapshotDirty = true;

	FInputDebugEventRecord Record;
	Record.FrameNumber            = GFrameNumber;
	Record.Source                 = EInputDebugEventSource::DevicePairing;
	Record.InputDeviceId          = DeviceId.GetId();
	Record.PlatformUserId         = NewUserId.GetInternalId();
	Record.PreviousPlatformUserId = OldUserId.GetInternalId();

	if (const FKnownDeviceState* Device = KnownDevices.Find(DeviceId))
	{
		Record.InputClassName               = Device->HardwareId.InputClassName;
		Record.HardwareDeviceIdentifierName = Device->HardwareId.HardwareDeviceIdentifier;
	}

	OnEventRecord(MoveTemp(Record));
}

void FInputDebugCaptureService::OnHardwareDeviceChanged(FPlatformUserId UserId, FInputDeviceId DeviceId)
{
	// This delegate fires every tick while input is being processed, so bail out
	// early when the hardware identifier hasn't actually changed.
	if (FKnownDeviceState* Existing = KnownDevices.Find(DeviceId))
	{
		if (UInputDeviceSubsystem* DeviceSubsystem = UInputDeviceSubsystem::Get())
		{
			const FHardwareDeviceIdentifier NewId = DeviceSubsystem->GetInputDeviceHardwareIdentifier(DeviceId);
			if (NewId == Existing->HardwareId)
			{
				return;
			}
			Existing->HardwareId = NewId;
			bDeviceSnapshotDirty = true;
		}
	}
}

/* Player controller list invalidation
 *****************************************************************************/

void FInputDebugCaptureService::OnGameModePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer)
{
	bPlayerControllerListDirty = true;
}

void FInputDebugCaptureService::OnGameModeLogout(AGameModeBase* GameMode, AController* Exiting)
{
	bPlayerControllerListDirty = true;
}

void FInputDebugCaptureService::OnPostWorldInitialization(UWorld* World, const UWorld::InitializationValues IVS)
{
	bPlayerControllerListDirty = true;
}

void FInputDebugCaptureService::OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	bPlayerControllerListDirty = true;
}

/* Helpers
 *****************************************************************************/

uint32 FInputDebugCaptureService::GetCapabilityFlags() const
{
	using namespace UE::PlayerInputDebugger;

	uint32 Flags = ECapability::CommonUI | ECapability::EnhancedInputCommands;

#if WITH_SLATE_DEBUGGING
	Flags |= ECapability::SlateEvents | ECapability::SlateRoutingEvents;
#endif

#if UE_PLAYER_INPUT_INCLUDE_DEBUG
	Flags |= ECapability::PlayerInputEvents;
#endif

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	Flags |= ECapability::InputComponentStack;
#endif

	return Flags;
}

FInputDebugCaptureService::FSubscriberState* FInputDebugCaptureService::FindSubscriber(const FMessageAddress& Address)
{
	return Subscribers.FindByPredicate([&Address](const FSubscriberState& Subscriber)
	{
		return Subscriber.Address == Address;
	});
}

void FInputDebugCaptureService::RemoveSubscriber(const FMessageAddress& Address)
{
	const int32 NumRemoved = Subscribers.RemoveAll([&Address](const FSubscriberState& Subscriber)
	{
		return Subscriber.Address == Address;
	});

	if (NumRemoved > 0)
	{
		UE_LOGF(LogPlayerInputDebugger, Log, "Debugger tool unsubscribed: %ls", *Address.ToString());
		RecomputeSubscriberUnion();

		if (Subscribers.IsEmpty() && bActive)
		{
			Deactivate();
		}
	}
}

void FInputDebugCaptureService::RecomputeSubscriberUnion()
{
	UnionTopicMask = 0;
	UnionEventFilterFlags = 0;
	UnionToolFeatureFlags = 0;

	for (const FSubscriberState& Subscriber : Subscribers)
	{
		UnionTopicMask |= Subscriber.TopicMask;
		UnionEventFilterFlags |= Subscriber.EventFilterFlags;
		UnionToolFeatureFlags |= Subscriber.ToolFeatureFlags;
	}
}
