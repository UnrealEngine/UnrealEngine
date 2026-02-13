// Copyright Epic Games, Inc. All Rights Reserved.

#include "Transcoder/TmvMediaTranscodeJob.h"

#include "MediaSource.h"
#include "Misc/Paths.h"
#include "TmvMediaLog.h"
#include "Transcoder/ITmvMediaTranscodeJobManager.h"
#include "Transcoder/TmvMediaFrameProducer.h"
#include "Utils/TmvMediaUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TmvMediaTranscodeJob)

#define LOCTEXT_NAMESPACE "TmvMediaTranscodeJob"

namespace UE::TmvMedia::Transcode
{
	// Duplicated from: UImgMediaSource::ExpandSequencePathTokens.
	// todo: Have some common "file" media source functions to centralize path handling.
	FString ExpandSequencePathTokens(const FString& InPath)
	{
		return InPath
			.Replace(TEXT("{engine_dir}"), *FPaths::ConvertRelativePathToFull(FPaths::EngineDir()))
			.Replace(TEXT("{project_dir}"), *FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()))
			;
	}
	
	FString ConvertPathToFull(const FString& InRelativeOrAbsolutePath)
	{
		// Expand the common known path tokens (potentially used in ImgMediaSource).
		FString RelativeOrAbsolutePathExpanded = ExpandSequencePathTokens(InRelativeOrAbsolutePath);
		
		// If the path is already relative.
		if (FPaths::IsRelative(RelativeOrAbsolutePathExpanded) || RelativeOrAbsolutePathExpanded.StartsWith("./"))
		{
			const TArray<FString> PossibleBasePaths =
			{
				FPaths::ProjectContentDir(),
				FPaths::ProjectDir()
			};

			for (const FString& BasePath : PossibleBasePaths)
			{
				const FString BasePathFull = FPaths::ConvertRelativePathToFull(BasePath);
				const FString PossiblePath = FPaths::ConvertRelativePathToFull(FPaths::Combine(BasePathFull, RelativeOrAbsolutePathExpanded));
				if (FPaths::FileExists(PossiblePath))
				{
					return PossiblePath;
				}
			}
		}

		// Just try to make it absolute (in case it was still relative to binary).
		return FPaths::ConvertRelativePathToFull(RelativeOrAbsolutePathExpanded);
	}
}


FString FTmvMediaTranscodeJobSettings::GetInputPath() const
{
	if (InputSource == ETmvMediaTranscodeInputSource::File)
	{
		return InputPath.FilePath;
	}

	// Returns the input path.
	return InputMediaSource.ToString();
}

FString FTmvMediaTranscodeJobSettings::GetAbsoluteInputPath() const
{
	if (InputSource == ETmvMediaTranscodeInputSource::File)
	{
		return UE::TmvMedia::Transcode::ConvertPathToFull(InputPath.FilePath);
	}

	// Get the media file from the media source.
	if (UMediaSource* MediaSource = InputMediaSource.LoadSynchronous())
	{
		FString Url = MediaSource->GetUrl();

		// Clean up to get just the filename.
		const FString FilePrefix(TEXT("file://"));
		const FString ImgPrefix(TEXT("img://"));

		if (Url.StartsWith(FilePrefix))
		{
			return UE::TmvMedia::Transcode::ConvertPathToFull(Url.RightChop(FilePrefix.Len()));
		}
		
		if (Url.StartsWith(ImgPrefix))
		{
			// Img Media only keeps the directory. For image sequence producer, it will then search for files in that directory.
			return UE::TmvMedia::Transcode::ConvertPathToFull(Url.RightChop(ImgPrefix.Len()));
		}

		UE_LOG(LogTmvMedia, Error, TEXT("Media Source \"%s\" is not a supported codec for transcoding."), *Url);
	}
	else
	{
		UE_LOG(LogTmvMedia, Error, TEXT("Unable to load asset \"%s\"."), *InputMediaSource.ToString());
	}

	return FString();
}


bool FTmvMediaTranscodeJobSettings::IsInputPathSet() const
{
	if (InputSource == ETmvMediaTranscodeInputSource::File)
	{
		return InputPath.FilePath.IsEmpty() == false;
	}

	return InputMediaSource.IsNull() == false;
}

bool FTmvMediaTranscodeJobSettings::IsOutputPathSet() const
{
	return OutputPath.Path.IsEmpty() == false;
}

UTmvMediaTranscodeJob::UTmvMediaTranscodeJob()
{
	if(!HasAnyFlags(RF_ClassDefaultObject))
	{
		ITmvMediaTranscodeJobManager::SafeRegisterTranscodeJob(this);
	}
}

void UTmvMediaTranscodeJob::SetId(const FGuid& InId)
{
	Id = InId;
	ITmvMediaTranscodeJobManager::SafeRegisterTranscodeJob(this);
}

