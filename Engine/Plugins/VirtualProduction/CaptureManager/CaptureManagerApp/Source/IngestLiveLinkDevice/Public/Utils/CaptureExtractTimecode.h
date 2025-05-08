// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FileMediaSource.h"

#include "MediaSample.h"
#include "MediaPlayer.h"

#include "Templates/ValueOrError.h"

#include "IMediaClock.h"
#include "IMediaClockSink.h"
#include "IMediaModule.h"

#include "CaptureExtractTimecode.generated.h"

class UMediaPlayer;

namespace UE::CaptureManager
{
struct FTimecodeAndRate
{
	FTimecode Timecode;
	TOptional<FFrameRate> MaybeTimecodeRate;
};

enum ECaptureExtractTimecodeError : int32
{
	InternalError = -1,
	TimecodeNotFound = 1,
	UnableToParseTimecode = 2,
	UnableToParseTimecodeRate = 3,
	TimecodeRateNotFound = 4,
	UnhandledMedia = 5,
};

using FTimecodeAndRateResult = TValueOrError<FTimecodeAndRate, ECaptureExtractTimecodeError>;
}

#if WITH_EDITOR

UCLASS(BlueprintType, MinimalAPI)
class UDesiredPlayerMediaSource : public UFileMediaSource
{
	GENERATED_BODY()

public:

	//~ IMediaOptions interface

	virtual FName GetDesiredPlayerName() const override
	{
		return TEXT("ElectraPlayer");
	}

};
#endif // WITH_EDITOR

class INGESTLIVELINKDEVICE_API FCaptureExtractVideoTimecode final : public TSharedFromThis<FCaptureExtractVideoTimecode>, public IMediaClockSink
{
public:

	FCaptureExtractVideoTimecode(const FString& InFilePath);

	UE::CaptureManager::FTimecodeAndRateResult Extract();

private:

	using FTimecodeAndRatePromise = TPromise<UE::CaptureManager::FTimecodeAndRateResult>;

	struct FTimecodeExtractionContext
	{
		TStrongObjectPtr<UMediaPlayer> MediaPlayer;
		FTimecodeAndRatePromise& ExtractedTimecodeAndRatePromise;
	};

	FString FilePath;

	TOptional<FTimecodeExtractionContext> Context;

#if WITH_EDITOR
	TValueOrError<FTimecode, UE::CaptureManager::ECaptureExtractTimecodeError> GetTimecode(TStrongObjectPtr<UMediaPlayer>& MediaPlayer);
	TValueOrError<FFrameRate, UE::CaptureManager::ECaptureExtractTimecodeError> GetTimecodeRate(TStrongObjectPtr<UMediaPlayer>& MediaPlayer);
#endif
	void InitializeClockSink();
	void DeinitializeClockSink();

	UE::CaptureManager::FTimecodeAndRateResult ExtractTimecodeUsingElectraPlayer();
	UE::CaptureManager::FTimecodeAndRateResult ExtractTimecodeUsingFFProbe(const FString& InEncoderPath);

	bool bGetTimecodeDelay;
	const int32 TimeoutPeriod = 3;
	FDateTime MediaPlayerWaitStart;

	/**
	 * Called from the media clock.
	 */
	virtual void TickOutput(FTimespan DeltaTime, FTimespan Timecode) override;
};

class INGESTLIVELINKDEVICE_API FCaptureExtractAudioTimecode final : public TSharedFromThis<FCaptureExtractAudioTimecode>
{
public:

	FCaptureExtractAudioTimecode(const FString& InFilePath);
	~FCaptureExtractAudioTimecode() = default;

	UE::CaptureManager::FTimecodeAndRateResult Extract();
	UE::CaptureManager::FTimecodeAndRateResult Extract(FFrameRate InFrameRate);

private:

	FString FilePath;

	const int32 TimeoutPeriod = 3;

	UE::CaptureManager::FTimecodeAndRateResult ExtractTimecodeFromBroadcastWaveFormat(FFrameRate InTimecodeRate);
};
