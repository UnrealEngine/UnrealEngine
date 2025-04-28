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

class INGESTLIVELINKDEVICE_API FCaptureExtractTimecode final : public TSharedFromThis<FCaptureExtractTimecode>, public IMediaClockSink
{
public:

	struct FTimecodeAndRate
	{
		TOptional<FTimecode> MaybeTimecode;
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

	FCaptureExtractTimecode(const FString& InFilePath);

	FTimecodeAndRateResult Extract();

private:

	FString FilePath;

	using FTimecodeAndRatePromise = TPromise<FTimecodeAndRateResult>;

	struct FTimecodeExtractionContext
	{
		TStrongObjectPtr<UMediaPlayer> MediaPlayer;
		FTimecodeAndRatePromise& ExtractedTimecodeAndRatePromise;
	};

	TOptional<FTimecodeExtractionContext> Context;

#if WITH_EDITOR
	TValueOrError<FTimecode, ECaptureExtractTimecodeError> GetTimecode(TStrongObjectPtr<UMediaPlayer>& MediaPlayer);
	TValueOrError<FFrameRate, ECaptureExtractTimecodeError> GetTimecodeRate(TStrongObjectPtr<UMediaPlayer>& MediaPlayer);
#endif
	void InitializeClockSink();
	void DeinitializeClockSink();

	FTimecodeAndRateResult ExtractTimecodeFromWavBFWSection();
	FTimecodeAndRateResult ExtractTimecodeUsingElectraPlayer();
	
	bool bGetTimecodeDelay;
	const int32 TimeoutPeriod = 3;
	FDateTime MediaPlayerWaitStart;

	/**
	 * Called from the media clock.
	 */
	virtual void TickOutput(FTimespan DeltaTime, FTimespan Timecode) override;
};
