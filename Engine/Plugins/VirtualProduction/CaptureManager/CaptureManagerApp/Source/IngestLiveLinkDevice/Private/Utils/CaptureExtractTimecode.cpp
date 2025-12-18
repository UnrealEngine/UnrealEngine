// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/CaptureExtractTimecode.h"

#include "Audio.h"
#include "Async/Async.h"
#include "CaptureManagerMediaRWModule.h"
#include "Misc/FileHelper.h"
#include "MediaPlaylist.h"
#include "Sound/SoundWaveTimecodeInfo.h"
#include "UObject/Package.h"
#include "Settings/CaptureManagerSettings.h"
#include "Logging/LogMacros.h"
#include "IElectraPlayerPluginModule.h"
#include "IMediaPlayer.h"
#include "IMediaOptions.h"
#include "IMediaEventSink.h"
#include "IMediaTracks.h"
#include "Serialization/JsonSerializer.h"

#include "ParseTakeUtils.h"

#include "ProcessRunner/ProcessRunner.h"

#define LOCTEXT_NAMESPACE "CaptureExtractTimecode"

DEFINE_LOG_CATEGORY_STATIC(LogCaptureExtractTimecode, Log, All);

static bool IsEncoderFFmpeg(const FString& InEncoderPath)
{
	// Get base filename without extension
	const FString EncoderFileName = FPaths::GetBaseFilename(InEncoderPath);
	return EncoderFileName.Equals(TEXT("ffmpeg"), ESearchCase::IgnoreCase);
}

static FString GetFFprobePath(const FString& InEncoderPath)
{
	check(IsEncoderFFmpeg(InEncoderPath));

	// Get base filename with extension: e.g ffmpeg.exe
	const FString EncoderFileName = FPaths::GetCleanFilename(InEncoderPath);
	const FString RootPath = FPaths::GetPath(InEncoderPath);
	const FString FFprobeFileName = EncoderFileName.Replace(TEXT("ffmpeg"), TEXT("ffprobe"), ESearchCase::IgnoreCase);
	const FString FFprobePath = RootPath / FFprobeFileName;
	return FFprobePath;
}

FCaptureExtractVideoInfo::FResult FCaptureExtractVideoInfo::Create(const FString& InFilePath)
{
	using namespace UE::CaptureManager;

	FCaptureExtractVideoInfo VideoInfoExtractor;

	FExtractResult Result = VideoInfoExtractor.ExtractInfo(InFilePath);

	if (Result.HasError())
	{
		return MakeError(Result.StealError());
	}

	UE_LOG(LogCaptureExtractTimecode, Verbose, TEXT("Extracted timecode '%s' from video file: %s"), *VideoInfoExtractor.GetTimecode().ToString(), *InFilePath);

	return MakeValue(MoveTemp(VideoInfoExtractor));
}

FFrameRate FCaptureExtractVideoInfo::GetFrameRate() const
{
	return FrameRate;
}

FTimecode FCaptureExtractVideoInfo::GetTimecode() const
{
	return TimecodeInfo.Timecode;
}

FFrameRate FCaptureExtractVideoInfo::GetTimecodeRate() const
{
	return TimecodeInfo.TimecodeRate;
}

bool FCaptureExtractVideoInfo::ContainsAudio() const
{
	return bContainsAudio;
}

float FCaptureExtractVideoInfo::GetAudioDurationSeconds() const
{
	return AudioDurationSeconds;
}

EMediaOrientation FCaptureExtractVideoInfo::GetVideoOrientation() const
{
	return VideoOrientation;
}

FCaptureExtractVideoInfo::FCaptureExtractVideoInfo()
	: FrameRate(1, 1)
{
}

