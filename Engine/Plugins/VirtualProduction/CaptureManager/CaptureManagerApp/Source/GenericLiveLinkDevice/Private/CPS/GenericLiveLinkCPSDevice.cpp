// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericLiveLinkCPSDevice.h"

#include "CaptureCommunicationManagerModule.h"
#include "Settings/CaptureManagerSettings.h"

#include "ILiveLinkRecordingSessionInfo.h"

#include "Control/Messages/Constants.h"
#include "Control/Messages/ControlUpdate.h"

#include "CPS/Protocol/CPSDataStream.h"
#include "CPS/Protocol/CPSFileStream.h"

#include "LiveLinkFaceMetadata.h"
#include "StereoCameraMetadataParseUtils.h"

#include "Utils/GenericLiveLinkDeviceUtility.h"

UGenericLiveLinkCPSDeviceSettings* UGenericLiveLinkCPSDevice::GetSettings()
{
	return CastChecked<UGenericLiveLinkCPSDeviceSettings>(Settings);
}
const UGenericLiveLinkCPSDeviceSettings* UGenericLiveLinkCPSDevice::GetSettings() const
{
	return CastChecked<UGenericLiveLinkCPSDeviceSettings>(Settings);
}

TSubclassOf<ULiveLinkDeviceSettings> UGenericLiveLinkCPSDevice::StaticGetSettingsClass() const
{
	return UGenericLiveLinkCPSDeviceSettings::StaticClass();
}

FText UGenericLiveLinkCPSDevice::GetDisplayName() const
{
	return FText::FromString(GetSettings()->DisplayName);
}

EDeviceHealth UGenericLiveLinkCPSDevice::GetDeviceHealth() const
{
	return EDeviceHealth::Nominal;
}

FText UGenericLiveLinkCPSDevice::GetHealthText() const
{
	return FText::FromString("Example Health");
}

void UGenericLiveLinkCPSDevice::OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings)
{
	CastChecked<UGenericLiveLinkCPSDeviceSettings>(InSettings)->ConnectAction.DeviceGuid = InDeviceGuid;

	DeviceGuid = InDeviceGuid;

	CommunicationManager = UE::CaptureManager::Private::GetCommunicationManager();

	Super::OnDeviceAdded(InDeviceGuid, InSettings);
}

void UGenericLiveLinkCPSDevice::OnDeviceRemoved()
{
	RemoveAllTakes();

	ILiveLinkDeviceCapability_Connection::Execute_Disconnect(this);

	Super::OnDeviceRemoved();
}

void UGenericLiveLinkCPSDevice::OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::OnSettingChanged(InPropertyChangedEvent);
}

void UGenericLiveLinkCPSDevice::UpdateTakeListAsync_Implementation()
{
	using namespace UE::CaptureManager;

	RemoveAllTakes();

	TProtocolResult<TArray<FGetTakeMetadataResponse::FTakeObject>> TakesResult = Device->FetchTakeList();

	if (TakesResult.HasError())
	{
		return;
	}

	TMap<FString, FTakeId> NameToIdMap;

	for (const FGetTakeMetadataResponse::FTakeObject& Take : TakesResult.StealValue())
	{
		FTakeId TakeId = AddTake(ParseTakeMetadata(Take));
		Device->AddTakeMetadata(TakeId, Take);
		NameToIdMap.Add(Take.Name, TakeId);
	}

	FetchThumbnails(MoveTemp(NameToIdMap));

	ExecuteUpdateTakeListCallback(Execute_GetTakeIdentifiers(this));
}