bool UTmvMediaTranscodeJob::Start(double InCurrentTime)
{
	UE_LOG(LogTmvMedia, Verbose, TEXT("Transcode Job for \"%s\" Started."), *Settings.GetInputPath());
	
	JobStatus = ETmvMediaTranscodeJobStatus::Running;
	StopReason = ETmvMediaTranscodeJobStopReason::None;
	bIsError = false;
	JobStats = FTmvMediaTranscodingJobStats();
	JobStats.StartTime = InCurrentTime;

	UTmvMediaFrameProducer* FrameProducer = GetStage<UTmvMediaFrameProducer>();
	if (!FrameProducer)
	{
		UE_LOG(LogTmvMedia, Error, TEXT("Transcode Job for \"%s\" failed to start: missing the Frame Producer stage."), *Settings.GetInputPath());
		return false;
	}

	// Start all consumer stages first.
	for (UTmvMediaTranscodeStage* Stage : Stages)
	{
		if (Stage != FrameProducer)
		{
			if (!Stage->Start(this))
			{
				JobStatus = ETmvMediaTranscodeJobStatus::Stopped;
				OnStopped(InCurrentTime);
				bIsError = true;
				return false;
			}
		}
	}

	// Start the producer last.
	if (!FrameProducer->Start(this))
	{
		JobStatus = ETmvMediaTranscodeJobStatus::Stopped;
		OnStopped(InCurrentTime);
		bIsError = true;
	}

	return IsRunning();
}

void UTmvMediaTranscodeJob::OnStopped(double InCurrentTime)
{
	JobStats.StopTime = InCurrentTime;

	SafeBroadcastJobFinished(this);
	
	if (Notification.IsValid())
	{
		bool bIsCompleted;
		{
			FScopeLock lock(&JobStatsLock);
			bIsCompleted = JobStats.ProcessedFrame == JobStats.TotalFramesToProcess;
		}
		Notification->Close(bIsCompleted);
	}
}

void UTmvMediaTranscodeJob::RequestStop(double InCurrentTime, ETmvMediaTranscodeJobStopReason InReason)
{
	UE_LOG(LogTmvMedia, Verbose, TEXT("Transcode Job for \"%s\" Stopped. Reason: %s"),
		*Settings.GetInputPath(), *UE::TmvMedia::Utils::StaticEnumToString(InReason)); 

	const bool bWasRunning = IsRunning();
	
	if (IsRunning())
	{
		JobStatus = ETmvMediaTranscodeJobStatus::Stopping;
		StopReason = InReason;
	}
	else
	{
		UE_LOG(LogTmvMedia, Verbose, TEXT("Transcode Job for \"%s\" was already stopping"), *Settings.GetInputPath()); 
	}

	// Stop the stages anyway.
	for (UTmvMediaTranscodeStage* Stage : Stages)
	{
		Stage->RequestStop(this);	// Requests stop.
	}

	// Check if the stages are actually stopped.
	if (AreStagesStopped())
	{
		JobStatus = ETmvMediaTranscodeJobStatus::Stopped;	// truly stopped.
		OnStopped(InCurrentTime);
	}
}

void UTmvMediaTranscodeJob::Discard(double InCurrentTime)
{
	if (IsRunning())
	{
		UE_LOG(LogTmvMedia, Warning, TEXT("Transcode Job for \"%s\" is being discarded while still running. Stopping... "), *Settings.GetInputPath());
		RequestStop(InCurrentTime, ETmvMediaTranscodeJobStopReason::Discarded);
	}
	
	UE_LOG(LogTmvMedia, Verbose, TEXT("Discarding Transcode Job for \"%s\"."), *Settings.GetInputPath()); 
	ITmvMediaTranscodeJobManager::SafeUnregisterTranscodeJob(this);
}

void UTmvMediaTranscodeJob::Tick(const FTmvMediaTranscodeJobTime& InTime)
{
	if (JobStatus != ETmvMediaTranscodeJobStatus::Stopped)
	{
		for (UTmvMediaTranscodeStage* Stage : Stages)
		{
			Stage->Tick(this, InTime);
		}

		if (AreStagesStopped())
		{
			if (StopReason == ETmvMediaTranscodeJobStopReason::None)
			{
				StopReason = ETmvMediaTranscodeJobStopReason::Completed;
			}
			JobStatus = ETmvMediaTranscodeJobStatus::Stopped;
			OnStopped(InTime.CurrentTime);
		}
	}
}

void UTmvMediaTranscodeJob::UpdateProgress(int32 InCurrentFrame, int32 InTotalFrames)
{
	if (Notification.IsValid())
	{
		Notification->SetText(FText::Format(LOCTEXT("TranscodeProgress", "Transcode Completed {0}/{1}"),
			FText::AsNumber(InCurrentFrame), FText::AsNumber(InTotalFrames)));
	}

	{
		FScopeLock lock(&JobStatsLock);
		JobStats.ProcessedFrame = InCurrentFrame;
		JobStats.TotalFramesToProcess = InTotalFrames;
	}
}

FTmvMediaTranscodingJobStats UTmvMediaTranscodeJob::GetJobStats() const
{
	FScopeLock lock(&JobStatsLock);
	return JobStats;
}

bool UTmvMediaTranscodeJob::IsCompleted() const
{
	return JobStatus == ETmvMediaTranscodeJobStatus::Stopped;
}

bool UTmvMediaTranscodeJob::AreStagesStopped() const 
{
	for (const UTmvMediaTranscodeStage* Stage : Stages)
	{
		if (Stage->GetStageStatus() != ETmvMediaTranscodeStageStatus::Stopped)
		{
			return false;
		}
	}
	return true;
}

void UTmvMediaTranscodeJob::BeginDestroy()
{
	Super::BeginDestroy();
	ITmvMediaTranscodeJobManager::SafeUnregisterTranscodeJob(this);
}

#undef LOCTEXT_NAMESPACE