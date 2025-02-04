// Copyright Epic Games, Inc. All Rights Reserved.

#include "Archive/GenericArchiveCaptureSource.h"

#include "Archive/GenericArchiveCaptureSourceFactory.h"
#include "GenericCaptureSourceLog.h"

#include "CaptureSourceFrameworkModule.h"
#include "CaptureSourceDetailsCustomization.h"

#include "HAL/PlatformFileManager.h"

#include "CaptureCommunicationManagerModule.h"
#include "LiveLinkFaceMetadata.h"
#include "StereoCameraMetadataParseUtils.h"

#include "Settings/CaptureManagerSettings.h"

DEFINE_LOG_CATEGORY(LogGenericArchiveCaptureSource);

#define LOCTEXT_NAMESPACE "GenericArchiveCaptureSource"

namespace UE::CaptureManager::GenericArchiveCaptureSource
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

static FString GetOriginName(FTakeMetadataParserError::EOrigin InOrigin)
{
	switch (InOrigin)
	{
		case FTakeMetadataParserError::Reader:
			return TEXT("Reader");
		case FTakeMetadataParserError::Validator:
			return TEXT("Validator");
		case FTakeMetadataParserError::Parser:
		default:
			return TEXT("Parser");
	}
}

}

FGenericArchiveCaptureSource::FGenericArchiveCaptureSource(const FString& InName,
														   FString InStoragePath)
	: FCaptureSource(FGenericArchiveCaptureSourceFactory::Id, InName)
	, StoragePath(MoveTemp(InStoragePath))
	, CommunicationManager(UE::CaptureManager::GenericArchiveCaptureSource::GetCommunicationManager())
{
	using namespace UE::CaptureManager;

	TUniquePtr<FIngestCapability> Ingest = MakeUnique<FIngestCapability>();
	Ingest->SetImportTakeHandler(FCaptureSourceCapability::FCommandHandler::CreateRaw(this, &FGenericArchiveCaptureSource::ImportTakeHandler));
	Ingest->SetUpdateTakeListHandler(FCaptureSourceCapability::FCommandHandler::CreateRaw(this, &FGenericArchiveCaptureSource::UpdateTakeListHandler));
	Ingest->SetCancelHandler(FCaptureSourceCapability::FCommandHandler::CreateRaw(this, &FGenericArchiveCaptureSource::CancelImportHandler));

	AddCapability(Ingest.Get());
	OwnedCapabilities.Add(FIngestCapability::Name, MoveTemp(Ingest));
}

FGenericArchiveCaptureSource::~FGenericArchiveCaptureSource()
{
	Uploader = nullptr;

	CommunicationManager->RemoveUploader(GetGuid());

	Stop();
}

FCaptureVoidResult FGenericArchiveCaptureSource::Start()
{
	if (IFileManager::Get().DirectoryExists(*StoragePath))
	{
		PublishEvent<UE::CaptureManager::FReachableEvent>(true);
	}

	return MakeValue();
}

FCaptureVoidResult FGenericArchiveCaptureSource::Stop()
{
	PublishEvent<UE::CaptureManager::FReachableEvent>(false);

	return MakeValue();
}

