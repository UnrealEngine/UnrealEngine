// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "IInputDebugSession.h"
#include "MessageEndpoint.h"
#include "PlayerInputDebuggerMessages.h"

/**
 * IInputDebugSession over the message bus. This single implementation serves
 * both the "local" case (the editor tab attaching to its own process — the bus
 * delivers in-process without any network transport) and the remote case (a
 * cooked client or another editor reached through UdpMessaging).
 *
 * Connection upkeep: heartbeats go out every few seconds; if the service stays
 * silent past the timeout the session turns Lost but keeps its buffers and
 * periodically re-sends the subscribe request, so a frozen or restarted-
 * subscription client recovers without user action.
 */
class FMessageBusInputDebugSession
	: public IInputDebugSession
	, public TSharedFromThis<FMessageBusInputDebugSession>
{
public:
	FMessageBusInputDebugSession(const FPlayerInputDebuggerServicePong& InInstanceInfo, const FMessageAddress& InServiceAddress);
	virtual ~FMessageBusInputDebugSession() override;

	//~ IInputDebugSession interface
	virtual void Connect() override;
	virtual void Disconnect() override;
	virtual EInputDebugSessionState GetState() const override { return State; }
	virtual FText GetStatusText() const override;
	virtual const FPlayerInputDebuggerServicePong& GetInstanceInfo() const override { return InstanceInfo; }
	virtual uint32 GetCapabilityFlags() const override { return CapabilityFlags; }
	virtual const TArray<FInputDebugPlayerControllerInfo>& GetPlayerControllers() const override { return PlayerControllers; }
	virtual void SetTargetPlayerController(int32 PlayerControllerId) override;
	virtual int32 GetTargetPlayerController() const override { return TargetPlayerControllerId; }
	virtual const FPlayerInputDebuggerDeviceSnapshot& GetDevices() const override { return DeviceSnapshot; }
	virtual const FPlayerInputDebuggerEnhancedInputSnapshot& GetEnhancedInput() const override { return EnhancedInputSnapshot; }
	virtual const FPlayerInputDebuggerGlobalSnapshot& GetGlobalInfo() const override { return GlobalSnapshot; }
	virtual void SetEventFilterFlags(uint32 InEventFilterFlags) override;
	virtual uint32 GetEventFilterFlags() const override { return EventFilterFlags; }
	virtual void SetSimulatedDeviceDescriptor(int32 InputDeviceId, FName InputClassName, FName HardwareDeviceIdentifierName, bool bClear) override;
	virtual void SetKeyProfile(int32 PlayerControllerId, const FString& ProfileId, bool bResetToDefault) override;
	virtual void ExecuteConsoleCommand(const FString& Command) override;
	virtual FOnEventRecords& OnEventRecords() override { return EventRecordsEvent; }
	virtual FSimpleMulticastDelegate& OnStateChanged() override { return StateChangedEvent; }
	virtual FSimpleMulticastDelegate& OnDevicesChanged() override { return DevicesChangedEvent; }
	virtual FSimpleMulticastDelegate& OnEnhancedInputChanged() override { return EnhancedInputChangedEvent; }
	virtual FSimpleMulticastDelegate& OnGlobalInfoChanged() override { return GlobalInfoChangedEvent; }
	virtual FSimpleMulticastDelegate& OnPlayerControllersChanged() override { return PlayerControllersChangedEvent; }

private:
	// Message handlers (game thread)
	void HandleSubscribeAck(const FPlayerInputDebuggerSubscribeAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleEventBatch(const FPlayerInputDebuggerEventBatch& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleDeviceSnapshot(const FPlayerInputDebuggerDeviceSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleEnhancedInputSnapshot(const FPlayerInputDebuggerEnhancedInputSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleGlobalSnapshot(const FPlayerInputDebuggerGlobalSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandlePlayerControllerList(const FPlayerInputDebuggerPlayerControllerList& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleCommandAck(const FPlayerInputDebuggerCommandAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	bool Tick(float DeltaTime);
	void SetState(EInputDebugSessionState NewState);
	void SendSubscribeRequest();
	void SendSubscriptionUpdate();
	void NoteTraffic();

	FPlayerInputDebuggerServicePong InstanceInfo;
	FMessageAddress ServiceAddress;
	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> Endpoint;
	FTSTicker::FDelegateHandle TickerHandle;

	EInputDebugSessionState State = EInputDebugSessionState::Disconnected;
	FString LastError;
	uint32 CapabilityFlags = 0;

	// Subscription settings
	uint32 EventFilterFlags = 0;
	float SnapshotRateHz = 5.f;
	int32 TargetPlayerControllerId = INDEX_NONE;

	// Cached data
	TArray<FInputDebugPlayerControllerInfo> PlayerControllers;
	FPlayerInputDebuggerDeviceSnapshot DeviceSnapshot;
	FPlayerInputDebuggerEnhancedInputSnapshot EnhancedInputSnapshot;
	FPlayerInputDebuggerGlobalSnapshot GlobalSnapshot;
	uint64 LastEventBatchSerial = 0;

	double LastReceiveTime = 0.0;
	double LastHeartbeatSendTime = 0.0;
	double LastSubscribeSendTime = 0.0;

	FOnEventRecords EventRecordsEvent;
	FSimpleMulticastDelegate StateChangedEvent;
	FSimpleMulticastDelegate DevicesChangedEvent;
	FSimpleMulticastDelegate EnhancedInputChangedEvent;
	FSimpleMulticastDelegate GlobalInfoChangedEvent;
	FSimpleMulticastDelegate PlayerControllersChangedEvent;

	static constexpr double TrafficTimeoutSeconds = 10.0;
	static constexpr double HeartbeatIntervalSeconds = 2.0;
	static constexpr double ResubscribeIntervalSeconds = 5.0;
};
