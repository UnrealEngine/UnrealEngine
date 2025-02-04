// Copyright Epic Games, Inc. All Rights Reserved.

#include "Live/GenericCPSCaptureSource.h"

#include "Live/GenericCPSCaptureSourceFactory.h"
#include "GenericCaptureSourceLog.h"

#include "CaptureSourceFrameworkModule.h"
#include "CaptureSourceDetailsCustomization.h"

#include "Capabilities/RecordingCapability.h"
#include "Capabilities/IngestCapability.h"

#include "Control/Messages/Constants.h"
#include "Control/Messages/ControlUpdate.h"

#include "CPS/CPSFileStream.h"
#include "CPS/CPSDataStream.h"

#include "LiveLinkFaceMetadata.h"
#include "StereoCameraMetadataParseUtils.h"

#include "CaptureCommunicationManagerModule.h"

#include "HAL/PlatformFileManager.h"

#include "Settings/CaptureManagerSettings.h"

DEFINE_LOG_CATEGORY(LogGenericCPSCaptureSource);

namespace UE::CaptureManager::GenericCPSCaptureSource
{

static TSharedRef<FCommunicationManager> GetCommunicationManager()
{
	FCaptureCommunicationManagerModule& CaptureCommunicationManagerModule =
		FModuleManager::LoadModuleChecked<FCaptureCommunicationManagerModule>("CaptureCommunicationManager");
	return CaptureCommunicationManagerModule.GetManager();
}

static EMediaTexturePixelFormat ConvertPixelFormat(EImagePixelFormat InImagePixelFormat)
{
	switch (InImagePixelFormat)
	{
		case EImagePixelFormat::U8_RGB:
			return EMediaTexturePixelFormat::U8_RGB;
		case EImagePixelFormat::U8_BGR:
			return EMediaTexturePixelFormat::U8_BGR;
		case EImagePixelFormat::U8_RGBA:
			return EMediaTexturePixelFormat::U8_RGBA;
		case EImagePixelFormat::U8_BGRA:
			return EMediaTexturePixelFormat::U8_BGRA;
		case EImagePixelFormat::U8_I444:
			return EMediaTexturePixelFormat::U8_I444;
		case EImagePixelFormat::U8_I420:
			return EMediaTexturePixelFormat::U8_I420;
		case EImagePixelFormat::U8_NV12:
			return EMediaTexturePixelFormat::U8_NV12;
		case EImagePixelFormat::U8_Mono:
			return EMediaTexturePixelFormat::U8_Mono;
		case EImagePixelFormat::U16_Mono:
			return EMediaTexturePixelFormat::U16_Mono;
		case EImagePixelFormat::F_Mono:
			return EMediaTexturePixelFormat::F_Mono;
		case EImagePixelFormat::Undefined:
		default:
			check(false);
			return EMediaTexturePixelFormat::Undefined;
	}
}

}

