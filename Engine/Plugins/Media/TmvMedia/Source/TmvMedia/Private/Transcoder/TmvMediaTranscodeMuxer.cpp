// Copyright Epic Games, Inc. All Rights Reserved.

#include "Transcoder/TmvMediaTranscodeMuxer.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "TmvMediaLog.h"
#include "Transcoder/TmvMediaFrameMips.h"
#include "Transcoder/TmvMediaFrameProducer.h"
#include "Transcoder/TmvMediaTranscodeJob.h"
#include "Utils/TmvMediaPathUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TmvMediaTranscodeMuxer)

#define LOCTEXT_NAMESPACE "TmvMediaTranscodeMuxer"

int32 UTmvMediaTranscodeMuxer::OpenStream(UTmvMediaTranscodeJob* InParentJob, const FString& InStreamName, const FString& InExtension)
{
	if (!InParentJob)
	{
		return INDEX_NONE;
	}

	if (InStreamName.IsEmpty() || InExtension.IsEmpty())
	{
		const FText Message = FText::Format(LOCTEXT("InvalidStream", "Invalid stream name or extension (Name=\"{0}\", Ext=\"{1}\""),
			FText::FromString(InStreamName), FText::FromString(InExtension));
		UE_LOG(LogTmvMedia, Error, TEXT("TranscodeMuxer::OpenStream: %s."), *Message.ToString());
		UTmvMediaTranscodeJob::SafeReportError(InParentJob, Message);
		return INDEX_NONE;
	}

	const FString OutPath = InParentJob->Settings.GetAbsoluteOutputPath();

	if (OutPath.IsEmpty())
	{
		const FText Message = LOCTEXT("EmptyOutputPath", "OutputPath is empty");
		UE_LOG(LogTmvMedia, Error, TEXT("TranscodeMuxer::OpenStream: %s."), *Message.ToString());
		UTmvMediaTranscodeJob::SafeReportError(InParentJob, Message);
		return INDEX_NONE;
	}

	if (!FPaths::DirectoryExists(OutPath))
	{
		if (!FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*OutPath))
		{
			const FText Message = FText::Format(LOCTEXT("FailedCreateOutputDir", "Failed to create output directory \"{0}\""), FText::FromString(OutPath));
			UE_LOG(LogTmvMedia, Error, TEXT("TranscodeMuxer::OpenStream: %s."), *Message.ToString());
			UTmvMediaTranscodeJob::SafeReportError(InParentJob, Message);
			return INDEX_NONE;
		}
	}

	FScopeLock Lock(&StreamsCS);
	Streams.Add({InStreamName, InExtension});
	return Streams.Num() - 1;
}

void UTmvMediaTranscodeMuxer::ReceiveAccessUnit(
		UTmvMediaTranscodeJob* InParentJob,
		int32 InStreamId,
		const FTmvMediaFrameTimeInfo& InTimeInfo,
		TSharedPtr<TArray64<uint8>>&& InAccessUnit)
{
	if (!InAccessUnit.IsValid())
	{
		const FText Message = LOCTEXT("InvalidAccessUnit", "Null access unit");
		UE_LOG(LogTmvMedia, Error, TEXT("TranscodeMuxer::ReceiveAccessUnit: %s."), *Message.ToString());
		UTmvMediaTranscodeJob::SafeReportError(InParentJob, Message);
		return; 
	}

	if (InAccessUnit->Num() == 0)
	{
		UE_LOG(LogTmvMedia, Warning, TEXT("ReceiveAccessUnit: Empty access unit (stream %d, frame %d)."), InStreamId, InTimeInfo.FrameIndex);
		return;
	}

	FStreamInfo StreamInfo;
	{
		FScopeLock Lock(&StreamsCS);
		if (!Streams.IsValidIndex(InStreamId))
		{
			const FText Message = LOCTEXT("InvalidStreamId", "Invalid stream id");
			UE_LOG(LogTmvMedia, Error, TEXT("TranscodeMuxer::ReceiveAccessUnit: %s."), *Message.ToString());
			UTmvMediaTranscodeJob::SafeReportError(InParentJob, Message);
			return;
		}
		StreamInfo = Streams[InStreamId];
	}

	if (!InParentJob)
	{
		UE_LOG(LogTmvMedia, Error, TEXT("ReceiveAccessUnit: Invalid Transcode Job."));
		return;
	}

	// Remark: for a file sequence muxer, we don't need to synchronize (no common container) and
	// we can just write the file immediately.
	// For a container muxer, we need to keep the access units and re-order them. They can be
	// received out of order because of multiple worker threads. We would need to know the number of worker threads.
	const FString OutPath = InParentJob->Settings.GetAbsoluteOutputPath();
	const FString FileName = UE::TmvMedia::PathUtils::MakeFrameFilename(*StreamInfo.StreamName, InTimeInfo.FrameIndex, InParentJob->Settings.ZeroPadFrameNumbers, *StreamInfo.Extension);
	const FString FullFileName = FPaths::Combine(OutPath, FileName);

	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*FullFileName));
	if (File)
	{
		if (!File->Write(InAccessUnit->GetData(), InAccessUnit->Num()))
		{
			const FText Message = FText::Format(LOCTEXT("WriteFailed", "Failed to write access unit to file \"{0}\""), FText::FromString(FullFileName));
			UE_LOG(LogTmvMedia, Error, TEXT("TranscodeMuxer::ReceiveAccessUnit: %s."), *Message.ToString());
			UTmvMediaTranscodeJob::SafeReportError(InParentJob, Message);
		}
	}
	else
	{
		const FText Message = FText::Format(LOCTEXT("OpenFailed", "Failed to open output file for writing: \"{0}\""), FText::FromString(FullFileName));
		UE_LOG(LogTmvMedia, Error, TEXT("TranscodeMuxer::ReceiveAccessUnit: %s."), *Message.ToString());
		UTmvMediaTranscodeJob::SafeReportError(InParentJob, Message);
	}
}

#undef LOCTEXT_NAMESPACE