void UGenericLiveLinkCPSDevice::RunIngestTakeAsync(int32 InTakeId, const UIngestCapability_Options* InIngestOptions)
{
	using namespace UE::CaptureManager;

	const FGetTakeMetadataResponse::FTakeObject& Take = Device->GetTake(InTakeId);

	static constexpr uint32 NumberOfTasks = 3; // Download, Convert, Upload

	TSharedPtr<FTaskProgress> TaskProgress = MakeShared<FTaskProgress>
		(NumberOfTasks, FTaskProgress::FProgressReporter::CreateLambda([this, TakeId = InTakeId](double InProgress)
	{
		ExecuteProcessProgressReporter(TakeId, InProgress);
	}));

	uint64 TotalSize = 0;
	for (const FGetTakeMetadataResponse::FFileObject& File : Take.Files)
	{
		TotalSize += File.Length;
	}

	const FString DownloadedStorage = GetDefault<UCaptureManagerSettings>()->DownloadDirectory.Path;

	FTaskProgress::FTask Task = TaskProgress->StartTask();

	TStrongObjectPtr<const UIngestCapability_Options> IngestOptions(InIngestOptions);

	TUniquePtr<FCPSFileStream> CPSStream = MakeUnique<FCPSFileStream>(DownloadedStorage, TotalSize);
	CPSStream->SetExportFinished(FCPSFileStream::FExportFinished::CreateUObject(this, &UGenericLiveLinkCPSDevice::OnExportFinished, Take.Name, InTakeId, TaskProgress, IngestOptions));
	CPSStream->SetProgressHandler(FCPSFileStream::FReportProgress::CreateUObject(this, &UGenericLiveLinkCPSDevice::OnExportProgressReport, Task));

	Device->StartExport(InTakeId, MoveTemp(CPSStream));
}

void UGenericLiveLinkCPSDevice::CancelIngest(int32 InTakeId)
{
	Device->CancelExport(InTakeId);

	if (TUniquePtr<FCaptureDataConverter>* Converter = Converters.Find(InTakeId))
	{
		(*Converter)->Cancel();
	}

	int32 WorkerId = INDEX_NONE;

	{
		FScopeLock Lock(&Mutex);
		if (int32* WorkerIdElem = WorkerForTake.Find(InTakeId))
		{
			WorkerId = *WorkerIdElem;
		}
	}

	if (WorkerId != INDEX_NONE)
	{
		if (TSharedPtr<FUploader> SharedUploader = Uploader.Pin())
		{
			SharedUploader->AbortUpload(WorkerId);
		}
		else
		{
			// If `UploadTakeFinished` is not called (eg. connection between LLH and UE broke), `Uploader` will be deleted, but UI will stay in state where import is in progress 99.9%.
			// Clicking stop button at that moment will not enter if block above, as uploader does not exist, so in that case we have to manually cleanup the workspace and put UI in proper state.
			FScopeLock Lock(&Mutex);

			TMap<FGuid, FContext> FilteredMap = ImportContexts.FilterByPredicate([InTakeId](const TPair<FGuid, FContext>& Item) -> bool
			{
				return Item.Value.TakeId == InTakeId;
			});

			check(FilteredMap.Num() == 1);
			TMap<FGuid, FContext>::TConstIterator FoundContext = FilteredMap.CreateConstIterator();
			check(FoundContext);

			const FContext& Context = FoundContext->Value;

			const FString TakeDirectory = FPaths::Combine(Context.IngestOptions->Location,
														  Context.TakeName + TEXT("_") + FoundContext->Key.ToString());
			IFileManager::Get().DeleteDirectory(*TakeDirectory, false, true);

			FString Message = TEXT("Aborted by user");
			ExecuteProcessFinishedReporter(InTakeId, MakeError(FIngestCapability_Error::AbortedByUser, MoveTemp(Message)));

			ImportContexts.Remove(FoundContext->Key);

			WorkerForTake.Remove(InTakeId);
		}
	}
}

ELiveLinkDeviceConnectionStatus UGenericLiveLinkCPSDevice::GetConnectionStatus_Implementation() const
{
	if (!Device)
	{
		return ELiveLinkDeviceConnectionStatus::Disconnected;
	}

	if (bIsConnecting)
	{
		return ELiveLinkDeviceConnectionStatus::Connecting;
	}
	else if (Device->IsConnected())
	{
		return ELiveLinkDeviceConnectionStatus::Connected;
	}

	return ELiveLinkDeviceConnectionStatus::Disconnected;
}