FGenericCPSCaptureSource::FGenericCPSCaptureSource(const FString& InName,
												   FString InIpAddress,
												   uint16 InPort)
	: FCaptureSource(FGenericCPSCaptureSourceFactory::Id, InName)
	, Device(FCPSDevice::MakeCPSDevice(MoveTemp(InIpAddress), InPort))
	, CommunicationManager(UE::CaptureManager::GenericCPSCaptureSource::GetCommunicationManager())
{
	using namespace UE::CaptureManager;

	TUniquePtr<FRecordingCapability> Recording = MakeUnique<FRecordingCapability>();

	Recording->SetStartRecordingHandler(FCaptureSourceCapability::FCommandHandler::CreateRaw(this, &FGenericCPSCaptureSource::RecordingCommandHandler));
	Recording->SetStopRecordingHandler(FCaptureSourceCapability::FCommandHandler::CreateRaw(this, &FGenericCPSCaptureSource::RecordingCommandHandler));

	AddCapability(Recording.Get());
	OwnedCapabilities.Add(FRecordingCapability::Name, MoveTemp(Recording));

	TUniquePtr<FIngestCapability> Ingest = MakeUnique<FIngestCapability>();
	Ingest->SetImportTakeHandler(FCaptureSourceCapability::FCommandHandler::CreateRaw(this, &FGenericCPSCaptureSource::ImportTakeHandler));
	Ingest->SetUpdateTakeListHandler(FCaptureSourceCapability::FCommandHandler::CreateRaw(this, &FGenericCPSCaptureSource::UpdateTakeListHandler));
	Ingest->SetCancelHandler(FCaptureSourceCapability::FCommandHandler::CreateRaw(this, &FGenericCPSCaptureSource::CancelImportHandler));

	AddCapability(Ingest.Get());
	OwnedCapabilities.Add(FIngestCapability::Name, MoveTemp(Ingest));

	Device->SubscribeToEvent(FConnectionStateChangedEvent::Name, FCaptureEventHandler(
		FCaptureEventHandler::Type::CreateRaw(this, &FGenericCPSCaptureSource::HandleConnectionChanged),
		EDelegateExecutionThread::AnyThread));

	Device->SubscribeToEvent(FCPSStateEvent::Name, FCaptureEventHandler(
		FCaptureEventHandler::Type::CreateRaw(this, &FGenericCPSCaptureSource::HandleCPSStateUpdate),
		EDelegateExecutionThread::AnyThread));

	Device->SubscribeToEvent(FCPSEvent::Name, FCaptureEventHandler(
		FCaptureEventHandler::Type::CreateRaw(this, &FGenericCPSCaptureSource::HandleCPSEvent),
		EDelegateExecutionThread::AnyThread));
}

FGenericCPSCaptureSource::~FGenericCPSCaptureSource()
{
	CommunicationManager->RemoveUploader(GetGuid());

	Stop();
}

FCaptureVoidResult FGenericCPSCaptureSource::Start()
{
	Device->InitiateConnect();

	return MakeValue();
}

FCaptureVoidResult FGenericCPSCaptureSource::Stop()
{
	Device->Stop();

	return MakeValue();
}

void FGenericCPSCaptureSource::RecordingCommandHandler(TSharedPtr<FCommandBase> InCommand)
{
	using namespace UE::CaptureManager;

	if (InCommand->GetName() == FRecordingCapability::StartRecordingCmd)
	{
		Device->StartRecording(InCommand->GetParamValue(FRecordingCapability::SlateName).Get<FString>(), 
							  InCommand->GetParamValue(FRecordingCapability::TakeNumber).Get<int64>());
	} 
	else 
	{
		Device->StopRecording();
	}
}

void FGenericCPSCaptureSource::ImportTakeHandler(TSharedPtr<FCommandBase> InCommand)
{
	using namespace UE::CaptureManager;

	TSharedPtr<FImportTakeCmd> ImportTake = StaticCastSharedPtr<FImportTakeCmd>(InCommand);

	FCommandBase::FValues CommandValues = ImportTake->GetParamValues();

	FTakeId TakeId = CommandValues[FIngestCapability::Id].Get<int64>();

	const FGetTakeMetadataResponse::FTakeObject& Take = Device->GetTake(TakeId);

	TSharedPtr<FTaskProgress> TaskProgress = MakeShared<FTaskProgress>
		(3, FTaskProgress::FProgressReporter::CreateLambda([ImportTake](float InProgress)
	{
		FTakeId TakeId = ImportTake->GetParamValues()[FIngestCapability::Id].Get<int64>();
		ImportTake->ProgressReporter(TakeId, InProgress);
	}));

	uint64 TotalSize = 0;
	for (const FGetTakeMetadataResponse::FFileObject& File : Take.Files)
	{
		TotalSize += File.Length;
	}

	const FString DownloadedStorage = GetDefault<UCaptureManagerSettings>()->DownloadDirectory.Path;

	FTaskProgress::FTask Task = TaskProgress->StartTask();

	TUniquePtr<FCPSFileStream> CPSStream = MakeUnique<FCPSFileStream>(DownloadedStorage, TotalSize);
	CPSStream->SetExportFinished(FCPSFileStream::FExportFinished::CreateRaw(this, &FGenericCPSCaptureSource::OnExportFinished, Take.Name, TakeId, TaskProgress, ImportTake));
	CPSStream->SetProgressHandler(FCPSFileStream::FReportProgress::CreateRaw(this, &FGenericCPSCaptureSource::OnExportProgressReport, Task));

	Device->StartExport(TakeId, MoveTemp(CPSStream));
}