FCaptureExtractVideoInfo::FExtractResult FCaptureExtractVideoInfo::ExtractInfo(const FString& InFilePath)
{
	using namespace UE::CaptureManager;

	// Replace any backslashes to avoid escape code issues while logging the file path
	const FString FilePath = InFilePath.Replace(TEXT("\\"), TEXT("/"));
	if (FilePath.IsEmpty())
	{
		return MakeError(ECaptureExtractInfoError::InternalError);
	}

	const UCaptureManagerSettings* Settings = GetDefault<UCaptureManagerSettings>();

	if (Settings->bEnableThirdPartyEncoder)
	{
		FString EncoderPath = Settings->ThirdPartyEncoder.FilePath;
		FString FFprobePath = GetFFprobePath(EncoderPath);
		if (FPaths::FileExists(FFprobePath))
		{
			return ExtractInfoUsingFFProbe(InFilePath, FFprobePath);
		}
		else
		{
			UE_LOG(LogCaptureExtractTimecode, Warning, TEXT("Could not extract timecode for '%s' using ffprobe. ffprobe could not be found at path %s. ffprobe is expected to be found in the same directory as ffmpeg"), *InFilePath, *EncoderPath);
			return MakeError(ECaptureExtractInfoError::FfprobeNotFound);
		}
	}
	else
	{
		// We gather audio duration via an audio reader if available and the format is supported.
		FMediaRWManager& MediaManager = FModuleManager::LoadModuleChecked<FCaptureManagerMediaRWModule>("CaptureManagerMediaRW").Get();
		TValueOrError<TUniquePtr<IAudioReader>, FText> AudioReaderResult = MediaManager.CreateAudioReader(InFilePath);
		if (AudioReaderResult.HasValue())
		{
			bContainsAudio = true;
			AudioDurationSeconds = static_cast<float>(AudioReaderResult.StealValue()->GetDuration().GetTotalSeconds());
		}

		// Frame rate, and timecode data is read from the electra player
		return ExtractInfoUsingElectraPlayer(InFilePath);
	}
}

FCaptureExtractVideoInfo::FExtractResult FCaptureExtractVideoInfo::ExtractInfoUsingElectraPlayer(const FString& InFilePath)
{
	using namespace UE::CaptureManager;

	using FEventSinkResult = FExtractResult;
	TPromise<FExtractResult> EventSinkPromise;

	class FMediaEventSink : public IMediaEventSink
	{
	public:

		FMediaEventSink(TPromise<FEventSinkResult>& InPromise)
			: Promise(InPromise)
			, bReleased(false)
		{
		}

		virtual void ReceiveMediaEvent(EMediaEvent Event) override
		{
			if (bReleased)
			{
				return;
			}

			if (Event == EMediaEvent::MediaOpened)
			{
				Promise.SetValue(MakeValue());
			}
			else if (Event == EMediaEvent::MediaOpenFailed)
			{
				Promise.SetValue(MakeError(ECaptureExtractInfoError::UnableToOpenMedia));
			}
		}

		void Release()
		{
			bReleased = true;
		}

	private:

		TPromise<FEventSinkResult>& Promise;
		std::atomic_bool bReleased;

	} MediaEventSink(EventSinkPromise);

	IElectraPlayerPluginModule& ElectraModule = FModuleManager::LoadModuleChecked<IElectraPlayerPluginModule>("ElectraPlayerPlugin");

	TSharedPtr<IMediaPlayer, ESPMode::ThreadSafe> MediaPlayer = ElectraModule.CreatePlayer(MediaEventSink);
	if (!MediaPlayer)
	{
		// Broken promises are considered errors
		FExtractResult Error = MakeError(ECaptureExtractInfoError::InternalError);
		EventSinkPromise.SetValue(Error);
		return Error;
	}

	UDesiredPlayerMediaSource* MediaSource = NewObject<UDesiredPlayerMediaSource>();
	MediaSource->SetFilePath(InFilePath);

	FString FileUrl = TEXT("file://") + InFilePath;

	FMediaPlayerOptions PlayerOptions;
	PlayerOptions.SetAllAsOptional();
	PlayerOptions.InternalCustomOptions.Emplace(MediaPlayerOptionValues::ParseTimecodeInfo(), FVariant());

	MediaPlayer->Open(FileUrl, MediaSource, &PlayerOptions);

	FString TimecodeString;
	FString TimecodeRateString;

	FDateTime EventWaitStart = FDateTime::Now();

	TFuture<FEventSinkResult> EventSinkFuture = EventSinkPromise.GetFuture();

	bool bIsTimeout = true;

	while ((FDateTime::Now() - EventWaitStart).GetSeconds() < TimeoutPeriod)
	{
		MediaPlayer->TickInput(0, 0);

		if (EventSinkFuture.WaitFor(FTimespan::FromMilliseconds(100.0f))) // Wait 100 milliseconds before invoking TickInput again
		{
			FEventSinkResult Result = EventSinkFuture.Get();
			if (Result.HasError())
			{
				return Result;
			}

			bIsTimeout = false;

			const FVariant Timecode = MediaPlayer->GetMediaInfo(UMediaPlayer::MediaInfoNameStartTimecodeValue.Resolve());
			if (!Timecode.IsEmpty())
			{
				TimecodeString = Timecode.GetValue<FString>();

				const FVariant TimecodeRate = MediaPlayer->GetMediaInfo(UMediaPlayer::MediaInfoNameStartTimecodeFrameRate.Resolve());
				if (!TimecodeRate.IsEmpty())
				{
					TimecodeRateString = TimecodeRate.GetValue<FString>();
				}
			}

			int32 Track = MediaPlayer->GetTracks().GetSelectedTrack(EMediaTrackType::Video);
			int32 Format = MediaPlayer->GetTracks().GetTrackFormat(EMediaTrackType::Video, Track);

			if (Track != INDEX_NONE && Format != INDEX_NONE)
			{
				FMediaVideoTrackFormat FormatInfo;
				MediaPlayer->GetTracks().GetVideoTrackFormat(Track, Format, FormatInfo);

				FrameRate = ConvertFrameRate(FormatInfo.FrameRate);
			}
			else
			{
				UE_LOG(LogCaptureExtractTimecode, Warning, TEXT("Failed to obtain the frame rate"));
			}

			break;
		}
	}

	// Making sure that no additional events will arrive
	MediaEventSink.Release();
	MediaPlayer->Close();

	if (bIsTimeout)
	{
		FExtractResult Error = MakeError(ECaptureExtractInfoError::InternalError);

		if (!EventSinkFuture.IsReady())
		{
			// Broken promises are considered errors
			EventSinkPromise.SetValue(Error);
		}

		return Error;
	}

	if (!TimecodeString.IsEmpty())
	{
		const TOptional<FTimecode> Timecode = FTimecode::ParseTimecode(*TimecodeString);
		if (!Timecode.IsSet())
		{
			UE_LOG(LogCaptureExtractTimecode, Warning, TEXT("Failed to parse the timecode"));
		}
		else
		{
			TimecodeInfo.Timecode = Timecode.GetValue();
		}
	}
	else
	{
		UE_LOG(LogCaptureExtractTimecode, Warning, TEXT("Timecode has not been found"));
	}

	if (!TimecodeRateString.IsEmpty())
	{
		TValueOrError<FFrameRate, UE::CaptureManager::ECaptureExtractInfoError> Result = ParseTimecodeRate(TimecodeRateString);
		if (Result.IsValid())
		{
			TimecodeInfo.TimecodeRate = Result.GetValue();
		}
	}
	else
	{
		UE_LOG(LogCaptureExtractTimecode, Warning, TEXT("Timecode rate has not been found. Using video Frame rate as timecode rate"));
		TimecodeInfo.TimecodeRate = FrameRate;
	}

	return MakeValue();
}

