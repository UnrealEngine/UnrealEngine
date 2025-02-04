// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericLiveLinkArchiveDevice.h"

#include "HAL/FileManager.h"
#include "CaptureCommunicationManagerModule.h"
#include "Settings/CaptureManagerSettings.h"

#include "Utils/GenericLiveLinkDeviceUtility.h"
#include "Utils/GenericLiveLinkDeviceLog.h"

#include "LiveLinkFaceMetadata.h"
#include "StereoCameraMetadataParseUtils.h"

DEFINE_LOG_CATEGORY(LogGenericLiveLinkArchiveDevice);

const UGenericLiveLinkArchiveDeviceSettings* UGenericLiveLinkArchiveDevice::GetSettings() const
{
	return CastChecked<UGenericLiveLinkArchiveDeviceSettings>(Settings);
}

TSubclassOf<ULiveLinkDeviceSettings> UGenericLiveLinkArchiveDevice::StaticGetSettingsClass() const
{
	return UGenericLiveLinkArchiveDeviceSettings::StaticClass();
}

FText UGenericLiveLinkArchiveDevice::GetDisplayName() const
{
	return FText::FromString(GetSettings()->DisplayName);
}

EDeviceHealth UGenericLiveLinkArchiveDevice::GetDeviceHealth() const
{
	return EDeviceHealth::Nominal;
}

FText UGenericLiveLinkArchiveDevice::GetHealthText() const
{
	return FText::FromString("Nominal");
}

void UGenericLiveLinkArchiveDevice::OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings)
{
	Super::OnDeviceAdded(InDeviceGuid, InSettings);

	DeviceGuid = InDeviceGuid;

	CommunicationManager = UE::CaptureManager::Private::GetCommunicationManager();

	UGenericLiveLinkArchiveDeviceSettings* ConfiguredSettings = CastChecked<UGenericLiveLinkArchiveDeviceSettings>(InSettings);
	FString Path = ConfiguredSettings->StoragePath.Path;

	if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
	{
		SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Connected);
	}
	else
	{
		SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnected);
	}
}

void UGenericLiveLinkArchiveDevice::OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::OnSettingChanged(InPropertyChangedEvent);

	if (GET_MEMBER_NAME_CHECKED(UGenericLiveLinkArchiveDeviceSettings, StoragePath) == InPropertyChangedEvent.GetMemberPropertyName())
	{
		FString Path = GetSettings()->StoragePath.Path;
		if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
		{
			SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Connected);
		}
		else
		{
			SetConnectionStatus(ELiveLinkDeviceConnectionStatus::Disconnected);
		}
	}
}

void UGenericLiveLinkArchiveDevice::UpdateTakeListAsync_Implementation()
{
	AsyncTask(ENamedThreads::AnyThread, [this]()
	{
		RemoveAllTakes();

		FString StoragePath = GetSettings()->StoragePath.Path;

		TArray<FString> TakeMetadataFiles;
		const bool bIterationResult = IFileManager::Get().IterateDirectoryRecursively(*StoragePath, [&](const TCHAR* InFileNameOrDirectory, bool bInIsDirectory)
		{
			if (!bInIsDirectory)
			{
				const FString CurrentFileName = FPaths::GetCleanFilename(InFileNameOrDirectory);
				if (CurrentFileName == TEXT("take.json"))
				{
					TakeMetadataFiles.Add(InFileNameOrDirectory);
				}
				else if (FPaths::GetExtension(CurrentFileName) == FTakeMetadata::FileExtension)
				{
					TakeMetadataFiles.Add(InFileNameOrDirectory);
				}
			}

			return true;
		});

		for (const FString& CurrentTakeFile : TakeMetadataFiles)
		{
			TOptional<FTakeMetadata> TakeInfoResult = ReadTake(CurrentTakeFile);

			if (TakeInfoResult.IsSet())
			{
				int32 TakeId = AddTake(TakeInfoResult.GetValue());
				FString CurrentDirectory = FPaths::GetPath(CurrentTakeFile);

				FString TakePath = CurrentDirectory.Right(CurrentDirectory.Len() - StoragePath.Len());
				FPaths::NormalizeDirectoryName(TakePath); // Removes trailing slash
				RelativeTakePaths.Add(TakeId, MoveTemp(TakePath));
			}
		}

		ExecuteUpdateTakeListCallback(Execute_GetTakeIdentifiers(this));
	});
}