void FGenericCPSCaptureSource::UpdateTakeListHandler(TSharedPtr<FCommandBase> InCommand)
{
	using namespace UE::CaptureManager;

	TProtocolResult<TArray<FGetTakeMetadataResponse::FTakeObject>> TakesResult = Device->FetchTakeList();

	if (TakesResult.HasError())
	{
		UE_LOG(LogGenericCPSCaptureSource, Error, TEXT("Failed to fetch take list: %s"), *TakesResult.StealError().GetMessage());
		return;
	}

	TSharedPtr<FUpdateTakeListCmd> Command = StaticCastSharedPtr<FUpdateTakeListCmd>(InCommand);

	TMap<FString, FTakeId> NameToIdMap;

	FIngestCapability* IngestCapability = GetCapability<FIngestCapability>(FIngestCapability::Name);
	for (const FGetTakeMetadataResponse::FTakeObject& Take : TakesResult.StealValue())
	{
		FTakeId TakeId = IngestCapability->AddTakeMetadata(ParseTakeMetadata(Take));
		Device->AddTakeMetadata(TakeId, Take);
		NameToIdMap.Add(Take.Name, TakeId);
	}

	FCPSDataStream::FFileExportFinished OnFileExportFinishedCallback = FCPSDataStream::FFileExportFinished::CreateLambda(
		[this, TakeNamesMap = MoveTemp(NameToIdMap), IngestCapability](const FString& InTakeName, TProtocolResult<FCPSDataStream::FData> InData)
	{
		if (InData.HasError())
		{
			UE_LOG(LogGenericCPSCaptureSource, Warning, TEXT("Failed to fetch thumbnail for take: %s"), *InTakeName);
			return;
		}

		FCPSDataStream::FData Data = InData.StealValue();

		if (const FTakeId* TakeId = TakeNamesMap.Find(InTakeName))
		{
			TOptional<FTakeMetadata> TakeMetadataOpt = IngestCapability->GetTakeMetadata(*TakeId);
			if (!TakeMetadataOpt.IsSet())
			{
				return;
			}

			FTakeMetadata TakeMetadata = TakeMetadataOpt.GetValue();

			TakeMetadata.Thumbnail = FTakeThumbnailData(MoveTemp(Data));

			IngestCapability->UpdateTakeMetadata(*TakeId, MoveTemp(TakeMetadata));

			IngestCapability->PublishTakeUpdatedEvent(*TakeId);
		}
	});

	TUniquePtr<FCPSDataStream> DataStream = MakeUnique<FCPSDataStream>(MoveTemp(OnFileExportFinishedCallback));

	Device->FetchThumbnails(MoveTemp(DataStream));

	Command->Callback(IngestCapability->GetTakeIds());
}

void FGenericCPSCaptureSource::CancelImportHandler(TSharedPtr<FCommandBase> InCommand)
{
	using namespace UE::CaptureManager;

	FTakeId Id = InCommand->GetParamValue(FIngestCapability::Id).Get<int64>();

	CancelImport(Id);
}