void FGenericArchiveCaptureSource::ImportTakeHandler(TSharedPtr<FCommandBase> InCommand)
{
	using namespace UE::CaptureManager;

	TSharedPtr<FImportTakeCmd> ImportTakeCmd = StaticCastSharedPtr<FImportTakeCmd>(InCommand);

	FCommandBase::FValues CommandValues = ImportTakeCmd->GetParamValues();
	FTakeId TakeId = CommandValues[FIngestCapability::Id].Get<int64>();

	FIngestCapability* Capability = GetCapability<FIngestCapability>(FIngestCapability::Name);
	TOptional<FTakeMetadata> MaybeTakeMetadata = Capability->GetTakeMetadata(TakeId);
	if (!MaybeTakeMetadata.IsSet())
	{
		FString Message = TEXT("Failed to find the take metadata for the specified take");
		ImportTakeCmd->ProcessFinished(TakeId, MakeError(FIngestCapabilityError::InternalError, MoveTemp(Message)));
		return;
	}

	FTakeMetadata TakeMetadata = MoveTemp(MaybeTakeMetadata.GetValue());

	FString RelativeTakePath = RelativeTakePaths[TakeId];

	TSharedPtr<FTaskProgress> TaskProgress 
		= MakeShared<FTaskProgress>(2, FTaskProgress::FProgressReporter::CreateLambda([ImportTakeCmd](float InProgress)
	{
		FTakeId TakeId = ImportTakeCmd->GetParamValues()[FIngestCapability::Id].Get<int64>();
		ImportTakeCmd->ProgressReporter(TakeId, InProgress);
	}));

	FString TakeName = TakeMetadata.Slate + TEXT("_") + FString::FromInt(TakeMetadata.TakeNumber);
	FGuid TakeUploadId = FGuid::NewGuid();

	const FString TakeConversionDirectory = ImportTakeCmd->IngestOptions.Location;

	FCaptureDataConverterParams Params;
	Params.TakeName = TakeName;
	Params.TakeMetadata = TakeMetadata;
	Params.TakeOriginDirectory = FPaths::Combine(StoragePath, RelativeTakePath);
	Params.TakeOutputDirectory = FPaths::Combine(TakeConversionDirectory, TakeName + TEXT("_") + TakeUploadId.ToString());

	FCaptureDataConverterResult<void> Result = RunConversion(TakeId, ImportTakeCmd->IngestOptions, TaskProgress, Params);

	Converters.Remove(TakeId);

	if (Result.HasValue())
	{
		if (!Uploader.IsValid())
		{
			Uploader = CommunicationManager->GetUploader(GetGuid(),
														 GetName(),
														 FUploader::FUploadStateUpdate::CreateRaw(this, &FGenericArchiveCaptureSource::UploadTakeStateHandler),
														 FUploader::FUploadFinished::CreateRaw(this, &FGenericArchiveCaptureSource::UploadTakeFinished));
		}

		if (TSharedPtr<FUploader> SharedUploader = Uploader.Pin())
		{
			FScopeLock Lock(&Mutex);

			FTaskProgress::FTask UploadTask = TaskProgress->StartTask();

			ImportContexts.Add(TakeUploadId, { TakeName, ImportTakeCmd, TaskProgress, UploadTask });

			int32 Worker = SharedUploader->UploadTake(TakeUploadId, Params.TakeOutputDirectory, MoveTemp(TakeMetadata));
			WorkerForTake.Add(TakeId, Worker);
		}
		else
		{
			IFileManager::Get().DeleteDirectory(*Params.TakeOutputDirectory, false, true);

			FString Message = TEXT("Failed to upload take: Uploader not found");
			ImportTakeCmd->ProcessFinished(TakeId, MakeError(FIngestCapabilityError::InternalError, MoveTemp(Message)));
		}
	}
	else
	{
		IFileManager::Get().DeleteDirectory(*Params.TakeOutputDirectory, false, true);

		FCaptureDataConverterError Error = Result.StealError();

		FText Message = FText::Join(FText::FromString(TEXT("\n\r")), Error.GetErrors());

		ImportTakeCmd->ProcessFinished(TakeId, MakeError(FIngestCapabilityError::InternalError, Message.ToString()));
	}
}

void FGenericArchiveCaptureSource::UpdateTakeListHandler(TSharedPtr<FCommandBase> InCommand)
{
	using namespace UE::CaptureManager;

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

	FIngestCapability* IngestCapability = GetCapability<FIngestCapability>(FIngestCapability::Name);

	for (const FString& CurrentTakeFile : TakeMetadataFiles)
	{
		TOptional<FTakeMetadata> TakeInfoResult = ReadTake(CurrentTakeFile);

		if (TakeInfoResult.IsSet())
		{
			FTakeId TakeId = IngestCapability->AddTakeMetadata(TakeInfoResult.GetValue());
			FString CurrentDirectory = FPaths::GetPath(CurrentTakeFile);

			FString TakePath = CurrentDirectory.Right(CurrentDirectory.Len() - StoragePath.Len());
			FPaths::NormalizeDirectoryName(TakePath); // Removes trailing slash
			RelativeTakePaths.Add(TakeId, MoveTemp(TakePath));
		}
	}

	TSharedPtr<FUpdateTakeListCmd> Command = StaticCastSharedPtr<FUpdateTakeListCmd>(InCommand);
	Command->Callback(IngestCapability->GetTakeIds());
}

void FGenericArchiveCaptureSource::CancelImportHandler(TSharedPtr<FCommandBase> InCommand)
{
	using namespace UE::CaptureManager;

	FTakeId TakeId = InCommand->GetParamValue(FIngestCapability::Id).Get<int64>();

	if (TUniquePtr<FCaptureDataConverter>* Converter = Converters.Find(TakeId))
	{
		(*Converter)->Cancel();
	}

	int32 WorkerId = INDEX_NONE;

	{
		FScopeLock Lock(&Mutex);
		if (int32* WorkerIdElem = WorkerForTake.Find(TakeId))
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

			TMap<FGuid, FContext> FilteredMap = ImportContexts.FilterByPredicate([TakeId](const TPair<FGuid, FContext>& Item) -> bool
			{
				return Item.Value.ImportCmd->GetParamValue(FIngestCapability::Id).Get<int64>() == TakeId;
			});

			check(FilteredMap.Num() == 1);
			TMap<FGuid, FContext>::TConstIterator FoundContext = FilteredMap.CreateConstIterator();
			check(FoundContext);

			const FContext& Context = FoundContext->Value;

			const FString TakeDirectory = FPaths::Combine(Context.ImportCmd->IngestOptions.Location, 
														  Context.TakeName + TEXT("_") + FoundContext->Key.ToString());
			IFileManager::Get().DeleteDirectory(*TakeDirectory, false, true);

			Context.ImportCmd->ProcessFinished(TakeId, MakeError(FIngestCapabilityError::InternalError, "Aborted by user"));

			ImportContexts.Remove(FoundContext->Key);

			WorkerForTake.Remove(TakeId);
		}
	}
}

