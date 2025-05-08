// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneMediaData.h"

#include "IMediaEventSink.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlayerProxyInterface.h"
#include "MediaTexture.h"
#include "MovieSceneMediaPlayerStore.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

/* FMediaSectionData structors
 *****************************************************************************/

FMovieSceneMediaData::FMovieSceneMediaData()
	: bIsAspectRatioSet(false)
	, bOverrideMediaPlayer(false)
	, MediaPlayer(nullptr)
	, ProxyLayerIndex(0)
	, ProxyTextureIndex(0)
	, SeekOnOpenTime(FTimespan::MinValue())
{ }


FMovieSceneMediaData::~FMovieSceneMediaData()
{
	if (MediaPlayer != nullptr)
	{
		MediaPlayer->OnMediaEvent().RemoveAll(this);

		if (const TSharedPtr<FMovieSceneMediaPlayerStore> MediaPlayerStore = MediaPlayerStoreWeak.Pin())
		{
			MediaPlayerStore->ScheduleMediaPlayerForRelease(MediaSection, MediaPlayer);
		}
		else
		{
			// If we don't have a store (ex: external player), close media player immediately.
			FMovieSceneMediaPlayerStore::CloseMediaPlayer(MediaPlayer, !bOverrideMediaPlayer);
		}
	}
}


/* FMediaSectionData interface
 *****************************************************************************/

UMediaPlayer* FMovieSceneMediaData::GetMediaPlayer()
{
	return MediaPlayer;
}


void FMovieSceneMediaData::SeekOnOpen(FTimespan Time)
{
	SeekOnOpenTime = Time;
}


void FMovieSceneMediaData::Setup(const TSharedPtr<FMovieSceneMediaPlayerStore>& InMediaPlayerStore, const UObject* InMediaSection, UMediaPlayer* OverrideMediaPlayer, UObject* InPlayerProxy, int32 InProxyLayerIndex, int32 InProxyTextureIndex)
{
	// Ensure we don't already have a media player set. Setup should only be called once
	check(!MediaPlayer);

	if (OverrideMediaPlayer)
	{
		MediaPlayer = OverrideMediaPlayer;
		bOverrideMediaPlayer = true;
	}
	else if (MediaPlayer == nullptr)
	{
		MediaPlayerStoreWeak = InMediaPlayerStore;
		MediaSection = InMediaSection;
		// Try to acquire a player from the store associated to the owning section.
		MediaPlayer = InMediaPlayerStore ? InMediaPlayerStore->TryAcquireMediaPlayer(InMediaSection) : nullptr;
		if (!MediaPlayer)
		{
			MediaPlayer = NewObject<UMediaPlayer>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMediaPlayer::StaticClass()));
		}
	}

	MediaPlayer->PlayOnOpen = false;
	MediaPlayer->OnMediaEvent().AddRaw(this, &FMovieSceneMediaData::HandleMediaPlayerEvent);
	MediaPlayer->AddToRoot();
	ProxyMediaTexture.Reset();
	ProxyLayerIndex = InProxyLayerIndex;
	ProxyTextureIndex = InProxyTextureIndex;

	// Do we have a valid proxy object?
	if ((InPlayerProxy != nullptr) && (InPlayerProxy->Implements<UMediaPlayerProxyInterface>()))
	{
		PlayerProxy = InPlayerProxy;
	}
	else
	{
		PlayerProxy.Reset();
	}

	SampleQueue = MakeShared<FMediaTextureSampleQueue>();
	MediaPlayer->GetPlayerFacade()->AddVideoSampleSink(SampleQueue.ToSharedRef());
}

void FMovieSceneMediaData::Initialize(bool bIsEvaluating)
{
	if (bIsEvaluating)
	{
		StartUsingProxyMediaTexture();
	}
	else
	{
		StopUsingProxyMediaTexture();
	}
}

void FMovieSceneMediaData::TearDown()
{
	StopUsingProxyMediaTexture();
}

TSharedPtr<FMediaTextureSampleQueue> FMovieSceneMediaData::TransferSampleQueue()
{
	TSharedPtr<FMediaTextureSampleQueue> OutSampleQueue = SampleQueue;
	SampleQueue.Reset();
	return OutSampleQueue;
}