void UGenericLiveLinkArchiveDevice::RunIngestTakeAsync(int32 InTakeId, const UIngestCapability_Options* InIngestOptions)
{
	AsyncTask(ENamedThreads::AnyThread, [this, 
			  TakeId = InTakeId, 
			  IngestOptions = TStrongObjectPtr<const UIngestCapability_Options>(InIngestOptions)]()
	{
		using namespace UE::CaptureManager;

		TOptional<FTakeMetadata> MaybeTakeMetadata = GetTakeMetadata(TakeId);
		if (!MaybeTakeMetadata.IsSet())
		{
			FString Message = TEXT("Failed to find the take metadata for the specified take");
			ExecuteProcessFinishedReporter(TakeId, MakeError(FIngestCapability_Error::InvalidArgument, MoveTemp(Message)));
			return;
		}

		FTakeMetadata TakeMetadata = MoveTemp(MaybeTakeMetadata.GetValue());

		FString RelativeTakePath = RelativeTakePaths[TakeId];

		static constexpr uint32 NumberOfTasks = 2; // Convert, Upload

		TSharedPtr<FTaskProgress> TaskProgress 
			= MakeShared<FTaskProgress>(NumberOfTasks, FTaskProgress::FProgressReporter::CreateLambda([this, TakeId](double InProgress)
		{
			ExecuteProcessProgressReporter(TakeId, InProgress);
		}));

		FString TakeName = TakeMetadata.Slate + TEXT("_") + FString::FromInt(TakeMetadata.TakeNumber);

		const FString TakeConversionDirectory = IngestOptions->Location;
		const FString StoragePath = GetSettings()->StoragePath.Path;

		FGuid TakeUploadId = FGuid::NewGuid();

		FCaptureDataConverterParams Params;
		Params.TakeName = TakeName;
		Params.TakeMetadata = TakeMetadata;
		Params.TakeOriginDirectory = FPaths::Combine(StoragePath, RelativeTakePath);
		Params.TakeOutputDirectory = FPaths::Combine(TakeConversionDirectory, TakeName + TEXT("_") + TakeUploadId.ToString());

		FCaptureDataConverterResult<void> Result = RunConversion(TakeId, IngestOptions, TaskProgress, Params);

		Converters.Remove(TakeId);

		if (Result.HasValue())
		{
			if (!Uploader.IsValid())
			{
				Uploader = CommunicationManager->GetUploader(DeviceGuid,
															 GetName(),
															 FUploader::FUploadStateUpdate::CreateUObject(this, &UGenericLiveLinkArchiveDevice::UploadTakeStateHandler),
															 FUploader::FUploadFinished::CreateUObject(this, &UGenericLiveLinkArchiveDevice::UploadTakeFinished));
			}

			if (TSharedPtr<FUploader> SharedUploader = Uploader.Pin())
			{
				FScopeLock Lock(&Mutex);

				FTaskProgress::FTask UploadTask = TaskProgress->StartTask();

				ImportContexts.Add(TakeUploadId, { TakeName, TakeId, IngestOptions, TaskProgress, UploadTask });

				int32 Worker = SharedUploader->UploadTake(TakeUploadId, Params.TakeOutputDirectory, MoveTemp(TakeMetadata));
				WorkerForTake.Add(TakeId, Worker);
			}
			else
			{
				IFileManager::Get().DeleteDirectory(*Params.TakeOutputDirectory, false, true);

				FString Message = TEXT("Failed to upload take: Uploader not found");
				ExecuteProcessFinishedReporter(TakeId, MakeError(FIngestCapability_Error::UploaderNotFound, MoveTemp(Message)));
			}
		}
		else
		{
			IFileManager::Get().DeleteDirectory(*Params.TakeOutputDirectory, false, true);

			FCaptureDataConverterError Error = Result.StealError();

			FText Message = FText::Join(FText::FromString(TEXT("\n\r")), Error.GetErrors());
			ExecuteProcessFinishedReporter(TakeId, 
										   MakeError(FIngestCapability_Error::ConversionError, Message.ToString()));
		}
	});
}

void UGenericLiveLinkArchiveDevice::CancelIngest(int32 InTakeId)
{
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

ELiveLinkDeviceConnectionStatus UGenericLiveLinkArchiveDevice::GetConnectionStatus_Implementation() const
{
	const UGenericLiveLinkArchiveDeviceSettings* DeviceSettings = GetSettings();
	FString Path = DeviceSettings->StoragePath.Path;

	if (!Path.IsEmpty() && FPaths::DirectoryExists(Path))
	{
		return ELiveLinkDeviceConnectionStatus::Connected;
	}

	return ELiveLinkDeviceConnectionStatus::Disconnected;
}

FString UGenericLiveLinkArchiveDevice::GetHardwareId_Implementation() const
{
	return FPlatformMisc::GetDeviceId();
}

bool UGenericLiveLinkArchiveDevice::SetHardwareId_Implementation(const FString& HardwareID)
{
	return false;
}

bool UGenericLiveLinkArchiveDevice::Connect_Implementation()
{
	return true;
}

bool UGenericLiveLinkArchiveDevice::Disconnect_Implementation()
{
	return true;
}

FCaptureDataConverterResult<void> UGenericLiveLinkArchiveDevice::RunConversion(int32 InTakeId,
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

void UGenericLiveLinkArchiveDevice::UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress)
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

void UGenericLiveLinkArchiveDevice::UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode)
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