FString UGenericLiveLinkCPSDevice::GetHardwareId_Implementation() const
{
	return GetSettings()->IpAddress.IpAddressString;
}

bool UGenericLiveLinkCPSDevice::SetHardwareId_Implementation(const FString& HardwareID)
{
	return false;
}

bool UGenericLiveLinkCPSDevice::Connect_Implementation()
{
	UGenericLiveLinkCPSDeviceSettings* DeviceSettings = GetSettings();

	using namespace UE::CaptureManager;

	Device = FCPSDevice::MakeCPSDevice(DeviceSettings->IpAddress.IpAddressString, DeviceSettings->Port);
	
	Device->SubscribeToEvent(FConnectionStateChangedEvent::Name, FCaptureEventHandler(
		FCaptureEventHandler::Type::CreateUObject(this, &UGenericLiveLinkCPSDevice::HandleConnectionChanged),
		EDelegateExecutionThread::AnyThread));

	Device->SubscribeToEvent(FCPSStateEvent::Name, FCaptureEventHandler(
		FCaptureEventHandler::Type::CreateUObject(this, &UGenericLiveLinkCPSDevice::HandleCPSStateUpdate),
		EDelegateExecutionThread::AnyThread));

	Device->SubscribeToEvent(FCPSEvent::Name, FCaptureEventHandler(
		FCaptureEventHandler::Type::CreateUObject(this, &UGenericLiveLinkCPSDevice::HandleCPSEvent),
		EDelegateExecutionThread::AnyThread));

	Device->InitiateConnect();

	return true;
}

bool UGenericLiveLinkCPSDevice::Disconnect_Implementation()
{
	AsyncTask(ENamedThreads::AnyThread, [this]()
	{
		if (Device)
		{
			Device->Stop();
			Device->UnsubscribeAll();
			bIsConnecting = false;
			Device = nullptr;
		}
	});
	
	return true;
}

bool UGenericLiveLinkCPSDevice::StartRecording_Implementation()
{
	if (!Device)
	{
		return false;
	}

	using namespace UE::CaptureManager;

	ILiveLinkRecordingSessionInfo& SessionInfo = ILiveLinkRecordingSessionInfo::Get();
	if (SessionInfo.GetSlateName().IsEmpty() || SessionInfo.GetTakeNumber() == -1)
	{
		return false;
	}

	uint16 TakeNumber = static_cast<uint16>(SessionInfo.GetTakeNumber());
	TProtocolResult<void> Result = Device->StartRecording(SessionInfo.GetSlateName(), TakeNumber);

	return Result.HasValue();
}

bool UGenericLiveLinkCPSDevice::StopRecording_Implementation()
{
	if (!Device)
	{
		return false;
	}

	using namespace UE::CaptureManager;

	TProtocolResult<void> Result = Device->StopRecording();

	return Result.HasValue();
}

bool UGenericLiveLinkCPSDevice::IsRecording_Implementation() const
{
	return bIsRecording;
}

void UGenericLiveLinkCPSDevice::HandleConnectionChanged(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent)
{
	using namespace UE::CaptureManager;

	TSharedPtr<const FConnectionStateChangedEvent> Event = StaticCastSharedPtr<const FConnectionStateChangedEvent>(InEvent);

	if (Event->ConnectionState == FConnectionStateChangedEvent::EState::Connecting)
	{
		bIsConnecting = true;
	}
	else if (Event->ConnectionState == FConnectionStateChangedEvent::EState::Connected)
	{
		bIsConnecting = false;
	}

	auto GetConnectionState = [](FConnectionStateChangedEvent::EState InConnectionState) -> ELiveLinkDeviceConnectionStatus
	{
		switch (InConnectionState)
		{
			case FConnectionStateChangedEvent::EState::Connecting:
				return ELiveLinkDeviceConnectionStatus::Connecting;
			case FConnectionStateChangedEvent::EState::Connected:
				return ELiveLinkDeviceConnectionStatus::Connected;
			case FConnectionStateChangedEvent::EState::Disconnected:
			case FConnectionStateChangedEvent::EState::Unknown:
			default:
				return ELiveLinkDeviceConnectionStatus::Disconnected;
		}
	};

	ELiveLinkDeviceConnectionStatus ConnectionStatus = GetConnectionState(Event->ConnectionState);

	SetConnectionStatus(ConnectionStatus);
}

