// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MediaPlayer.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "MediaPlayerTestEventRecorder.generated.h"

/**
 * Lets automation tests receive a media player's Blueprint events, the ones users bind to, in the order they are broadcast.
 * Events are recorded as "Opened:<url>", "OpenFailed:<url>", "Closed", "EndReached", "Resumed", "Suspended", "SeekCompleted"
 * and "TracksChanged".
 */
UCLASS(Transient, MinimalAPI)
class UMediaPlayerTestEventRecorder : public UObject
{
	GENERATED_BODY()

public:

	/** Records the events of InMediaPlayer from now on. */
	void Bind(UMediaPlayer* InMediaPlayer)
	{
		InMediaPlayer->OnMediaOpened.AddDynamic(this, &UMediaPlayerTestEventRecorder::HandleMediaOpened);
		InMediaPlayer->OnMediaOpenFailed.AddDynamic(this, &UMediaPlayerTestEventRecorder::HandleMediaOpenFailed);
		InMediaPlayer->OnMediaClosed.AddDynamic(this, &UMediaPlayerTestEventRecorder::HandleMediaClosed);
		InMediaPlayer->OnEndReached.AddDynamic(this, &UMediaPlayerTestEventRecorder::HandleEndReached);
		InMediaPlayer->OnPlaybackResumed.AddDynamic(this, &UMediaPlayerTestEventRecorder::HandlePlaybackResumed);
		InMediaPlayer->OnPlaybackSuspended.AddDynamic(this, &UMediaPlayerTestEventRecorder::HandlePlaybackSuspended);
		InMediaPlayer->OnSeekCompleted.AddDynamic(this, &UMediaPlayerTestEventRecorder::HandleSeekCompleted);
		InMediaPlayer->OnTracksChanged.AddDynamic(this, &UMediaPlayerTestEventRecorder::HandleTracksChanged);
	}

	/**
	 * Number of recorded events equal to InEvent, or starting with it when it ends with ':'.
	 * Matching is case-sensitive, so a URL that differs only in case does not match.
	 */
	int32 Count(const FString& InEvent) const
	{
		const bool bIsPrefix = InEvent.EndsWith(TEXT(":"));
		int32 Num = 0;
		for (const FString& Event : Events)
		{
			if (bIsPrefix ? Event.StartsWith(InEvent, ESearchCase::CaseSensitive) : Event.Equals(InEvent, ESearchCase::CaseSensitive))
			{
				++Num;
			}
		}
		return Num;
	}

	/** The recorded events separated by commas, for messages and order checks. */
	FString Join() const
	{
		return FString::Join(Events, TEXT(","));
	}

	void Reset()
	{
		Events.Reset();
	}

	TArray<FString> Events;

	/** Runs inside the broadcast, after the event is recorded, so a test can act from a handler as Blueprint code does. */
	TFunction<void(const FString&)> OnEvent;

private:

	void Record(FString InEvent)
	{
		Events.Add(InEvent);
		if (OnEvent)
		{
			OnEvent(InEvent);
		}
	}

	UFUNCTION()
	void HandleMediaOpened(FString OpenedUrl)
	{
		Record(TEXT("Opened:") + OpenedUrl);
	}

	UFUNCTION()
	void HandleMediaOpenFailed(FString FailedUrl)
	{
		Record(TEXT("OpenFailed:") + FailedUrl);
	}

	UFUNCTION()
	void HandleMediaClosed()
	{
		Record(TEXT("Closed"));
	}

	UFUNCTION()
	void HandleEndReached()
	{
		Record(TEXT("EndReached"));
	}

	UFUNCTION()
	void HandlePlaybackResumed()
	{
		Record(TEXT("Resumed"));
	}

	UFUNCTION()
	void HandlePlaybackSuspended()
	{
		Record(TEXT("Suspended"));
	}

	UFUNCTION()
	void HandleSeekCompleted()
	{
		Record(TEXT("SeekCompleted"));
	}

	UFUNCTION()
	void HandleTracksChanged()
	{
		Record(TEXT("TracksChanged"));
	}
};