FCaptureExtractVideoInfo::FExtractResult FCaptureExtractVideoInfo::ExtractInfoUsingFFProbe(const FString& InFilePath, const FString& InFFProbePath)
{
	using namespace UE::CaptureManager;

	FString CommandArgs = FString::Format(TEXT("-v error -show_entries stream=codec_type,r_frame_rate,duration:format_tags=timecode:stream_side_data=rotation -of json \"{0}\""), { InFilePath });

	FProcessRunnerResult RunnerResult = FProcessRunner::Run(InFFProbePath, CommandArgs, nullptr, TimeoutPeriod);
	
	if (!RunnerResult.HasValue())
	{
		return MakeError(ECaptureExtractInfoError::InternalError);
	}

	TArray<uint8> CommandOutput = RunnerResult.StealValue();
	FString JsonString = FString::ConstructFromPtrSize(reinterpret_cast<const UTF8CHAR*>(CommandOutput.GetData()), CommandOutput.Num());

	TSharedPtr<FJsonObject> JsonObject;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonString), JsonObject))
	{
		UE_LOG(LogCaptureExtractTimecode, Error, TEXT("Failed to parse ffprobe output for file \"%s\". Ensure ffprobe is up to date."), *FPaths::GetCleanFilename(InFilePath));
		return MakeError(ECaptureExtractInfoError::FailedToParseJson);
	}

	// Streams
	const TArray<TSharedPtr<FJsonValue>>* StreamsArray;
	if (JsonObject->TryGetArrayField(TEXT("streams"), StreamsArray))
	{
		for (const TSharedPtr<FJsonValue>& Value : *StreamsArray)
		{
			TSharedPtr<FJsonObject> StreamObject = Value->AsObject();
			if (StreamObject.IsValid())
			{
				FString CodecType;
				if (!StreamObject->TryGetStringField(TEXT("codec_type"), CodecType)) 
				{
					continue;
				}

				if (CodecType == TEXT("audio"))
				{
					// Audio Duration
					float Duration = 0.0;
					if (StreamObject->TryGetNumberField(TEXT("duration"), Duration))
					{
						bContainsAudio = true;
						AudioDurationSeconds = Duration;
					}
				}
				else if (CodecType == TEXT("video"))
				{
					// Frame Rate
					FString FrameRateString;
					if (StreamObject->TryGetStringField(TEXT("r_frame_rate"), FrameRateString)) 
					{
						TArray<FString> FrameRateComponents;
						FrameRateString.ParseIntoArray(FrameRateComponents, TEXT("/"));
						if (FrameRateComponents.Num() == 2)
						{
							int32 Numerator = FCString::Atoi(*FrameRateComponents[0]);
							int32 Denominator = FCString::Atoi(*FrameRateComponents[1]);
							FrameRate = FFrameRate(Numerator, Denominator);
							TimecodeInfo.TimecodeRate = FrameRate;
						}
					}

					// Video Orientation
					int32 Rotation = 0;
					const TArray<TSharedPtr<FJsonValue>>* SideDataArrayPointer;
					if (StreamObject->TryGetArrayField(TEXT("side_data_list"), SideDataArrayPointer))
					{
						const TArray<TSharedPtr<FJsonValue>> SideDataArray = *SideDataArrayPointer;
						if (SideDataArray.Num() > 0)
						{
							const TSharedPtr<FJsonObject>* SideDataObjectPointer;
							if (SideDataArray[0]->TryGetObject(SideDataObjectPointer))
							{
								(*SideDataObjectPointer)->TryGetNumberField(TEXT("rotation"), Rotation);
							}
						}
					}
					switch (FMath::WrapExclusive(Rotation, 0, 360))
					{
						case 90:
							VideoOrientation = EMediaOrientation::CW90;
							break;
						case 180:
							VideoOrientation = EMediaOrientation::CW180;
							break;
						case 270:
							VideoOrientation = EMediaOrientation::CW270;
							break;
						default:
							VideoOrientation = EMediaOrientation::Original;
					}
				}
			}
		}
	}

	// Timecode
	const TSharedPtr<FJsonObject>* FormatObject;
	if (JsonObject->TryGetObjectField(TEXT("format"), FormatObject)) 
	{
		const TSharedPtr<FJsonObject>* TagsObject;
		if ((*FormatObject)->TryGetObjectField(TEXT("tags"), TagsObject)) 
		{
			FString TimecodeString;
			if ((*TagsObject)->TryGetStringField(TEXT("timecode"), TimecodeString))
			{
				TArray<FString> TimecodeComponents;
				TimecodeString.ParseIntoArray(TimecodeComponents, TEXT(":")); // We don't support DF timecode
				if (TimecodeComponents.Num() == 4)
				{
					int32 Hours = FCString::Atoi(*TimecodeComponents[0]);
					int32 Minutes = FCString::Atoi(*TimecodeComponents[1]);
					int32 Seconds = FCString::Atoi(*TimecodeComponents[2]);
					int32 Frames = FCString::Atoi(*TimecodeComponents[3]);

					constexpr bool bIsDropFrame = false;
					TimecodeInfo.Timecode = FTimecode(Hours, Minutes, Seconds, Frames, bIsDropFrame);
				}
			}
		}
	}

	return MakeValue();
}