void UGenericLiveLinkCPSDevice::HandleCPSStateUpdate(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent)
{
	using namespace UE::CaptureManager;

	TSharedPtr<const FCPSStateEvent> Event = StaticCastSharedPtr<const FCPSStateEvent>(InEvent);

	bIsRecording = Event->GetStateResponse.IsRecording();
}

void UGenericLiveLinkCPSDevice::HandleCPSEvent(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent)
{
	using namespace UE::CaptureManager;

	TSharedPtr<const FCPSEvent> Event = StaticCastSharedPtr<const FCPSEvent>(InEvent);

	if (Event->UpdateMessage->GetAddressPath() == CPS::AddressPaths::GRecordingStatus)
	{
		TSharedPtr<FRecordingStatusUpdate> Update = StaticCastSharedPtr<FRecordingStatusUpdate>(Event->UpdateMessage);
		bIsRecording = Update->IsRecording();
	}
	else if (Event->UpdateMessage->GetAddressPath() == CPS::AddressPaths::GTakeAdded)
	{
		TSharedPtr<const FTakeAddedUpdate> TakeAddedUpdate = StaticCastSharedPtr<const FTakeAddedUpdate>(Event->UpdateMessage);

		TProtocolResult<FGetTakeMetadataResponse::FTakeObject> FetchTakeResult = Device->FetchTake(TakeAddedUpdate->GetTakeName());

		if (FetchTakeResult.IsValid())
		{
			FGetTakeMetadataResponse::FTakeObject Take = FetchTakeResult.StealValue();
			
			FString TakeName = Take.Name;

			FTakeId TakeId = AddTake(ParseTakeMetadata(Take));
			Device->AddTakeMetadata(TakeId, MoveTemp(Take));

			PublishEvent<FIngestCapability_TakeAddedEvent>(TakeId);

			FetchThumbnail(TakeName, TakeId);
		}
	}
	else if (Event->UpdateMessage->GetAddressPath() == CPS::AddressPaths::GTakeRemoved)
	{
		TSharedPtr<const FTakeRemovedUpdate> TakeRemoveUpdate = StaticCastSharedPtr<const FTakeRemovedUpdate>(Event->UpdateMessage);

		FTakeId TakeId = Device->GetTakeId(TakeRemoveUpdate->GetTakeName());

		if (TakeId != INDEX_NONE)
		{
			CancelIngest(TakeId);

			RemoveTake(TakeId);
			Device->RemoveTakeMetadata(TakeId);
			
			PublishEvent<FIngestCapability_TakeRemovedEvent>(TakeId);
		}
	}
}

FTakeMetadata UGenericLiveLinkCPSDevice::ParseTakeMetadata(const UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject& InTake)
{
	FTakeMetadata TakeMetadata;

	TakeMetadata.Slate = InTake.Slate;
	TakeMetadata.TakeNumber = InTake.TakeNumber;
	FDateTime DateTime = TakeMetadata.DateTime.Get(FDateTime());
	FDateTime::ParseIso8601(*InTake.DateTime, DateTime);
	TakeMetadata.DateTime = DateTime;

	FTakeMetadata::FVideo Video;
	Video.FrameRate = InTake.Video.FrameRate;
	Video.FramesCount = static_cast<uint32>(InTake.Video.Frames);
	Video.Format = TEXT("mov");
	Video.FrameHeight = InTake.Video.Height;
	Video.FrameWidth = InTake.Video.Width;

	TakeMetadata.Video.Add(MoveTemp(Video));

	return TakeMetadata;
}

