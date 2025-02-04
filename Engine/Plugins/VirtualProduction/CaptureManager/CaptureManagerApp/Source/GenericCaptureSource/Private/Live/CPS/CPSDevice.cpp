// Copyright Epic Games, Inc. All Rights Reserved.

#include "CPSDevice.h"

#include "Control/Messages/Constants.h"

#include "Misc/ScopeExit.h"

#include "CaptureUtilsModule.h"

#include "GenericCaptureSourceLog.h"

DEFINE_LOG_CATEGORY(LogCPSDevice);

#define CHECK_LOG_RETURN_VAL(InCondition, InFormat, ...) \
	if (InCondition) \
	{ \
		FString Message = FString::Printf(InFormat, ##__VA_ARGS__); \
		UE_LOG(LogCPSDevice, Warning, TEXT("%s"), *Message); \
		return FCaptureProtocolError(MoveTemp(Message)); \
	}

#define CHECK_LOG_RETURN(InCondition, InFormat, ...) \
	if (InCondition) \
	{ \
		UE_LOG(LogCPSDevice, Warning, InFormat, ##__VA_ARGS__); \
		return; \
	}

FConnectionStateChangedEvent::FConnectionStateChangedEvent(EState InConnectionState)
	: UE::CaptureManager::FCaptureEvent(Name)
	, ConnectionState(InConnectionState)
{
}

FCPSEvent::FCPSEvent(TSharedPtr<UE::CaptureManager::FControlUpdate> InUpdateMessage)
	: FCaptureEvent(Name)
	, UpdateMessage(MoveTemp(InUpdateMessage))
{
}

FCPSStateEvent::FCPSStateEvent(UE::CaptureManager::FGetStateResponse InGetStateResponse)
	: FCaptureEvent(Name)
	, GetStateResponse(MoveTemp(InGetStateResponse))
{
}

TSharedPtr<FCPSDevice> FCPSDevice::MakeCPSDevice(FString InDeviceIpAddress, uint16 InDevicePort)
{
	TSharedPtr<FCPSDevice> CPSDevice = MakeShared<FCPSDevice>(FPrivateToken(), MoveTemp(InDeviceIpAddress), InDevicePort);
	CPSDevice->InitializeDelegates();

	return CPSDevice;
}

FCPSDevice::FCPSDevice(FCPSDevice::FPrivateToken,
					   FString InDeviceIpAddress,
					   uint16 InDevicePort)
	: TimerManager(GetTimerManager())
	, DeviceIpAddress(MoveTemp(InDeviceIpAddress))
	, DeviceControlPort(InDevicePort)
	, bIsConnected(false)
{
	RegisterEvent(FConnectionStateChangedEvent::Name); // Connection changed
	RegisterEvent(FCPSStateEvent::Name); // State update
	RegisterEvent(FCPSEvent::Name); // Other events
}

FCPSDevice::~FCPSDevice()
{
	Stop();
}

void FCPSDevice::InitializeDelegates()
{
	using namespace UE::CaptureManager;

	ConnThread = MakeUnique<FConnectionThread>(FConnectionThread::FOnProcess::CreateSP(this, &FCPSDevice::ConnectControlClient));

	RegisterForAllEvents();

	ControlMessenger.RegisterDisconnectHandler(FControlMessenger::FOnDisconnect::CreateSP(this, &FCPSDevice::OnDisconnect));
}

void FCPSDevice::InitiateConnect()
{
	StartConnectTimer();
}

void FCPSDevice::Stop()
{
	bool bIsConnectedLocal = bIsConnected.exchange(false);

	ConnThread->Empty();
	TimerManager->RemoveTimer(ConnectTimerHandle);

	ControlMessenger.Stop();

	if (bIsConnectedLocal)
	{
		PublishEvent<FConnectionStateChangedEvent>(FConnectionStateChangedEvent::EState::Disconnected);
	}
}

bool FCPSDevice::IsConnected()
{
	return bIsConnected.load();
}

UE::CaptureManager::TProtocolResult<void> FCPSDevice::StartRecording(FString SlateName,
																	 uint16 TakeNumber,
																	 TOptional<FString> Subject,
																	 TOptional<FString> Scenario,
																	 TOptional<TArray<FString>> Tags)
{
	using namespace UE::CaptureManager;

	if (!bIsConnected.load())
	{
		FString Message = FString::Format(TEXT("Device is not connected: {0}:{1}"), { DeviceIpAddress, FString::FromInt(DeviceControlPort) });
		return FCaptureProtocolError(MoveTemp(Message));
	}

	FStartRecordingTakeRequest Request(MoveTemp(SlateName),
									   TakeNumber,
									   MoveTemp(Subject),
									   MoveTemp(Scenario),
									   MoveTemp(Tags));

	TProtocolResult<FStartRecordingTakeResponse> Response = ControlMessenger.SendRequest(MoveTemp(Request));

	if (Response.HasError())
	{
		return Response.StealError();
	}

	return ResultOk;
}

UE::CaptureManager::TProtocolResult<void> FCPSDevice::StopRecording()
{
	using namespace UE::CaptureManager;

	if (!bIsConnected.load())
	{
		FString Message = FString::Format(TEXT("Device is not connected: {0}:{1}"), { DeviceIpAddress, FString::FromInt(DeviceControlPort) });
		return FCaptureProtocolError(MoveTemp(Message));
	}

	FStopRecordingTakeRequest Request;

	TProtocolResult<FStopRecordingTakeResponse> Response = ControlMessenger.SendRequest(MoveTemp(Request));

	if (Response.HasError())
	{
		return Response.StealError();
	}

	return ResultOk;
}

UE::CaptureManager::TProtocolResult<TArray<UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject>> FCPSDevice::FetchTakeList()
{
	using namespace UE::CaptureManager;

	if (!bIsConnected.load())
	{
		FString Message = FString::Format(TEXT("Device is not connected: {0}:{1}"), { DeviceIpAddress, FString::FromInt(DeviceControlPort) });
		return FCaptureProtocolError(MoveTemp(Message));
	}

	TProtocolResult<FGetTakeListResponse> TakeListRequestResult = ControlMessenger.SendRequest(FGetTakeListRequest());
	CHECK_LOG_RETURN_VAL(TakeListRequestResult.HasError(), TEXT("Failed to fetch the take list from the remote host."));

	FGetTakeListResponse TakeListResponse = TakeListRequestResult.StealValue();

	FGetTakeMetadataRequest TakeMetadataRequest(TakeListResponse.GetNames());

	TProtocolResult<FGetTakeMetadataResponse> TakeMetadataRequestResult = ControlMessenger.SendRequest(MoveTemp(TakeMetadataRequest));
	CHECK_LOG_RETURN_VAL(TakeMetadataRequestResult.HasError(), TEXT("Failed to fetch the take metadata from the remote host. Note: Please ensure you are using compatible versions of LLF and UE"));

	FGetTakeMetadataResponse TakeMetadataResponse = TakeMetadataRequestResult.StealValue();

	return TakeMetadataResponse.GetTakes();
}

UE::CaptureManager::TProtocolResult<UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject> FCPSDevice::FetchTake(const FString& InTakeName)
{
	using namespace UE::CaptureManager;

	if (!bIsConnected.load())
	{
		FString Message = FString::Format(TEXT("Device is not connected: {0}:{1}"), { DeviceIpAddress, FString::FromInt(DeviceControlPort) });
		return FCaptureProtocolError(MoveTemp(Message));
	}

	FGetTakeMetadataRequest TakeMetadataRequest({ InTakeName });

	TProtocolResult<FGetTakeMetadataResponse> TakeMetadataRequestResult = ControlMessenger.SendRequest(MoveTemp(TakeMetadataRequest));
	CHECK_LOG_RETURN_VAL(TakeMetadataRequestResult.HasError(), TEXT("Failed to fetch the take metadata from the remote host. Please ensure you are using compatible versions of LLF and UE"));

	FGetTakeMetadataResponse TakeMetadataResponse = TakeMetadataRequestResult.StealValue();

	TArray<FGetTakeMetadataResponse::FTakeObject> Take = TakeMetadataResponse.GetTakes();

	if (Take.IsEmpty())
	{
		return FCaptureProtocolError(FString::Format(TEXT("Failed to obtain the take with the specified name: {0}"), { InTakeName }));
	}

	check(Take.Num() == 1);

	return Take[0];
}

void FCPSDevice::AddTakeMetadata(UE::CaptureManager::FTakeId InId, UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject InTake)
{
	FScopeLock Lock(&Mutex);
	TakeMetadata.Add(InId, MoveTemp(InTake));
}

void FCPSDevice::RemoveTakeMetadata(UE::CaptureManager::FTakeId InId)
{
	FScopeLock Lock(&Mutex);
	TakeMetadata.Remove(InId);
}

UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject FCPSDevice::GetTake(UE::CaptureManager::FTakeId InId)
{
	FScopeLock Lock(&Mutex);
	return TakeMetadata[InId];
}

UE::CaptureManager::FTakeId FCPSDevice::GetTakeId(const FString& InTakeName)
{
	using namespace UE::CaptureManager;

	FScopeLock Lock(&Mutex);

	for (const TPair<FTakeId, FGetTakeMetadataResponse::FTakeObject>& TakeElement : TakeMetadata)
	{
		if (TakeElement.Value.Name == InTakeName)
		{
			return TakeElement.Key;
		}
	}

	return INDEX_NONE;
}

void FCPSDevice::StartExport(UE::CaptureManager::FTakeId InTakeId, TUniquePtr<UE::CaptureManager::FBaseStream> InStream)
{
	using namespace UE::CaptureManager;

	check(ExportClient);

	const FGetTakeMetadataResponse::FTakeObject& Take = GetTake(InTakeId);

	FExportClient::FTakeFileArray TakeFiles;
	TakeFiles.Reserve(Take.Files.Num());

	for (const FGetTakeMetadataResponse::FFileObject& File : Take.Files)
	{
		TakeFiles.Add({ File.Name, File.Length, 0 });
	}

	FExportClient::FTaskId TaskId = ExportClient->ExportTakeFiles(Take.Name, MoveTemp(TakeFiles), MoveTemp(InStream));
	IdMap.Add(InTakeId, TaskId);
}

void FCPSDevice::CancelExport(UE::CaptureManager::FTakeId InTakeId)
{
	check(IdMap.Contains(InTakeId));

	ExportClient->AbortExport(IdMap[InTakeId]);
}

void FCPSDevice::FetchThumbnails(TUniquePtr<UE::CaptureManager::FBaseStream> InStream)
{
	using namespace UE::CaptureManager;

	static constexpr FStringView FileName = TEXTVIEW("thumbnail.jpg");

	TMap<FString, FExportClient::FTakeFileArray> TakeFileArrayMap;

	FScopeLock Lock(&Mutex);

	for (const TPair<FTakeId, FGetTakeMetadataResponse::FTakeObject>& TakePair : TakeMetadata)
	{
		const FGetTakeMetadataResponse::FTakeObject& TakeObject = TakePair.Value;

		uint64 Length = 0;
		for (const FGetTakeMetadataResponse::FFileObject& FileObject : TakeObject.Files)
		{
			if (FileObject.Name == FileName)
			{
				Length = FileObject.Length;
			}
		}

		if (Length == 0)
		{
			continue;
		}

		FTakeFile TakeFile;
		TakeFile.FileName = FileName;
		TakeFile.Length = Length;
		TakeFile.Offset = 0;

		TakeFileArrayMap.Add(TakeObject.Name, { MoveTemp(TakeFile) });
	}

	// Unlock earlier as there is no need to lock the ExporFiles function
	Lock.Unlock();

	ExportClient->ExportFiles(MoveTemp(TakeFileArrayMap), MoveTemp(InStream));
}

void FCPSDevice::ConnectControlClient(FEmpty)
{
	using namespace UE::CaptureManager;

	if (bIsConnected.load())
	{
		return;
	}

	ON_SCOPE_EXIT
	{
		if (!bIsConnected.load())
		{
			ControlMessenger.Stop();
		}
	};

	if (ControlMessenger.Start(DeviceIpAddress, DeviceControlPort).HasError())
	{
		// TODO: Potentially add callback
		UE_LOG(LogCPSDevice, Verbose, TEXT("Failed to connect to %s:%d"), *DeviceIpAddress, DeviceControlPort);
		return;
	}

	CHECK_LOG_RETURN(ControlMessenger.StartSession().HasError(), TEXT("Failed to start session for the Control client. Please ensure you are using compatible versions of LLF and UE"));

	CHECK_LOG_RETURN(ControlMessenger.SendRequest(FSubscribeRequest()).HasError(), TEXT("Failed to subscribe to events for Control client."));

	TProtocolResult<FGetServerInformationResponse> GetServerInformationResult = ControlMessenger.GetServerInformation();
	CHECK_LOG_RETURN(GetServerInformationResult.HasError(), TEXT("Failed to fetch the Control server information"));
	FGetServerInformationResponse GetServerInformationResponse = GetServerInformationResult.StealValue();

	ExportClient = MakeUnique<FExportClient>(DeviceIpAddress, GetServerInformationResponse.GetExportPort());

	TProtocolResult<FGetStateResponse> GetStateResult = ControlMessenger.SendRequest(FGetStateRequest());
	CHECK_LOG_RETURN(GetStateResult.HasError(), TEXT("Failed to fetch the current state of the Control server"));

	FGetStateResponse GetStateResponse = GetStateResult.StealValue();
	PublishEvent<FCPSStateEvent>(MoveTemp(GetStateResponse));

	PublishEvent<FConnectionStateChangedEvent>(FConnectionStateChangedEvent::EState::Connected);

	bIsConnected.store(true);

	UE_LOG(LogCPSDevice, Display, TEXT("Connected to the CPS Device: %s:%d"), *DeviceIpAddress, DeviceControlPort);
}

void FCPSDevice::RegisterForAllEvents()
{
	using namespace UE::CaptureManager;

	ControlMessenger.RegisterUpdateHandler(CPS::AddressPaths::GTakeAdded, FControlUpdate::FOnUpdateMessage::CreateSP(this, &FCPSDevice::OnCPSEvent));
	ControlMessenger.RegisterUpdateHandler(CPS::AddressPaths::GTakeRemoved, FControlUpdate::FOnUpdateMessage::CreateSP(this, &FCPSDevice::OnCPSEvent));
	ControlMessenger.RegisterUpdateHandler(CPS::AddressPaths::GTakeUpdated, FControlUpdate::FOnUpdateMessage::CreateSP(this, &FCPSDevice::OnCPSEvent));
	ControlMessenger.RegisterUpdateHandler(CPS::AddressPaths::GRecordingStatus, FControlUpdate::FOnUpdateMessage::CreateSP(this, &FCPSDevice::OnCPSEvent));
	ControlMessenger.RegisterUpdateHandler(CPS::AddressPaths::GDiskCapacity, FControlUpdate::FOnUpdateMessage::CreateSP(this, &FCPSDevice::OnCPSEvent));
	ControlMessenger.RegisterUpdateHandler(CPS::AddressPaths::GBattery, FControlUpdate::FOnUpdateMessage::CreateSP(this, &FCPSDevice::OnCPSEvent));
	ControlMessenger.RegisterUpdateHandler(CPS::AddressPaths::GThermalState, FControlUpdate::FOnUpdateMessage::CreateSP(this, &FCPSDevice::OnCPSEvent));
}

void FCPSDevice::OnCPSEvent(TSharedPtr<UE::CaptureManager::FControlUpdate> InUpdateMessage)
{
	PublishEvent<FCPSEvent>(MoveTemp(InUpdateMessage));
}

void FCPSDevice::StartConnectTimer(float InDelay)
{
	if (!ConnectTimerHandle.IsValid())
	{
		ConnectTimerHandle = TimerManager->AddTimer(FTimerDelegate::CreateSP(this, &FCPSDevice::OnConnectTick), ConnectInterval, true, InDelay);
	}
}

void FCPSDevice::OnConnectTick()
{
	if (!bIsConnected.load())
	{
		UE_LOG(LogCPSDevice, Display, TEXT("Connecting to the CPS Device: %s:%d"), *DeviceIpAddress, DeviceControlPort);
		ConnThread->Add(FEmpty()); // Initiate connect
	}
	else
	{
		TimerManager->RemoveTimer(ConnectTimerHandle);
	}
}

void FCPSDevice::OnDisconnect(const FString& InCause)
{
	if (bIsConnected.exchange(false))
	{
		PublishEvent<FConnectionStateChangedEvent>(FConnectionStateChangedEvent::EState::Disconnected);
	}
	StartConnectTimer(ConnectInterval);
}

TSharedRef<UE::CaptureManager::FCaptureTimerManager> FCPSDevice::GetTimerManager()
{
	using namespace UE::CaptureManager;

	FCaptureUtilsModule& Module = FModuleManager::LoadModuleChecked<FCaptureUtilsModule>(TEXT("CaptureUtils"));
	return Module.GetTimerManager();
}