TOptional<FTakeMetadata> UGenericLiveLinkArchiveDevice::ReadTake(const FString& InCurrentTakeFile)
{
	using namespace UE::CaptureManager;

	FTakeMetadataParser TakeMetadataParser;
	TValueOrError<FTakeMetadata, FTakeMetadataParserError> TakeMetadataResult = TakeMetadataParser.Parse(InCurrentTakeFile);
	FString CurrentDirectory = FPaths::GetPath(InCurrentTakeFile);

	if (TakeMetadataResult.HasError())
	{
		FTakeMetadataParserError ParserError = TakeMetadataResult.StealError();
		FString OriginName = UE::CaptureManager::Private::ErrorOriginToString(ParserError.Origin);

		FString Message =
			FString::Format(TEXT("Unable to parse take metadata file - {0} (Error origin: {1}): {2}"),
							{
								InCurrentTakeFile,
								ParserError.Message.ToString(),
								OriginName
							});

		UE_LOG(LogGenericLiveLinkArchiveDevice, Warning, TEXT("%s"), *Message);

		UE_LOG(LogGenericLiveLinkArchiveDevice, Display, TEXT("Checking backwards compatible take metadata formats"), *CurrentDirectory);

		TArray<FText> ValidationFailures;

		UE_LOG(LogGenericLiveLinkArchiveDevice, Display, TEXT("Checking directory (%s) for pre UE 5.6 LiveLink take metadata format"), *CurrentDirectory);
		TOptional<FTakeMetadata> ParseOldMetadataResult = LiveLinkMetadata::ParseOldLiveLinkTakeMetadata(CurrentDirectory, ValidationFailures);

		if (ParseOldMetadataResult.IsSet())
		{
			return ParseOldMetadataResult.GetValue();
		}

		UE_LOG(LogGenericLiveLinkArchiveDevice, Display, TEXT("Checking directory (%s) for pre UE 5.6 StereoCamera take metadata format"), *CurrentDirectory);
		ParseOldMetadataResult = StereoCameraMetadata::ParseOldStereoCameraMetadata(CurrentDirectory, ValidationFailures);

		if (ParseOldMetadataResult.IsSet())
		{
			return ParseOldMetadataResult.GetValue();
		}

		UE_LOG(LogGenericLiveLinkArchiveDevice, Error, TEXT("Failed to parse take metadata file: %s"), *CurrentDirectory);

		return {};
	}

	FTakeMetadata& TakeMetadata = TakeMetadataResult.GetValue();

	TOptional<FString> ThumbnailPath = TakeMetadata.Thumbnail.GetThumbnailPath();
	if (ThumbnailPath.IsSet())
	{
		if (FPaths::IsRelative(*ThumbnailPath))
		{
			TakeMetadata.Thumbnail = FTakeThumbnailData(FPaths::ConvertRelativePathToFull(CurrentDirectory, *ThumbnailPath));
		}
	}

	if (!TakeMetadata.Video.IsEmpty())
	{
		for (FTakeMetadata::FVideo& Video : TakeMetadata.Video)
		{
			if (FPaths::IsRelative(*Video.Path))
			{
				Video.Path = FPaths::ConvertRelativePathToFull(CurrentDirectory, *Video.Path);
			}
		}
	}

	if (!TakeMetadata.Depth.IsEmpty())
	{
		for (FTakeMetadata::FVideo& Depth : TakeMetadata.Depth)
		{
			if (FPaths::IsRelative(*Depth.Path))
			{
				Depth.Path = FPaths::ConvertRelativePathToFull(CurrentDirectory, *Depth.Path);
			}
		}
	}

	if (!TakeMetadata.Audio.IsEmpty())
	{
		for (FTakeMetadata::FAudio& Audio : TakeMetadata.Audio)
		{
			if (FPaths::IsRelative(*Audio.Path))
			{
				Audio.Path = FPaths::ConvertRelativePathToFull(CurrentDirectory, *Audio.Path);
			}
		}
	}

	if (!TakeMetadata.Calibration.IsEmpty())
	{
		for (FTakeMetadata::FCalibration& Calib : TakeMetadata.Calibration)
		{
			if (FPaths::IsRelative(*Calib.Path))
			{
				Calib.Path = FPaths::ConvertRelativePathToFull(CurrentDirectory, *Calib.Path);
			}
		}
	}

	return TakeMetadataResult.StealValue();
}