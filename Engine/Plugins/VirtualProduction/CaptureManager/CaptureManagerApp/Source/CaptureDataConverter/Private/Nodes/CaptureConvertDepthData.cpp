// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureConvertDepthData.h"

#include "Async/TaskProgress.h"
#include "Async/StopToken.h"

#include "CaptureManagerMediaRWModule.h"
#include "CaptureCopyProgressReporter.h"

#include "IImageWrapperModule.h"

#define LOCTEXT_NAMESPACE "CaptureConvertDepthData"

DEFINE_LOG_CATEGORY_STATIC(LogCaptureConvertDepthData, Log, All);

FCaptureConvertDepthData::FCaptureConvertDepthData(const FTakeMetadata::FVideo& InDepth,
												   const FString& InOutputDirectory,
												   const FCaptureConvertDataNodeParams& InParams,
												   const FCaptureConvertDepthOutputParams& InDepthParams)

	: FConvertDepthNode(InDepth, InOutputDirectory)
	, Params(InParams)
	, DepthParams(InDepthParams)
	, WritingQueue(UE::CaptureManager::TQueueRunner<FWritingContext>::FOnProcess::CreateRaw(this, &FCaptureConvertDepthData::OnWrite))
{
}

FCaptureConvertDepthData::~FCaptureConvertDepthData()
{
	WritingQueue.Empty();
}

FCaptureConvertDepthData::FResult FCaptureConvertDepthData::Run()
{
	using namespace UE::CaptureManager;

	if (Params.StopToken.IsStopRequested())
	{
		FText Message = LOCTEXT("CaptureConvertDepth_AbortedByUser", "Aborted by user");
		return MakeError(MoveTemp(Message));
	}

	if (!Depth.PathType.IsSet())
	{
		Depth.PathType = FTakeMetadataPathUtils::DetectPathType(Depth.Path);
		FString PathTypeString = FTakeMetadataPathUtils::PathTypeToString(Depth.PathType.GetValue());
		UE_LOG(LogCaptureConvertDepthData, Display, TEXT("PathType for %s is unspecified, setting to detected type %s"), *Depth.Path, *PathTypeString);
	}
	else
	{
		FTakeMetadataPathUtils::ValidatePathType(Depth.Path, Depth.PathType.GetValue());
	}

	if (Depth.PathType.IsSet() && Depth.PathType.GetValue() == FTakeMetadata::FVideo::EPathType::File)
	{
		return ConvertData();
	}
	
	return CopyData();
}

FCaptureConvertDepthData::FResult FCaptureConvertDepthData::ConvertData()
{
	using namespace UE::CaptureManager;

	if (Params.StopToken.IsStopRequested())
	{
		FText Message = LOCTEXT("CaptureConvertDepthData_AbortedByUser", "Aborted by user");
		return MakeError(MoveTemp(Message));
	}

	FTaskProgress::FTask Task = Params.TaskProgress->StartTask();

	const FString DepthFilePath = FPaths::ConvertRelativePathToFull(Params.TakeOriginDirectory, Depth.Path);
	FString TargetDirectory = OutputDirectory / Depth.Name;

	FCaptureManagerMediaRWModule& MediaRWModule =
		FModuleManager::LoadModuleChecked<FCaptureManagerMediaRWModule>("CaptureManagerMediaRW");

	TUniquePtr<IVideoReader> DepthReader = MediaRWModule.Get().CreateVideoReaderByFormat(Depth.Format);
	TValueOrError<TUniquePtr<IImageWriter>, FText> ImageWriterResult = MediaRWModule.Get().CreateImageWriter(TargetDirectory, TEXT("depth"), TEXT("exr"));

	if (!DepthReader || ImageWriterResult.HasError())
	{
		FText Message = FText::Format(LOCTEXT("CaptureConvertDepthData_UnsupportedFile", "Depth file format is unsupported {0}"), FText::FromString(DepthFilePath));
		return MakeError(MoveTemp(Message));
	}

	TOptional<FText> DepthReaderOpen = DepthReader->Open(DepthFilePath);
	if (DepthReaderOpen.IsSet())
	{
		return MakeError(MoveTemp(DepthReaderOpen.GetValue()));
	}

	TUniquePtr<IImageWriter> ImageWriter = ImageWriterResult.StealValue();

	ON_SCOPE_EXIT
	{
		DepthReader->Close();
		ImageWriter->Close();
	};

	TPromise<FResult> Promise;
	TFuture<FResult> Future = Promise.GetFuture();
	bIsDone = false;
	bool bShouldRun = true;

	while (bShouldRun)
	{
		TValueOrError<TUniquePtr<UE::CaptureManager::FMediaTextureSample>, FText> DepthSampleResult = DepthReader->Next();

		// Stream ended
		if (DepthSampleResult.HasValue() && !DepthSampleResult.GetValue().IsValid())
		{
			// Break when we set the nullptr value to the writer so it is aware of the ending
			bShouldRun = false;
		}

		FWritingContext Context;
		Context.ReadResult = MoveTemp(DepthSampleResult);
		Context.Writer = ImageWriter.Get();
		
		if (Depth.FramesCount.IsSet())
		{
			Context.TotalDuration = Depth.FramesCount.GetValue();
		}

		Context.Task = &Task;
		Context.DonePromise = &Promise;

		WritingQueue.Add(MoveTemp(Context));
	}

	FResult Result = Future.Get();
	check(bIsDone); // Check that writing thread finished

	return Result;
}