TValueOrError<FFrameRate, UE::CaptureManager::ECaptureExtractInfoError> FCaptureExtractVideoInfo::ParseTimecodeRate(FString TimecodeRateString)
{
	using namespace UE::CaptureManager;

	if (TimecodeRateString.IsEmpty())
	{
		return MakeError(ECaptureExtractInfoError::TimecodeRateNotFound);
	}
	else
	{
		// TimecodeRateString is made out of FFrameRate::ToPrettyText()
		// It could be "{0} fps" or "{0} s"

		FFrameRate TimecodeRate;

		FString Left;
		FString Right;
		TimecodeRateString.Split(" ", &Left, &Right);

		double Number = FCString::Atoi(*Left);
		uint32 IntNumber;
		uint32 Multiplier = 1;


		for (; Multiplier <= 10000; Multiplier *= 10)
		{
			double TmpNumber = Number * Multiplier;
			IntNumber = FMath::RoundToInt32(TmpNumber);
			if (FMath::Abs(TmpNumber - IntNumber) < 0.01)
			{
				break;
			}
		}

		uint32 Nominator = 0;
		uint32 Denominator = 0;

		if (Right == "fps")
		{
			Nominator = IntNumber;
			Denominator = Multiplier;
		}
		else if (Right == "s")
		{
			Nominator = Multiplier;
			Denominator = IntNumber;
		}

		TimecodeRate = FFrameRate(Nominator, Denominator);

		return MakeValue(TimecodeRate);
	}
}

FCaptureExtractAudioTimecode::FCaptureExtractAudioTimecode(const FString& InFilePath)
	: FilePath(InFilePath)
{}

