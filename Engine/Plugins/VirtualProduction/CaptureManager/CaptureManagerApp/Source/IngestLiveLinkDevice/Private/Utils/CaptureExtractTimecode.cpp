// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/CaptureExtractTimecode.h"

#include "Audio.h"
#include "Async/Async.h"
#include "Misc/FileHelper.h"
#include "MediaPlaylist.h"
#include "Sound/SoundWaveTimecodeInfo.h"
#include "UObject/Package.h"

FCaptureExtractTimecode::FCaptureExtractTimecode(const FString& InFilePath)
	: FilePath(InFilePath)
{}

FCaptureExtractTimecode::FTimecodeAndRateResult FCaptureExtractTimecode::Extract()
{	
	check(!FilePath.IsEmpty())

	FTimecodeAndRateResult Result = MakeError(ECaptureExtractTimecodeError::UnhandledMedia);

	FString FileExtension = FPaths::GetExtension(FilePath);
	if (FileExtension == "wav")
	{
		Result = ExtractTimecodeFromWavBFWSection();
	}
	else
	{
		Result = ExtractTimecodeUsingElectraPlayer();
	}

	return Result;
}

FCaptureExtractTimecode::FTimecodeAndRateResult FCaptureExtractTimecode::ExtractTimecodeFromWavBFWSection()
{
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
				FTimecode AudioTimecode = FTimecode(NumSecondsSinceMidnight, TimecodeInfo.TimecodeRate, TimecodeInfo.bTimecodeIsDropFrame, /* InbRollover = */ true);
				FTimecodeAndRate TimecodeAndRate{ AudioTimecode, TimecodeInfo.TimecodeRate };
				return MakeValue(TimecodeAndRate);
			}
		}
	}

	return MakeError(ECaptureExtractTimecodeError::TimecodeNotFound);
}

FCaptureExtractTimecode::FTimecodeAndRateResult FCaptureExtractTimecode::ExtractTimecodeUsingElectraPlayer()
{
	//Some media players require waiting a frame before metadata can be read
	bGetTimecodeDelay = true;

	FTimecodeAndRatePromise Promise;
	TFuture<FTimecodeAndRateResult> Future = Promise.GetFuture();

	AsyncTask(ENamedThreads::GameThread, [this, &Promise]
		{

			UDesiredPlayerMediaSource* MediaSource = NewObject<UDesiredPlayerMediaSource>();
			MediaSource->SetFilePath(FilePath);

			// Create media player.
			TStrongObjectPtr<UMediaPlayer> MediaPlayer = TStrongObjectPtr<UMediaPlayer>(
				NewObject<UMediaPlayer>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(),
					UMediaPlayer::StaticClass())));

			check(MediaPlayer);

			// Open the media.
			MediaPlayer->PlayOnOpen = false;
			FMediaPlayerOptions PlayerOptions;
			PlayerOptions.SetAllAsOptional();
			PlayerOptions.InternalCustomOptions.Emplace(MediaPlayerOptionValues::ParseTimecodeInfo(), FVariant());

			if (!MediaPlayer->OpenSourceWithOptions(MediaSource, PlayerOptions))
			{
				Promise.SetValue(MakeError(ECaptureExtractTimecodeError::InternalError));
				return;
			}

			Context = { MediaPlayer, Promise };
			
			// Sometimes it is necessary to wait a couple of ticks for the MediaPlayer to be ready.
			// Log start time so that we can timeout if initialization is taking too long.
			MediaPlayerWaitStart = FDateTime::Now();

			InitializeClockSink();
		});

	return Future.Get();
}