void FGenericCPSCaptureSource::CancelImport(UE::CaptureManager::FTakeId InTakeId)
{
	using namespace UE::CaptureManager;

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
			// Clicking stop bu tton at that moment will not enter if block above, as uploader does not exist, so in that case we have to manually cleanup the workspace and put UI in proper state.
			FScopeLock Lock(&Mutex);

			TMap<FGuid, FContext> FilteredMap = ImportContexts.FilterByPredicate([InTakeId](const TPair<FGuid, FContext>& Item) -> bool {
				return Item.Value.ImportCmd->GetParamValue(FIngestCapability::Id).Get<int64>() == InTakeId;
				});

			check(FilteredMap.Num() == 1);
			TMap<FGuid, FContext>::TConstIterator FoundContext = FilteredMap.CreateConstIterator();
			check(FoundContext);

			const FContext& Context = FoundContext->Value;

			const FString ConversionDirectory = FPaths::Combine(Context.ImportCmd->IngestOptions.Location, 
																Context.TakeName + TEXT("_") + FoundContext->Key.ToString());
			IFileManager::Get().DeleteDirectory(*ConversionDirectory, false, true);

			Context.ImportCmd->ProcessFinished(InTakeId, MakeError(FIngestCapabilityError::InternalError, "Aborted by user"));

			ImportContexts.Remove(FoundContext->Key);

			WorkerForTake.Remove(InTakeId);
		}
	}
}

void FGenericCPSCaptureSource::OnExportProgressReport(float InProgress,
													  UE::CaptureManager::FTaskProgress::FTask InTask)
{
	InTask.Update(InProgress);
}

void FGenericCPSCaptureSource::OnExportFinished(UE::CaptureManager::TProtocolResult<void> InResult,
												FString InTakeName,
												UE::CaptureManager::FTakeId InTakeId,
												TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
												TSharedPtr<UE::CaptureManager::FImportTakeCmd> InCmd)
{
	using namespace UE::CaptureManager;

	const FString DownloadedStorage = GetDefault<UCaptureManagerSettings>()->DownloadDirectory.Path;
	const FString DownloadedTake = FPaths::Combine(DownloadedStorage, InTakeName);

	if (InResult.HasValue())
	{
		// Blocking function
		ConvertData(InTakeName, InTakeId, InTaskProgress, InCmd);
	}
	else
	{
		TValueOrError<void, FIngestCapabilityError> Result = MakeError(FIngestCapabilityError::ECode::InternalError, InResult.GetError().GetMessage());

		InCmd->ProcessFinished(InTakeId, MoveTemp(Result));

		FScopeLock Lock(&Mutex);
	}

	IFileManager::Get().DeleteDirectory(*DownloadedTake, false, true);
}

void FGenericCPSCaptureSource::ConvertData(const FString& InTakeName,
										   UE::CaptureManager::FTakeId InTakeId,
										   TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
										   TSharedPtr<UE::CaptureManager::FImportTakeCmd> InImportCmd)
{
	using namespace UE::CaptureManager;

	check(InTaskProgress);
	check(InImportCmd);

	const FString DownloadedStorage = GetDefault<UCaptureManagerSettings>()->DownloadDirectory.Path;

	// Take metadata stored in the capability doesn't have enough information to convert the data
	// so we need to parse the downloaded take.json
	TOptional<FTakeMetadata> TakeMetadata = ParseTake(InTakeName);

	if (!TakeMetadata.IsSet())
	{
		InImportCmd->ProcessFinished(InTakeId, MakeError(FIngestCapabilityError::InternalError, TEXT("Failed to parse the take metadata")));
		return;
	}

	const FString TakeConversionDirectory = InImportCmd->IngestOptions.Location;

	FCaptureDataConverterParams Params;
	Params.TakeName = InTakeName;
	Params.TakeMetadata = MoveTemp(TakeMetadata.GetValue());
	Params.TakeOriginDirectory = FPaths::Combine(DownloadedStorage, InTakeName);
	Params.TakeOutputDirectory = FPaths::Combine(TakeConversionDirectory, InTakeName + TEXT("_") + GetGuid().ToString());

	FCaptureDataConverterResult<void> Result = RunConversion(InTakeId, InImportCmd->IngestOptions, InTaskProgress, Params);

	Converters.Remove(InTakeId);

	if (Result.HasValue())
	{
		FGuid TakeUploadId = FGuid::NewGuid();

		if (!Uploader.IsValid())
		{
			Uploader = CommunicationManager->GetUploader(GetGuid(),
														 GetName(),
														 FUploader::FUploadStateUpdate::CreateRaw(this, &FGenericCPSCaptureSource::UploadTakeStateHandler),
														 FUploader::FUploadFinished::CreateRaw(this, &FGenericCPSCaptureSource::UploadTakeFinished));
		}

		if (TSharedPtr<FUploader> SharedUploader = Uploader.Pin())
		{
			FScopeLock Lock(&Mutex);
			FTaskProgress::FTask UploadTask = InTaskProgress->StartTask();

			ImportContexts.Add(TakeUploadId, { InTakeName, InImportCmd, InTaskProgress, UploadTask });

			int32 Worker = SharedUploader->UploadTake(TakeUploadId, Params.TakeOutputDirectory, Params.TakeMetadata);

			WorkerForTake.Add(InTakeId, Worker);
		}
		else
		{
			IFileManager::Get().DeleteDirectory(*Params.TakeOutputDirectory, false, true);

			FString Message = TEXT("Failed to upload take: Uploader not found");
			InImportCmd->ProcessFinished(InTakeId, MakeError(FIngestCapabilityError::InternalError, MoveTemp(Message)));
		}
	}
	else
	{
		IFileManager::Get().DeleteDirectory(*Params.TakeOutputDirectory, false, true);

		FCaptureDataConverterError Error = Result.StealError();

		FText Message = FText::Join(FText::FromString(TEXT("\n\r")), Error.GetErrors());
		InImportCmd->ProcessFinished(InTakeId, MakeError(FIngestCapabilityError::InternalError, Message.ToString()));
	}
}