FCaptureConvertDepthData::FResult FCaptureConvertDepthData::CopyData()
{
	using namespace UE::CaptureManager;

	const FString DepthFolderPath = FPaths::ConvertRelativePathToFull(Params.TakeOriginDirectory, Depth.Path);

	IFileManager& FileManager = IFileManager::Get();
	if (!Depth.FramesCount.IsSet() || Depth.FramesCount.GetValue() == 0)
	{
		TArray<FString> FoundFiles;
		FileManager.FindFiles(FoundFiles, *DepthFolderPath, Depth.Format.IsEmpty() ? nullptr : *Depth.Format);
		Depth.FramesCount = FoundFiles.Num();

		if (!Depth.FramesCount.IsSet() || Depth.FramesCount.GetValue() == 0)
		{
			FText ExtensionPostfix = Depth.Format.IsEmpty() ? FText() : FText::Format(LOCTEXT("CaptureConvertDepth_Extension", " with specified extension .{0}"), FText::FromString(Depth.Format));
			FText Message = FText::Format(LOCTEXT("CaptureConvertDepth_EmptyData", "Copy depth data failed. No depth data found at {0}{1}"), FText::FromString(DepthFolderPath), ExtensionPostfix);
			UE_LOG(LogCaptureConvertDepthData, Error, TEXT("%s"), *Message.ToString());

			return MakeError(MoveTemp(Message));
		}
	}

	FTaskProgress::FTask Task = Params.TaskProgress->StartTask();
	FTaskProgress TaskProgress(Depth.FramesCount.GetValue(), FTaskProgress::FProgressReporter::CreateLambda([&Task](float InProgress)
	{
		Task.Update(InProgress);
	}));

	FString DestinationDirectory = OutputDirectory / Depth.Name;
	FCaptureConvertDepthData::FResult Result = MakeValue();
	IImageWrapperModule& ImageWrapperModule = FModuleManager::Get().LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	FileManager.IterateDirectoryRecursively(*DepthFolderPath, [this, &TaskProgress, &Result, DestinationDirectory, &FileManager, &ImageWrapperModule](const TCHAR* InFileName, bool bInIsDirectory)
	{
		if (bInIsDirectory)
		{
			return true;
		}

		if (ImageWrapperModule.GetImageFormatFromExtension(InFileName) != EImageFormat::EXR)
		{
			FText Message = LOCTEXT("CaptureConvertDepthData_UnsupportedFileFormat", "Unsupported file format");
			Result = MakeError(MoveTemp(Message));
			return false;
		}
		
		FTaskProgress::FTask Task = TaskProgress.StartTask();

		FCopyProgressReporter ProgressReporter(Task, Params.StopToken);

		FString Destination = DestinationDirectory / FPaths::GetCleanFilename(InFileName);

		uint32 CopyResult = FileManager.Copy(*Destination, InFileName, true, true, false, &ProgressReporter);

		if (CopyResult == COPY_Fail)
		{
			FText Message = LOCTEXT("CaptureConvertDepthData_CopyFailed", "Failed to copy the file");
			Result = MakeError(MoveTemp(Message));
			return false;
		}

		if (CopyResult == COPY_Canceled)
		{
			FText Message = LOCTEXT("CaptureConvertDepthData_AbortedByUser", "Aborted by user");
			Result = MakeError(MoveTemp(Message));
			return false;
		}

		return true;
	});

	return MakeValue();
}

void FCaptureConvertDepthData::OnWrite(FWritingContext InContext)
{
	if (bIsDone)
	{
		return;
	}

	TPromise<FResult>* DonePromise = InContext.DonePromise;

	if (InContext.ReadResult.HasError())
	{
		bIsDone = true;

		DonePromise->SetValue(MakeError(InContext.ReadResult.StealError()));
		return;
	}

	TUniquePtr<UE::CaptureManager::FMediaTextureSample> DepthSample = InContext.ReadResult.StealValue();

	// End of stream
	if (!DepthSample.IsValid())
	{
		bIsDone = true;

		DonePromise->SetValue(MakeValue());
		return;
	}

	IImageWriter* Writer = InContext.Writer;

	DepthSample->Rotation = DepthParams.Rotation;

	TOptional<FText> WriterResult = Writer->Append(DepthSample.Get());

	if (WriterResult.IsSet())
	{
		bIsDone = true;

		DonePromise->SetValue(MakeError(MoveTemp(WriterResult.GetValue())));

		return;
	}

	++CurrentFrame;

	if (InContext.TotalDuration.IsSet() && InContext.TotalDuration.GetValue() > 0)
	{
		// We can only update the progress if we know the total duration
		InContext.Task->Update((float)CurrentFrame / InContext.TotalDuration.GetValue());
	}

	if (Params.StopToken.IsStopRequested())
	{
		bIsDone = true;

		FText Message = LOCTEXT("LiveLinkConvertDepthNode_AbortedByUser", "Aborted by user");
		DonePromise->SetValue(MakeError(MoveTemp(Message)));
	}
}

#undef LOCTEXT_NAMESPACE