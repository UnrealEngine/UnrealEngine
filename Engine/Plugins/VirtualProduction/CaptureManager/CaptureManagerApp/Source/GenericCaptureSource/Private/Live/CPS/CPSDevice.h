// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Control/ControlMessenger.h"

#include "ExportClient/ExportClient.h"

#include "Async/EventSourceUtils.h"
#include "Misc/Optional.h"

#include "Capabilities/IngestCapability.h"

#include "Async/CaptureTimerManager.h"

struct FConnectionStateChangedEvent : public UE::CaptureManager::FCaptureEvent
{
	inline static const FString Name = TEXT("ConnectionStateChanged");

	enum class EState
	{
		Unknown = 0,
		Connected,
		Disconnected
	};

	FConnectionStateChangedEvent(EState InConnectionState);

	EState ConnectionState;
};

struct FCPSEvent : public UE::CaptureManager::FCaptureEvent
{
	inline static const FString Name = TEXT("CPSEvent");

	FCPSEvent(TSharedPtr<UE::CaptureManager::FControlUpdate> InUpdateMessage);

	TSharedPtr<UE::CaptureManager::FControlUpdate> UpdateMessage;
};

struct FCPSStateEvent : public UE::CaptureManager::FCaptureEvent
{
	inline static const FString Name = TEXT("CPSStateEvent");

	FCPSStateEvent(UE::CaptureManager::FGetStateResponse InGetStateResponse);

	UE::CaptureManager::FGetStateResponse GetStateResponse;
};

class FCPSDevice : 
	public UE::CaptureManager::FCaptureEventSource, 
	public TSharedFromThis<FCPSDevice>
{
private:

	struct FPrivateToken
	{
		explicit FPrivateToken() = default;
	};

public:

	static TSharedPtr<FCPSDevice> MakeCPSDevice(FString InDeviceIpAddress, uint16 InDevicePort);

	FCPSDevice(FPrivateToken,
			   FString InDeviceIpAddress,
			   uint16 InDevicePort);

	~FCPSDevice();

	void InitiateConnect();
	void Stop();

	bool IsConnected();

	UE::CaptureManager::TProtocolResult<void> StartRecording(FString SlateName,
															 uint16 TakeNumber,
															 TOptional<FString> Subject = TOptional<FString>(),
															 TOptional<FString> Scenario = TOptional<FString>(),
															 TOptional<TArray<FString>> Tags = TOptional<TArray<FString>>());

	UE::CaptureManager::TProtocolResult<void> StopRecording();

	UE::CaptureManager::TProtocolResult<TArray<UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject>> FetchTakeList();
	UE::CaptureManager::TProtocolResult<UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject> FetchTake(const FString& InTakeName);

	void AddTakeMetadata(UE::CaptureManager::FTakeId InId, UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject InTake);
	void RemoveTakeMetadata(UE::CaptureManager::FTakeId InId);
	UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject GetTake(UE::CaptureManager::FTakeId InId);
	UE::CaptureManager::FTakeId GetTakeId(const FString& InTakeName);

	void StartExport(UE::CaptureManager::FTakeId InTakeId, TUniquePtr<UE::CaptureManager::FBaseStream> InStream);
	void CancelExport(UE::CaptureManager::FTakeId InTakeId);

	void FetchThumbnails(TUniquePtr<UE::CaptureManager::FBaseStream> InStream);

private:

	inline static const float ConnectInterval = 5.0f;

	void InitializeDelegates();

	struct FEmpty {};

	void ConnectControlClient(FEmpty);

	void RegisterForAllEvents();
	void OnCPSEvent(TSharedPtr<UE::CaptureManager::FControlUpdate> InUpdateMessage);

	void StartConnectTimer(float InDelay = 0.0f);
	void OnConnectTick();
	void OnDisconnect(const FString& InCause);

	static TSharedRef<UE::CaptureManager::FCaptureTimerManager> GetTimerManager();

	TSharedRef<UE::CaptureManager::FCaptureTimerManager> TimerManager;

	FString DeviceIpAddress;
	uint16 DeviceControlPort;

	std::atomic_bool bIsConnected;

	using FConnectionThread = UE::CaptureManager::TQueueRunner<FEmpty>;
	TUniquePtr<FConnectionThread> ConnThread;
	UE::CaptureManager::FControlMessenger ControlMessenger;
	UE::CaptureManager::FCaptureTimerManager::FTimerHandle ConnectTimerHandle;

	TUniquePtr<UE::CaptureManager::FExportClient> ExportClient;

	FCriticalSection Mutex;
	TMap<UE::CaptureManager::FTakeId, UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject> TakeMetadata;

	TMap<UE::CaptureManager::FTakeId, UE::CaptureManager::FExportClient::FTaskId> IdMap;
};