FCaptureDataConverterResult<void> FGenericCPSCaptureSource::RunConversion(UE::CaptureManager::FTakeId InTakeId,
																		  const UE::CaptureManager::FIngestOptions& InIngestOptions,
																		  TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
																		  FCaptureDataConverterParams& InParams)
{
	using namespace UE::CaptureManager;

	FTaskProgress::FTask ConvertTask = InTaskProgress->StartTask();

	FCaptureConvertVideoOutputParams VideoParams;
	VideoParams.Format = InIngestOptions.Video.Format;
	VideoParams.ImageFileName = InIngestOptions.Video.FileNamePrefix;
	VideoParams.OutputPixelFormat = GenericCPSCaptureSource::ConvertPixelFormat(InIngestOptions.Video.PixelFormat);

	InParams.VideoOutputParams = MoveTemp(VideoParams);

	FCaptureConvertAudioOutputParams AudioParams;
	AudioParams.Format = InIngestOptions.Audio.Format;
	AudioParams.AudioFileName = InIngestOptions.Audio.FileNamePrefix;

	InParams.AudioOutputParams = MoveTemp(AudioParams);

	FCaptureConvertDepthOutputParams DepthParams;
	DepthParams.ImageFileName = TEXT("depth");

	InParams.DepthOutputParams = MoveTemp(DepthParams);

	FCaptureConvertCalibrationOutputParams CalibrationParams;
	CalibrationParams.FileName = TEXT("calibration");

	InParams.CalibrationOutputParams = MoveTemp(CalibrationParams);

	FCaptureDataConverter::FProgressReporter ProgressReporter =
		FCaptureDataConverter::FProgressReporter::CreateLambda([this, ConvertTask](const float InProgress) mutable
	{
		ConvertTask.Update(InProgress);
	});

	TUniquePtr<FCaptureDataConverter>& Converter = Converters.FindOrAdd(InTakeId, MakeUnique<FCaptureDataConverter>());
	return Converter->Run(InParams, MoveTemp(ProgressReporter));
}

void FGenericCPSCaptureSource::UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress)
{
	check(InTakeUploadId.IsValid());

	if (!InTakeUploadId.IsValid())
	{
		return;
	}

	FScopeLock Lock(&Mutex);
	if (FContext* Context = ImportContexts.Find(InTakeUploadId))
	{
		Context->Task.Update(InProgress);
	}
}