void FMovieSceneMediaData::StartUsingProxyMediaTexture()
{
	if (PlayerProxy != nullptr)
	{
		if (ProxyMediaTexture == nullptr)
		{
			IMediaPlayerProxyInterface* PlayerProxyInterface = Cast<IMediaPlayerProxyInterface>(PlayerProxy);
			if (PlayerProxyInterface != nullptr)
			{
				ProxyMediaTexture = PlayerProxyInterface->ProxyGetMediaTexture(ProxyLayerIndex, ProxyTextureIndex);
			}
		}
		if (ProxyMediaTexture != nullptr)
		{
			ProxyMediaTexture->SetMediaPlayer(MediaPlayer, TransferSampleQueue());
		}
	}
}

void FMovieSceneMediaData::StopUsingProxyMediaTexture()
{
	if (PlayerProxy != nullptr)
	{
		if (ProxyMediaTexture != nullptr)
		{
			if (ProxyMediaTexture->GetMediaPlayer() == MediaPlayer)
			{
				ProxyMediaTexture->SetMediaPlayer(nullptr);
			}
			IMediaPlayerProxyInterface* PlayerProxyInterface = Cast<IMediaPlayerProxyInterface>(PlayerProxy);
			if (PlayerProxyInterface != nullptr)
			{
				PlayerProxyInterface->ProxyReleaseMediaTexture(ProxyLayerIndex, ProxyTextureIndex);
			}
			ProxyMediaTexture = nullptr;
		}
	}
}

/* FMediaSectionData callbacks
 *****************************************************************************/

void FMovieSceneMediaData::HandleMediaPlayerEvent(EMediaEvent Event)
{
	if ((Event != EMediaEvent::MediaOpened) || (SeekOnOpenTime < FTimespan::Zero()))
	{
		return; // we only care about seek on open
	}

	if (!MediaPlayer->SupportsSeeking())
	{
		return; // media can't seek
	}

	const FTimespan Duration = MediaPlayer->GetDuration();
	if (Duration == FTimespan::Zero())
	{
		return;
	}

	// Set looping from the media section parameter.
	// Remark: this must be set to the value it is going to be in the media section, switching it will cause a seek/flush on Electra.
	MediaPlayer->SetLooping(bIsLooping);

	FTimespan MediaTime;
	
	if (!PlaybackRange.IsEmpty() && MediaPlayer->SupportsPlaybackTimeRange())
	{
		const TRange<FTimespan> CurrentPlaybackRange = MediaPlayer->GetPlaybackTimeRange(EMediaTimeRangeType::Current);
		const TRange<FTimespan> FullPlaybackRange = MediaPlayer->GetPlaybackTimeRange(EMediaTimeRangeType::Absolute);
		// Make sure the playback range from movie scene is valid.
		const TRange<FTimespan> ClampedRange = TRange<FTimespan>::Intersection(PlaybackRange, FullPlaybackRange);
		if (CurrentPlaybackRange != ClampedRange)
		{
			MediaPlayer->SetPlaybackTimeRange(ClampedRange);
		}

		// Ensure we are seeking within the specified playback range (very precisely).
		if (!bIsLooping)
		{
			MediaTime = FMath::Clamp(SeekOnOpenTime, ClampedRange.GetLowerBoundValue(), ClampedRange.GetUpperBoundValue());
		}
		else
		{
			// Loop is defined within the playback range.
			const FTimespan OffsetTime = FMath::Max(SeekOnOpenTime - ClampedRange.GetLowerBoundValue(), FTimespan::Zero()); 
			MediaTime = (OffsetTime % ClampedRange.Size<FTimespan>()) + ClampedRange.GetLowerBoundValue();
		}
	}
	else
	{
		if (!bIsLooping)
		{
			MediaTime = FMath::Clamp(SeekOnOpenTime, FTimespan::Zero(), Duration - FTimespan::FromSeconds(0.001));
		}
		else
		{
			MediaTime = SeekOnOpenTime % Duration;
		}
	}

	MediaPlayer->SetRate(0.0f);
	MediaPlayer->Seek(MediaTime);
	
	SeekOnOpenTime = FTimespan::MinValue();
}
