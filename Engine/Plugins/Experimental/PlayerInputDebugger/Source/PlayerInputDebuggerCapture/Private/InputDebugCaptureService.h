// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Engine/World.h"
#include "GameFramework/InputSettings.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "InputDebugEventCollector.h"
#include "MessageEndpoint.h"
#include "PlayerInputDebuggerMessages.h"

class AController;
class AGameModeBase;
class APlayerController;
class UWorld;

/**
 * In-process service that answers Player Input Debugger discovery pings and
 * streams input debug data to subscribed tools (the editor tab or the
 * standalone PlayerInputDebugger program) over the message bus.
 *
 * The service is dormant until the first subscriber attaches: while dormant its
 * only cost is one message endpoint answering pings. Capture hooks, device
 * tracking and the per-frame ticker are installed on first subscribe and torn
 * down again when the last subscriber goes away (explicit unsubscribe,
 * heartbeat timeout, or message bus unregistration).
 *
 * All message handling happens on the game thread (the endpoint is built with
 * ReceivingOnThread(GameThread)), matching the threads the capture delegates
 * fire on, so no additional synchronization is needed.
 */
class FInputDebugCaptureService : public TSharedFromThis<FInputDebugCaptureService>
{
public:
	FInputDebugCaptureService() = default;
	~FInputDebugCaptureService();

	FInputDebugCaptureService(const FInputDebugCaptureService&) = delete;
	FInputDebugCaptureService& operator=(const FInputDebugCaptureService&) = delete;

	/** Creates the message endpoint. Must be called on the game thread after messaging is available. */
	void Initialize();
	void Shutdown();

private:
	/** Per-tool subscription state. */
	struct FSubscriberState
	{
		FMessageAddress Address;
		uint32 TopicMask = 0;
		uint32 EventFilterFlags = 0;
		float SnapshotRateHz = 5.f;
		int32 TargetPlayerControllerId = INDEX_NONE;
		/** From the subscribe request only; a tool's features do not change mid-session. */
		uint32 ToolFeatureFlags = 0;
		double LastHeartbeatTime = 0.0;
		uint64 NextEventBatchSerial = 0;
		double LastEnhancedInputSendTime = 0.0;
		uint32 LastEnhancedInputHash = 0;
		double LastGlobalSendTime = 0.0;
		uint32 LastGlobalHash = 0;
	};

	/** Devices stay listed after disconnecting, mirroring the editor tab behavior. */
	struct FKnownDeviceState
	{
		FPlatformUserId UserId = PLATFORMUSERID_NONE;
		FHardwareDeviceIdentifier HardwareId;
		EInputDeviceConnectionState LastState = EInputDeviceConnectionState::Unknown;
	};

	// Message handlers (game thread)
	void HandlePing(const FPlayerInputDebuggerServicePing& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleSubscribe(const FPlayerInputDebuggerSubscribeRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleSubscriptionUpdate(const FPlayerInputDebuggerSubscriptionUpdate& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleUnsubscribe(const FPlayerInputDebuggerUnsubscribe& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleHeartbeat(const FPlayerInputDebuggerHeartbeat& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleSetSimulatedDevice(const FPlayerInputDebuggerSetSimulatedDeviceRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleSetKeyProfile(const FPlayerInputDebuggerSetKeyProfileRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleConsoleCommand(const FPlayerInputDebuggerConsoleCommandRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleEnhancedInputCommand(const FPlayerInputDebuggerEnhancedInputCommandRequest& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);
	void HandleBusNotification(const FMessageBusNotification& Notification);

	// Active-state lifecycle
	void Activate();
	void Deactivate();
	bool TickActive(float DeltaTime);

	// Streaming
	void OnEventRecord(FInputDebugEventRecord&& Record);
	void FlushEventBatches();
	void SendSnapshots(double Now);
	void SendDeviceSnapshot();
	void SendPlayerControllerListIfChanged();
	void SendCommandAck(const FGuid& CommandId, bool bSuccess, FString&& Error, const FMessageAddress& Recipient);

	// Device tracking (delegate callbacks)
	void OnDeviceConnectionChanged(EInputDeviceConnectionState NewState, FPlatformUserId UserId, FInputDeviceId DeviceId);
	void OnDevicePairingChanged(FInputDeviceId DeviceId, FPlatformUserId NewUserId, FPlatformUserId OldUserId);
	void OnHardwareDeviceChanged(FPlatformUserId UserId, FInputDeviceId DeviceId);
	void SeedKnownDevices();
	void UpsertKnownDevice(FInputDeviceId DeviceId, FPlatformUserId UserId, EInputDeviceConnectionState State);

	// Player controller list invalidation
	void OnGameModePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer);
	void OnGameModeLogout(AGameModeBase* GameMode, AController* Exiting);
	void OnPostWorldInitialization(UWorld* World, const UWorld::InitializationValues IVS);
	void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

	uint32 GetCapabilityFlags() const;
	FSubscriberState* FindSubscriber(const FMessageAddress& Address);
	void RemoveSubscriber(const FMessageAddress& Address);
	void RecomputeSubscriberUnion();

	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> Endpoint;
	TArray<FSubscriberState> Subscribers;
	bool bActive = false;

	// Union of all subscriber masks, used to early-drop unwanted captures.
	uint32 UnionTopicMask = 0;
	uint32 UnionEventFilterFlags = 0;
	uint32 UnionToolFeatureFlags = 0;

	// Event capture
	TUniquePtr<FInputDebugEventCollector> EventCollector;
	TArray<FInputDebugEventRecord> PendingEvents;
	uint32 DroppedEventCount = 0;

	// Device tracking
	TMap<FInputDeviceId, FKnownDeviceState> KnownDevices;
	TMap<FInputDeviceId, FHardwareDeviceIdentifier> ActiveSimulatedDescriptors;
	bool bDeviceSnapshotDirty = false;

	// Player controller list tracking
	TArray<FInputDebugPlayerControllerInfo> LastSentPlayerControllers;
	bool bPlayerControllerListDirty = false;
	double LastPlayerControllerRevalidateTime = 0.0;
	double LastHeartbeatSweepTime = 0.0;

	FTSTicker::FDelegateHandle TickerHandle;
	FDelegateHandle DeviceConnectionChangedHandle;
	FDelegateHandle DevicePairingChangedHandle;
	FDelegateHandle HardwareDeviceChangedHandle;
	FDelegateHandle PostLoginHandle;
	FDelegateHandle LogoutHandle;
	FDelegateHandle WorldInitHandle;
	FDelegateHandle WorldCleanupHandle;

	static constexpr int32 MaxPendingEvents = 1024;
	static constexpr double HeartbeatTimeoutSeconds = 10.0;
	static constexpr double HeartbeatSweepIntervalSeconds = 1.0;
	static constexpr double PlayerControllerRevalidateIntervalSeconds = 1.0;
};