void UGenericLiveLinkCPSDevice::OnExportProgressReport(float InProgress,
													   UE::CaptureManager::FTaskProgress::FTask InTask)
{
	InTask.Update(static_cast<double>(InProgress));
}

void UGenericLiveLinkCPSDevice::OnExportFinished(UE::CaptureManager::TProtocolResult<void> InResult,
												 FString InTakeName,
												 UE::CaptureManager::FTakeId InTakeId,
												 TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
												 TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions)
{
	using namespace UE::CaptureManager;

	const FString DownloadedStorage = GetDefault<UCaptureManagerSettings>()->DownloadDirectory.Path;
	const FString DownloadedTake = FPaths::Combine(DownloadedStorage, InTakeName);

	if (InResult.HasValue())
	{
		// Blocking function
		ConvertData(InTakeName, InTakeId, InTaskProgress, InIngestOptions);
	}
	else
	{
		TValueOrError<void, FIngestCapability_Error> Result = MakeError(FIngestCapability_Error::DownloaderError, InResult.GetError().GetMessage());

		ExecuteProcessFinishedReporter(InTakeId, MoveTemp(Result));
	}

	IFileManager::Get().DeleteDirectory(*DownloadedTake, false, true);
}

void UGenericLiveLinkCPSDevice::ConvertData(const FString& InTakeName,
											UE::CaptureManager::FTakeId InTakeId,
											TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
											TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions)
{
	using namespace UE::CaptureManager;

	check(InTaskProgress);
	check(InIngestOptions);

	const FString DownloadedStorage = GetDefault<UCaptureManagerSettings>()->DownloadDirectory.Path;

	// Take metadata stored in the capability doesn't have enough information to convert the data
	// so we need to parse the downloaded take.json
	TOptional<FTakeMetadata> TakeMetadata = ParseTake(InTakeName);

	if (!TakeMetadata.IsSet())
	{
		ExecuteProcessFinishedReporter(InTakeId, MakeError(FIngestCapability_Error::InternalError, TEXT("Failed to parse the take metadata")));
		return;
	}

	const FString TakeConversionDirectory = InIngestOptions->Location;
	FGuid TakeUploadId = FGuid::NewGuid();

	FCaptureDataConverterParams Params;
	Params.TakeName = InTakeName;
	Params.TakeMetadata = MoveTemp(TakeMetadata.GetValue());
	Params.TakeOriginDirectory = FPaths::Combine(DownloadedStorage, InTakeName);
	Params.TakeOutputDirectory = FPaths::Combine(TakeConversionDirectory, InTakeName + TEXT("_") + TakeUploadId.ToString());

	FCaptureDataConverterResult<void> Result = RunConversion(InTakeId, InIngestOptions, InTaskProgress, Params);

	Converters.Remove(InTakeId);

	if (Result.HasValue())
	{
		if (!Uploader.IsValid())
		{
			Uploader = CommunicationManager->GetUploader(DeviceGuid,
														 GetName(),
														 FUploader::FUploadStateUpdate::CreateUObject(this, &UGenericLiveLinkCPSDevice::UploadTakeStateHandler),
														 FUploader::FUploadFinished::CreateUObject(this, &UGenericLiveLinkCPSDevice::UploadTakeFinished));
		}

		if (TSharedPtr<FUploader> SharedUploader = Uploader.Pin())
		{
			FScopeLock Lock(&Mutex);
			FTaskProgress::FTask UploadTask = InTaskProgress->StartTask();

			ImportContexts.Add(TakeUploadId, { InTakeName, InTakeId, InIngestOptions, InTaskProgress, UploadTask });

			int32 Worker = SharedUploader->UploadTake(TakeUploadId, Params.TakeOutputDirectory, Params.TakeMetadata);

			WorkerForTake.Add(InTakeId, Worker);
		}
		else
		{
			IFileManager::Get().DeleteDirectory(*Params.TakeOutputDirectory, false, true);

			FString Message = TEXT("Failed to upload take: Uploader not found");
			ExecuteProcessFinishedReporter(InTakeId, MakeError(FIngestCapability_Error::UploaderNotFound, MoveTemp(Message)));
		}
	}
	else
	{
		FCaptureDataConverterError Error = Result.StealError();

		FText Message = FText::Join(FText::FromString(TEXT("\n\r")), Error.GetErrors());
		ExecuteProcessFinishedReporter(InTakeId,
									   MakeError(FIngestCapability_Error::ConversionError, Message.ToString()));
	}
}