FCaptureExtractAudioTimecode::FTimecodeInfoResult FCaptureExtractAudioTimecode::Extract()
{
	return ExtractTimecodeFromBroadcastWaveFormat(FFrameRate());
}

static FFrameRate EstimateSmpteTimecodeRate(const FFrameRate InMediaFrameRate)
{
	if (FMath::IsNearlyEqual(InMediaFrameRate.AsDecimal(), 60.0))
	{
		return FFrameRate(30'000, 1'000);
	}

	if (FMath::IsNearlyEqual(InMediaFrameRate.AsDecimal(), 59.94))
	{
		// 29.97
		return FFrameRate(30'000, 1'001);
	}

	if (FMath::IsNearlyEqual(InMediaFrameRate.AsDecimal(), 50.0))
	{
		FFrameRate(25'000, 1'000);
	}

	if (FMath::IsNearlyEqual(InMediaFrameRate.AsDecimal(), 48.0))
	{
		FFrameRate(24'000, 1'000);
	}

	return InMediaFrameRate;
}

FCaptureExtractAudioTimecode::FTimecodeInfoResult FCaptureExtractAudioTimecode::Extract(FFrameRate InFrameRate)
{
	using namespace UE::CaptureManager;

	check(!FilePath.IsEmpty());

	FTimecodeInfoResult Result = MakeError(ECaptureExtractInfoError::UnhandledMedia);

	FString FileExtension = FPaths::GetExtension(FilePath);
	if (FileExtension == "wav")
	{
		// Convert timecode rate to SMPTE timecode rate
		FFrameRate TimecodeRate = EstimateSmpteTimecodeRate(InFrameRate);
		Result = ExtractTimecodeFromBroadcastWaveFormat(TimecodeRate);
	}

	if (Result.HasValue())
	{
		UE_LOG(LogCaptureExtractTimecode, Verbose, TEXT("Extracted timecode '%s' from audio file: %s"), *Result.GetValue().Timecode.ToString(), *FilePath);
	}
	else
	{
		UE_LOG(LogCaptureExtractTimecode, Log, TEXT("Timecode not found for audio file: %s"), *FilePath);
	}

	return Result;
}

FCaptureExtractAudioTimecode::FTimecodeInfoResult FCaptureExtractAudioTimecode::ExtractTimecodeFromBroadcastWaveFormat(FFrameRate InTimecodeRate)
{
	using namespace UE::CaptureManager;

	TArray<uint8> WAVData;
	if (FFileHelper::LoadFileToArray(WAVData, *FilePath))
	{
		FWaveModInfo WAVInfo;
		if (WAVInfo.ReadWaveInfo(WAVData.GetData(), WAVData.Num()))
		{
			if (WAVInfo.TimecodeInfo.IsValid())
			{
				FSoundWaveTimecodeInfo TimecodeInfo = *WAVInfo.TimecodeInfo.Get();
				const double NumSecondsSinceMidnight = TimecodeInfo.GetNumSecondsSinceMidnight();

				FFrameRate TimecodeRate = TimecodeInfo.TimecodeRate;
				const bool bTimecodeRateIsSampleRate = TimecodeRate == FFrameRate(TimecodeInfo.NumSamplesPerSecond, 1);
				if (bTimecodeRateIsSampleRate)
				{
					UE_LOG(
						LogCaptureExtractTimecode,
						Log,
						TEXT(
							"Embedded timecode rate is %.2f fps (the sample rate). "
							"This usually indicates there is no timecode rate information in the wav file: %s"
						),
						TimecodeInfo.TimecodeRate.AsDecimal(),
						*FilePath
					);

					if (InTimecodeRate != FFrameRate())
					{
						// Use the provided timecode rate instead
						TimecodeRate = InTimecodeRate;

						UE_LOG(
							LogCaptureExtractTimecode,
							Log,
							TEXT(
								"Taking the embedded audio timecode but estimating an SMPTE audio timecode rate. "
								"Timecode rate for %s set to %.2f"
							),
							*FilePath,
							TimecodeRate.AsDecimal()
						);
					}
				}

				FTimecode AudioTimecode = FTimecode(NumSecondsSinceMidnight, TimecodeRate, TimecodeInfo.bTimecodeIsDropFrame, /* InbRollover = */ true);
				FTimecodeInfo TimecodeAndRate
				{ 
					.Timecode = MoveTemp(AudioTimecode), 
					.TimecodeRate = MoveTemp(TimecodeRate)
				};

				return MakeValue(MoveTemp(TimecodeAndRate));
			}
		}
	}

	return MakeError(ECaptureExtractInfoError::TimecodeNotFound);
}

#undef LOCTEXT_NAMESPACE
