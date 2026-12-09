// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	virtual FGuid SendEnhancedInputCommand(FPlayerInputDebuggerEnhancedInputCommandRequest Request) override;
	virtual bool IsEnhancedInputCommandPending(const FGuid& CommandId) const override
	{
		return PendingEnhancedInputCommandIds.Contains(CommandId);
	}
	virtual bool TryGetEnhancedInputCommandResponse(const FGuid& CommandId, FPlayerInputDebuggerEnhancedInputCommandResponse& OutResponse) const override;
	virtual void StartReplayRecording(const FString& OptionalFileName, float DelaySeconds = 0.0f, float DurationSeconds = 0.0f) override;
	virtual void StartReplayRecordingToDesktop(const FString& SuggestedFileName, float DelaySeconds = 0.0f, float DurationSeconds = 0.0f) override;
	virtual void StopReplayRecording() override;
	virtual void StartReplayPlayback(const FString& FileName, float DelaySeconds = 0.0f) override;
	virtual void StopReplayPlayback() override;
	virtual void UploadAndPlayReplay(const FString& LocalFilePath, float DelaySeconds = 0.0f) override;
	virtual const FPlayerInputDebuggerReplayStatusResponse& GetReplayStatus() const override { return ReplayStatus; }
	virtual FText GetLastReplayResultText() const override { return LastReplayResultText; }
	virtual const TArray<TSharedPtr<FString>>& GetReplayEventFeed() const override { return ReplayEventFeed; }
	virtual uint32 GetReplayEventFeedVersion() const override { return ReplayEventFeedVersion; }
	virtual void ClearReplayEventFeed() override
	{
		ReplayEventFeed.Reset();
		++ReplayEventFeedVersion;
	}
	virtual FOnEventRecords& OnEventRecords() override { return EventRecordsEvent; }
	virtual FOnEnhancedInputCommandResponse& OnEnhancedInputCommandResponse() override { return EnhancedInputCommandResponseEvent; }
	virtual FSimpleMulticastDelegate& OnStateChanged() override { return StateChangedEvent; }
	virtual FSimpleMulticastDelegate& OnDevicesChanged() override { return DevicesChangedEvent; }
	virtual FSimpleMulticastDelegate& OnEnhancedInputChanged() override { return EnhancedInputChangedEvent; }
	virtual FSimpleMulticastDelegate& OnGlobalInfoChanged() override { return GlobalInfoChangedEvent; }
	virtual FSimpleMulticastDelegate& OnPlayerControllersChanged() override { return PlayerControllersChangedEvent; }
	virtual FSimpleMulticastDelegate& OnReplayStatusChanged() override { return ReplayStatusChangedEvent; }

private:
	// Message handlers (game thread)
	void HandleSubscribeAck(const FPlayerInputDebuggerSubscribeAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleEventBatch(const FPlayerInputDebuggerEventBatch& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleDeviceSnapshot(const FPlayerInputDebuggerDeviceSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleEnhancedInputSnapshot(const FPlayerInputDebuggerEnhancedInputSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleGlobalSnapshot(const FPlayerInputDebuggerGlobalSnapshot& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandlePlayerControllerList(const FPlayerInputDebuggerPlayerControllerList& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleCommandAck(const FPlayerInputDebuggerCommandAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleEnhancedInputCommandResponse(const FPlayerInputDebuggerEnhancedInputCommandResponse& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleReplayStatus(const FPlayerInputDebuggerReplayStatusResponse& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleReplayCommandAck(const FPlayerInputDebuggerReplayCommandAck& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleReplayEventFeed(const FPlayerInputDebuggerReplayEventFeed& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	// Streamed-recording receive (target streams, this machine writes the file).
	void HandleReplayStreamBegin(const FPlayerInputDebuggerReplayStreamBegin& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleReplayStreamBatch(const FPlayerInputDebuggerReplayStreamBatch& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleReplayStreamEnd(const FPlayerInputDebuggerReplayStreamEnd& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void WriteStreamLine(const FString& Line);
	void CloseStreamFile();
	static FString GetLocalRecordingsDirectory();

	bool Tick(float DeltaTime);
	void SetState(EInputDebugSessionState NewState);
	void SendSubscribeRequest();
	void SendSubscriptionUpdate();
	void SendReplayStatusRequest();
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
	FPlayerInputDebuggerReplayStatusResponse ReplayStatus;
	FText LastReplayResultText;

	/** Ids sent and not yet answered. */
	TArray<FGuid> PendingEnhancedInputCommandIds;
	/** Newest last; trimmed to MaxRetainedEnhancedInputCommandResponses. */
	TArray<FPlayerInputDebuggerEnhancedInputCommandResponse> EnhancedInputCommandResponses;

	/** Ring buffer of live feed lines (newest last); trimmed to MaxReplayEventFeedLines. */
	TArray<TSharedPtr<FString>> ReplayEventFeed;
	uint32 ReplayEventFeedVersion = 0;
	uint64 LastEventBatchSerial = 0;

	// Active streamed-recording write (this machine is writing the target's stream to a local file).
	TUniquePtr<FArchive> StreamFileWriter;
	FGuid ActiveStreamId;
	FString ActiveStreamPath;
	uint64 StreamExpectedSerial = 0;
	int32 StreamLinesWritten = 0;
	TMap<uint64, TArray<FString>> StreamReorderBuffer;

	double LastReceiveTime = 0.0;
	double LastHeartbeatSendTime = 0.0;
	double LastSubscribeSendTime = 0.0;
	double LastReplayStatusRequestTime = 0.0;

	FOnEventRecords EventRecordsEvent;
	FOnEnhancedInputCommandResponse EnhancedInputCommandResponseEvent;
	FSimpleMulticastDelegate StateChangedEvent;
	FSimpleMulticastDelegate DevicesChangedEvent;
	FSimpleMulticastDelegate EnhancedInputChangedEvent;
	FSimpleMulticastDelegate GlobalInfoChangedEvent;
	FSimpleMulticastDelegate PlayerControllersChangedEvent;
	FSimpleMulticastDelegate ReplayStatusChangedEvent;

	static constexpr double TrafficTimeoutSeconds = 10.0;
	static constexpr double HeartbeatIntervalSeconds = 2.0;
	static constexpr double ResubscribeIntervalSeconds = 5.0;
	static constexpr double ReplayStatusPollIntervalSeconds = 1.0;
};