void FGenericCPSCaptureSource::UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode)
{
	using namespace UE::CaptureManager;

	check(InTakeUploadId.IsValid());

	if (!InTakeUploadId.IsValid())
	{
		return;
	}

	FScopeLock Lock(&Mutex);
	if (const FContext* Context = ImportContexts.Find(InTakeUploadId))
	{
		const TSharedPtr<FImportTakeCmd>& ImportTakeCmd = Context->ImportCmd;
		check(ImportTakeCmd);

		if (!ImportTakeCmd)
		{
			return;
		}

		const bool bShouldCleanConversionDirectory = GetDefault<UCaptureManagerSettings>()->bShouldCleanConversionDirectory;
		if (bShouldCleanConversionDirectory)
		{
			const FString ConversionDirectory = FPaths::Combine(ImportTakeCmd->IngestOptions.Location, 
																Context->TakeName + TEXT("_") + InTakeUploadId.ToString());
			IFileManager::Get().DeleteDirectory(*ConversionDirectory, false, true);
		}

		FTakeId TakeId = ImportTakeCmd->GetParamValue(FIngestCapability::Id).Get<int64>();

		if (InMessage.IsEmpty())
		{
			ImportTakeCmd->ProcessFinished(TakeId, MakeValue());
		}
		else
		{
			ImportTakeCmd->ProcessFinished(TakeId, MakeError(FIngestCapabilityError::InternalError, InMessage));
		}


		ImportContexts.Remove(InTakeUploadId);

		WorkerForTake.Remove(TakeId);
	}
}

TOptional<FTakeMetadata> FGenericCPSCaptureSource::ParseTake(const FString& InTakeName)
{
	using namespace UE::CaptureManager;

	const FString DownloadedStorage = GetDefault<UCaptureManagerSettings>()->DownloadDirectory.Path;
	const FString DownloadedTake = FPaths::Combine(DownloadedStorage, InTakeName);

	TArray<FString> TakeFiles;
	IFileManager::Get().FindFiles(TakeFiles, *DownloadedTake, *FTakeMetadata::FileExtension);
	if (!TakeFiles.IsEmpty())
	{
		check(TakeFiles.Num() == 1);

		TValueOrError<FTakeMetadata, FTakeMetadataParserError> TakeMetadataResult = TakeMetadataParser.Parse(DownloadedTake / TakeFiles[0]);
		if (!TakeMetadataResult.HasError())
		{
			return TakeMetadataResult.StealValue();
		}
	}

	TArray<FText> ValidationFailures;
	UE_LOG(LogGenericCPSCaptureSource, Display, TEXT("Check if the directory (%s) contains a pre UE 5.6 LiveLink take metadata format"), *DownloadedTake);
	TOptional<FTakeMetadata> ParseOldMetadataResult = LiveLinkMetadata::ParseOldLiveLinkTakeMetadata(DownloadedTake, ValidationFailures);

	if (ParseOldMetadataResult.IsSet())
	{
		return ParseOldMetadataResult.GetValue();
	}

	UE_LOG(LogGenericCPSCaptureSource, Display, TEXT("Check if the directory (%s) contains a pre UE 5.6 StereoCamera take metadata format"), *DownloadedTake);
	ParseOldMetadataResult = StereoCameraMetadata::ParseOldStereoCameraMetadata(DownloadedTake, ValidationFailures);

	if (ParseOldMetadataResult.IsSet())
	{
		return ParseOldMetadataResult.GetValue();
	}

	UE_LOG(LogGenericCPSCaptureSource, Error, TEXT("Failed to parse take metadata file: %s"), *DownloadedTake);
	return {};
}

TArray<FString> FGenericCPSCaptureSource::ExtractFileNames(const UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject& InTake)
{
	TArray<FString> FileNames;

	for (const UE::CaptureManager::FGetTakeMetadataResponse::FFileObject& File : InTake.Files)
	{
		FileNames.Add(File.Name);
	}

	return FileNames;
}