void FCaptureExtractTimecode::TickOutput(FTimespan DeltaTime, FTimespan Timecode)
{
#if WITH_EDITOR
	if (Context.IsSet())
	{
		TStrongObjectPtr<UMediaPlayer>& MediaPlayer = Context.GetValue().MediaPlayer;

		check(MediaPlayer);

		if (MediaPlayer->HasError())
		{
			FTimecodeAndRatePromise& Promise = Context.GetValue().ExtractedTimecodeAndRatePromise;

			Context.Reset();
			DeinitializeClockSink();

			Promise.SetValue(MakeError(ECaptureExtractTimecodeError::InternalError));
			return;
		}

		// Player is not ready if we can't get duration. Delay until duration is not zero.
		if (bGetTimecodeDelay)
		{
			const FTimespan Duration = MediaPlayer->GetDuration();
			if (Duration == 0)
			{
				if ((FDateTime::Now() - MediaPlayerWaitStart).GetSeconds() > TimeoutPeriod)
				{
					FTimecodeAndRatePromise& Promise = Context.GetValue().ExtractedTimecodeAndRatePromise;
					MediaPlayer->Close();
					Context.Reset();
					DeinitializeClockSink();
					Promise.SetValue(MakeValue(FTimecodeAndRate()));
					return;
				}

				// Keep delaying
				return;
			}

			bGetTimecodeDelay = false;
		}

		TValueOrError<FTimecode, ECaptureExtractTimecodeError> TimecodeResult = GetTimecode(MediaPlayer);
		TValueOrError<FFrameRate, ECaptureExtractTimecodeError> TimecodeRateResult = GetTimecodeRate(MediaPlayer);
		MediaPlayer->Close();

		FTimecodeAndRatePromise& Promise = Context.GetValue().ExtractedTimecodeAndRatePromise;

		Context.Reset();
		DeinitializeClockSink();

		FTimecodeAndRateResult Result = MakeError(ECaptureExtractTimecodeError::TimecodeNotFound);
		FTimecodeAndRate TimecodeAndRate;
		if (TimecodeResult.IsValid())
		{
			TimecodeAndRate.MaybeTimecode = TimecodeResult.StealValue();
		
			if (TimecodeRateResult.IsValid())
			{
				TimecodeAndRate.MaybeTimecodeRate = TimecodeRateResult.StealValue();
			}
			
			Result = MakeValue(MoveTemp(TimecodeAndRate));
		}

		Promise.SetValue(MoveTemp(Result));
	}
#endif // WITH_EDITOR
}

void FCaptureExtractTimecode::InitializeClockSink()
{
	IMediaModule* MediaModule = FModuleManager::LoadModulePtr<IMediaModule>("Media");
	if (MediaModule != nullptr)
	{
		MediaModule->GetClock().AddSink(this->AsShared());
	}
}

void FCaptureExtractTimecode::DeinitializeClockSink()
{
	IMediaModule* MediaModule = FModuleManager::GetModulePtr<IMediaModule>("Media");
	if (MediaModule != nullptr)
	{
		MediaModule->GetClock().RemoveSink(this->AsShared());
	}
}

TValueOrError<FTimecode, FCaptureExtractTimecode::ECaptureExtractTimecodeError> FCaptureExtractTimecode::GetTimecode(TStrongObjectPtr<UMediaPlayer>& MediaPlayer)
{
	// Timecode from the source. Either player's meta data or media source.
	const FVariant Value = MediaPlayer->GetMediaInfo(UMediaPlayer::MediaInfoNameStartTimecodeValue.Resolve());
	FString TimecodeString;

	if (!Value.IsEmpty())
	{
		TimecodeString = Value.GetValue<FString>();
	}
	else
	{

		if (UMediaPlaylist* Playlist = MediaPlayer->GetPlaylist())
		{
			if (const UMediaSource* MediaSource = Playlist->Get(MediaPlayer->GetPlaylistIndex()))
			{
				TimecodeString = MediaSource->GetMediaOption(UMediaPlayer::MediaInfoNameStartTimecodeValue.Resolve(), FString());
			}
		}
	}

	if (TimecodeString.IsEmpty())
	{
		return MakeError(ECaptureExtractTimecodeError::TimecodeNotFound);
	}
	else
	{
		const TOptional<FTimecode> Timecode = FTimecode::ParseTimecode(*TimecodeString);
		if (!Timecode.IsSet())
		{
			return MakeError(ECaptureExtractTimecodeError::UnableToParseTimecode);
		}

		return MakeValue(Timecode.GetValue());
	}
}

TValueOrError<FFrameRate, FCaptureExtractTimecode::ECaptureExtractTimecodeError> FCaptureExtractTimecode::GetTimecodeRate(TStrongObjectPtr<UMediaPlayer>& MediaPlayer)
{
	// Timecode from the source. Either player's meta data or media source.
	const FVariant Value = MediaPlayer->GetMediaInfo(UMediaPlayer::MediaInfoNameStartTimecodeFrameRate.Resolve());
	FString TimecodeRateString;

	if (!Value.IsEmpty())
	{
		TimecodeRateString = Value.GetValue<FString>();
	}
	else
	{

		if (UMediaPlaylist* Playlist = MediaPlayer->GetPlaylist())
		{
			if (const UMediaSource* MediaSource = Playlist->Get(MediaPlayer->GetPlaylistIndex()))
			{
				TimecodeRateString = MediaSource->GetMediaOption(UMediaPlayer::MediaInfoNameStartTimecodeFrameRate.Resolve(), FString());
			}
		}
	}

	if (TimecodeRateString.IsEmpty())
	{
		return MakeError(ECaptureExtractTimecodeError::TimecodeRateNotFound);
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