FCaptureDataConverterResult<void> FGenericArchiveCaptureSource::RunConversion(UE::CaptureManager::FTakeId InTakeId,
																			  const UE::CaptureManager::FIngestOptions& InIngestOptions,
																			  TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress,
																			  FCaptureDataConverterParams& InParams)
{
	using namespace UE::CaptureManager;

	FTaskProgress::FTask ConvertTask = InTaskProgress->StartTask();

	FCaptureConvertVideoOutputParams VideoParams;
	VideoParams.Format = InIngestOptions.Video.Format;
	VideoParams.ImageFileName = InIngestOptions.Video.FileNamePrefix;
	VideoParams.OutputPixelFormat = GenericArchiveCaptureSource::ConvertPixelFormat(InIngestOptions.Video.PixelFormat);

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
		FCaptureDataConverter::FProgressReporter::CreateLambda([ConvertTask](const float InProgress) mutable
	{
		ConvertTask.Update(InProgress);
	});

	TUniquePtr<FCaptureDataConverter>& Converter = Converters.FindOrAdd(InTakeId, MakeUnique<FCaptureDataConverter>());
	return Converter->Run(InParams, MoveTemp(ProgressReporter));
}

void FGenericArchiveCaptureSource::UploadTakeStateHandler(const FGuid& InTakeUploadId, double InProgress)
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

void FGenericArchiveCaptureSource::UploadTakeFinished(const FGuid& InTakeUploadId, const FString& InMessage, int32 InCode)
{
	using namespace UE::CaptureManager;

	if (!ensure(InTakeUploadId.IsValid()))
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

TOptional<FTakeMetadata> FGenericArchiveCaptureSource::ReadTake(const FString& InCurrentTakeFile)
{
	using namespace UE::CaptureManager;

	TValueOrError<FTakeMetadata, FTakeMetadataParserError> TakeMetadataResult = TakeMetadataParser.Parse(InCurrentTakeFile);
	FString CurrentDirectory = FPaths::GetPath(InCurrentTakeFile);

	if (TakeMetadataResult.HasError())
	{
		FTakeMetadataParserError ParserError = TakeMetadataResult.StealError();
		FString OriginName = GenericArchiveCaptureSource::GetOriginName(ParserError.Origin);

		FString Message =
			FString::Format(TEXT("Unable to parse take metadata file - {0} (Error origin: {1}): {2}"),
							{
								InCurrentTakeFile,
								ParserError.Message.ToString(),
								OriginName
							});

		UE_LOG(LogGenericArchiveCaptureSource, Warning, TEXT("%s"), *Message);

		UE_LOG(LogGenericArchiveCaptureSource, Display, TEXT("Checking backwards compatible take metadata formats"), *CurrentDirectory);

		TArray<FText> ValidationFailures;

		UE_LOG(LogGenericArchiveCaptureSource, Display, TEXT("Checking directory (%s) for pre UE 5.6 LiveLink take metadata format"), *CurrentDirectory);
		TOptional<FTakeMetadata> ParseOldMetadataResult = LiveLinkMetadata::ParseOldLiveLinkTakeMetadata(CurrentDirectory, ValidationFailures);

		if (ParseOldMetadataResult.IsSet())
		{
			return ParseOldMetadataResult.GetValue();
		}

		UE_LOG(LogGenericArchiveCaptureSource, Display, TEXT("Checking directory (%s) for pre UE 5.6 StereoCamera take metadata format"), *CurrentDirectory);
		ParseOldMetadataResult = StereoCameraMetadata::ParseOldStereoCameraMetadata(CurrentDirectory, ValidationFailures);

		if (ParseOldMetadataResult.IsSet())
		{
			return ParseOldMetadataResult.GetValue();
		}

		UE_LOG(LogGenericArchiveCaptureSource, Error, TEXT("Failed to parse take metadata file: %s"), *CurrentDirectory);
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

#undef LOCTEXT_NAMESPACE
