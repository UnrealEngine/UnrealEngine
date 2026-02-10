// Copyright Epic Games, Inc. All Rights Reserved.

#include "Transcoder/TmvMediaTranscodeMuxer.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "TmvMediaLog.h"
#include "Transcoder/TmvMediaFrameMips.h"
#include "Transcoder/TmvMediaFrameProducer.h"
#include "Transcoder/TmvMediaTranscodeJob.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TmvMediaTranscodeMuxer)

int32 UTmvMediaTranscodeMuxer::OpenStream(UTmvMediaTranscodeJob* InParentJob, const FString& InStreamName, const FString& InExtension)
{
	if (!InParentJob)
	{
		return INDEX_NONE;
	}

	if (InStreamName.IsEmpty() || InExtension.IsEmpty())
	{
		UE_LOG(LogTmvMedia, Error, TEXT("OpenStream: Invalid stream name or extension (Name=\"%s\", Ext=\"%s\")"), *InStreamName, *InExtension);
		UTmvMediaTranscodeJob::SafeReportError(InParentJob);
		return INDEX_NONE;
	}

	const FString OutPath = InParentJob->Settings.OutputPath.Path;

	if (OutPath.IsEmpty())
	{
		UE_LOG(LogTmvMedia, Error, TEXT("OpenStream: OutputPath is empty."));
		UTmvMediaTranscodeJob::SafeReportError(InParentJob);
		return INDEX_NONE;
	}

	if (!FPaths::DirectoryExists(OutPath))
	{
		if (!FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*OutPath))
		{
			UE_LOG(LogTmvMedia, Error, TEXT("OpenStream: Failed to create output directory \"%s\""), *OutPath);
			UTmvMediaTranscodeJob::SafeReportError(InParentJob);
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
		UE_LOG(LogTmvMedia, Error, TEXT("ReceiveAccessUnit: Null access unit."));
		UTmvMediaTranscodeJob::SafeReportError(InParentJob);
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
			UE_LOG(LogTmvMedia, Error, TEXT("ReceiveAccessUnit: Invalid stream id."));
			UTmvMediaTranscodeJob::SafeReportError(InParentJob);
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
	const FString OutPath = InParentJob->Settings.OutputPath.Path;
	const FString FileName = FString::Printf(TEXT("%s%05d.%s"), *StreamInfo.StreamName, InTimeInfo.FrameIndex, *StreamInfo.Extension);
	const FString FullFileName = FPaths::Combine(OutPath, FPaths::MakeValidFileName(FileName));

	TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*FullFileName));
	if (File)
	{
		if (!File->Write(InAccessUnit->GetData(), InAccessUnit->Num()))
		{
			UE_LOG(LogTmvMedia, Error, TEXT("ReceiveAccessUnit: Failed to write access unit to file %s."), *FullFileName);
			UTmvMediaTranscodeJob::SafeReportError(InParentJob);
		}
	}
	else
	{
		UE_LOG(LogTmvMedia, Error, TEXT("ReceiveAccessUnit: Failed to open output file for writing: %s"), *FullFileName);
		UTmvMediaTranscodeJob::SafeReportError(InParentJob);
	}
}