FCaptureDataConverterResult<void> UGenericLiveLinkCPSDevice::RunConversion(int32 InTakeId,
																		   TStrongObjectPtr<const UIngestCapability_Options> InIngestOptions,
																		   TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
																		   FCaptureDataConverterParams& InParams)
{
	using namespace UE::CaptureManager;

	FTaskProgress::FTask ConvertTask = InTaskProgress->StartTask();

	FCaptureConvertVideoOutputParams VideoParams;
	VideoParams.Format = InIngestOptions->Video.Format;
	VideoParams.ImageFileName = InIngestOptions->Video.FileNamePrefix;
	VideoParams.OutputPixelFormat = Private::ConvertPixelFormat(InIngestOptions->Video.PixelFormat);

	InParams.VideoOutputParams = MoveTemp(VideoParams);

	FCaptureConvertAudioOutputParams AudioParams;
	AudioParams.Format = InIngestOptions->Audio.Format;
	AudioParams.AudioFileName = InIngestOptions->Audio.FileNamePrefix;

	InParams.AudioOutputParams = MoveTemp(AudioParams);

	FCaptureConvertDepthOutputParams DepthParams;
	DepthParams.ImageFileName = TEXT("depth");

	InParams.DepthOutputParams = MoveTemp(DepthParams);

	FCaptureConvertCalibrationOutputParams CalibrationParams;
	CalibrationParams.FileName = TEXT("calibration");

	InParams.CalibrationOutputParams = MoveTemp(CalibrationParams);

	FCaptureDataConverter::FProgressReporter ProgressReporter =
		FCaptureDataConverter::FProgressReporter::CreateLambda([ConvertTask](const double InProgress) mutable
															   {
																   ConvertTask.Update(InProgress);
															   });

	TUniquePtr<FCaptureDataConverter>& Converter = Converters.FindOrAdd(InTakeId, MakeUnique<FCaptureDataConverter>());
	return Converter->Run(InParams, MoveTemp(ProgressReporter));
}

void UGenericLiveLinkCPSDevice::UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress)
{
	if (!ensure(InTakeUploadId.IsValid()))
	{
		return;
	}

	FScopeLock Lock(&Mutex);
	if (FContext* Context = ImportContexts.Find(InTakeUploadId))
	{
		Context->Task.Update(InProgress);
	}
}

void UGenericLiveLinkCPSDevice::UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode)
{
	using namespace UE::CaptureManager;

	if (!ensure(InTakeUploadId.IsValid()))
	{
		return;
	}

	FScopeLock Lock(&Mutex);
	if (const FContext* Context = ImportContexts.Find(InTakeUploadId))
	{
		const bool bShouldCleanConversionDirectory = GetDefault<UCaptureManagerSettings>()->bShouldCleanConversionDirectory;
		if (bShouldCleanConversionDirectory)
		{
			const FString ConversionDirectory = FPaths::Combine(Context->IngestOptions->Location,
																Context->TakeName + TEXT("_") + InTakeUploadId.ToString());
			IFileManager::Get().DeleteDirectory(*ConversionDirectory, false, true);
		}

		if (InMessage.IsEmpty())
		{
			ExecuteProcessFinishedReporter(Context->TakeId, MakeValue());
		}
		else
		{
			ExecuteProcessFinishedReporter(Context->TakeId, MakeError(FIngestCapability_Error::UploaderError, InMessage));
		}

		ImportContexts.Remove(InTakeUploadId);

		WorkerForTake.Remove(Context->TakeId);
	}
}