void FGenericCPSCaptureSource::HandleConnectionChanged(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent)
{
	using namespace UE::CaptureManager;

	TSharedPtr<const FConnectionStateChangedEvent> Event = StaticCastSharedPtr<const FConnectionStateChangedEvent>(InEvent);

	PublishEvent<UE::CaptureManager::FReachableEvent>(Event->ConnectionState == FConnectionStateChangedEvent::EState::Connected);
}

void FGenericCPSCaptureSource::HandleCPSStateUpdate(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent)
{
	using namespace UE::CaptureManager;

	TSharedPtr<const FCPSStateEvent> Event = StaticCastSharedPtr<const FCPSStateEvent>(InEvent);

	FRecordingCapability* Recording = GetCapability<FRecordingCapability>(FRecordingCapability::Name);
	Recording->PublishRecordingEvent(Event->GetStateResponse.IsRecording());
}

void FGenericCPSCaptureSource::HandleCPSEvent(TSharedPtr<const UE::CaptureManager::FCaptureEvent> InEvent)
{
	using namespace UE::CaptureManager;

	TSharedPtr<const FCPSEvent> Event = StaticCastSharedPtr<const FCPSEvent>(InEvent);

	if (Event->UpdateMessage->GetAddressPath() == CPS::AddressPaths::GRecordingStatus)
	{
		TSharedPtr<FRecordingStatusUpdate> Update = StaticCastSharedPtr<FRecordingStatusUpdate>(Event->UpdateMessage);

		FRecordingCapability* Recording = GetCapability<FRecordingCapability>(FRecordingCapability::Name);
		Recording->PublishRecordingEvent(Update->IsRecording());
	}
	else if (Event->UpdateMessage->GetAddressPath() == CPS::AddressPaths::GTakeAdded)
	{ 
		TSharedPtr<const FTakeAddedUpdate> TakeAddedUpdate = StaticCastSharedPtr<const FTakeAddedUpdate>(Event->UpdateMessage);

		TProtocolResult<FGetTakeMetadataResponse::FTakeObject> FetchTakeResult = Device->FetchTake(TakeAddedUpdate->GetTakeName());

		if (FetchTakeResult.IsValid())
		{
			FGetTakeMetadataResponse::FTakeObject Take = FetchTakeResult.StealValue();

			FIngestCapability* IngestCapability = GetCapability<FIngestCapability>(FIngestCapability::Name);

			FTakeId TakeId = IngestCapability->AddTakeMetadata(ParseTakeMetadata(Take));
			Device->AddTakeMetadata(TakeId, MoveTemp(Take));

			IngestCapability->PublishTakeAddedEvent(TakeId);

			UE_LOG(LogGenericCPSCaptureSource, Display, TEXT("Take has been added: %s"), *TakeAddedUpdate->GetTakeName());
		}
	}
	else if (Event->UpdateMessage->GetAddressPath() == CPS::AddressPaths::GTakeRemoved)
	{
		TSharedPtr<const FTakeRemovedUpdate> TakeRemoveUpdate = StaticCastSharedPtr<const FTakeRemovedUpdate>(Event->UpdateMessage);

		FTakeId TakeId = Device->GetTakeId(TakeRemoveUpdate->GetTakeName());

		if (TakeId != INDEX_NONE)
		{
			CancelImport(TakeId);

			FIngestCapability* IngestCapability = GetCapability<FIngestCapability>(FIngestCapability::Name);

			IngestCapability->RemoveTakeMetadata(TakeId);
			Device->RemoveTakeMetadata(TakeId);

			IngestCapability->PublishTakeRemovedEvent(TakeId);
			
			UE_LOG(LogGenericCPSCaptureSource, Display, TEXT("Take has been removed: %s"), *TakeRemoveUpdate->GetTakeName());
		}
	}
	else
	{
		UE_LOG(LogGenericCPSCaptureSource, Display, TEXT("Event arrived that is currently not handled: %s"), *(Event->UpdateMessage->GetAddressPath()));
	}
}

FTakeMetadata FGenericCPSCaptureSource::ParseTakeMetadata(const UE::CaptureManager::FGetTakeMetadataResponse::FTakeObject& InTake)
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