TOptional<FTakeMetadata> UGenericLiveLinkCPSDevice::ParseTake(const FString& InTakeName)
{
	using namespace UE::CaptureManager;

	const FString DownloadedStorage = GetDefault<UCaptureManagerSettings>()->DownloadDirectory.Path;
	const FString DownloadedTake = FPaths::Combine(DownloadedStorage, InTakeName);

	TArray<FString> TakeFiles;
	IFileManager::Get().FindFiles(TakeFiles, *DownloadedTake, *FTakeMetadata::FileExtension);
	if (!TakeFiles.IsEmpty())
	{
		check(TakeFiles.Num() == 1);

		FTakeMetadataParser TakeMetadataParser;
		TValueOrError<FTakeMetadata, FTakeMetadataParserError> TakeMetadataResult = TakeMetadataParser.Parse(DownloadedTake / TakeFiles[0]);
		if (!TakeMetadataResult.HasError())
		{
			return TakeMetadataResult.StealValue();
		}
	}

	TArray<FText> ValidationFailures;
	TOptional<FTakeMetadata> ParseOldMetadataResult = LiveLinkMetadata::ParseOldLiveLinkTakeMetadata(DownloadedTake, ValidationFailures);

	if (ParseOldMetadataResult.IsSet())
	{
		return ParseOldMetadataResult.GetValue();
	}

	ParseOldMetadataResult = StereoCameraMetadata::ParseOldStereoCameraMetadata(DownloadedTake, ValidationFailures);

	if (ParseOldMetadataResult.IsSet())
	{
		return ParseOldMetadataResult.GetValue();
	}

	return {};
}

void UGenericLiveLinkCPSDevice::FetchThumbnail(const FString& InTakeName, UE::CaptureManager::FTakeId InTakeId)
{
	TMap<FString, UE::CaptureManager::FTakeId> NameToIdMap;
	NameToIdMap.Add(InTakeName, InTakeId);

	FetchThumbnails(MoveTemp(NameToIdMap));
}

void UGenericLiveLinkCPSDevice::FetchThumbnails(TMap<FString, UE::CaptureManager::FTakeId> InNameToIdMap)
{
	using namespace UE::CaptureManager;

	FCPSDataStream::FFileExportFinished OnFileExportFinishedCallback = FCPSDataStream::FFileExportFinished::CreateLambda(
		[this, NameToIdMap = MoveTemp(InNameToIdMap)](const FString& InTakeName, TProtocolResult<FCPSDataStream::FData> InData)
		{
			if (InData.HasError())
			{
				return;
			}

			FCPSDataStream::FData Data = InData.StealValue();

			if (const FTakeId* TakeId = NameToIdMap.Find(InTakeName))
			{
				TOptional<FTakeMetadata> TakeMetadataOpt = GetTakeMetadata(*TakeId);
				if (!TakeMetadataOpt.IsSet())
				{
					return;
				}

				FTakeMetadata TakeMetadata = TakeMetadataOpt.GetValue();
				TakeMetadata.Thumbnail = FTakeThumbnailData(MoveTemp(Data));

				UpdateTake(*TakeId, MoveTemp(TakeMetadata));

				PublishEvent<FIngestCapability_TakeUpdatedEvent>(*TakeId);
			}
		});

	TUniquePtr<FCPSDataStream> DataStream = MakeUnique<FCPSDataStream>(MoveTemp(OnFileExportFinishedCallback));

	Device->FetchThumbnails(MoveTemp(DataStream));
}
