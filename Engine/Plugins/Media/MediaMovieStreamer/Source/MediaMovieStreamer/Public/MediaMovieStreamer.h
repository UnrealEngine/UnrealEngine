// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Timespan.h"
#include "MoviePlayer.h"
#include "UObject/StrongObjectPtr.h"

class FMediaPlayerFacade;
class FSlateTexture2DRHIRef;
class ISlateViewport;

DECLARE_LOG_CATEGORY_EXTERN(LogMediaMovieStreamer, Log, All);

class IMediaModule;
class IMediaTimeSource;
class UMediaPlayer;
class UMediaSoundComponent;
class UMediaSource;
class UMediaTexture;

DECLARE_EVENT(FMediaMovieStreamer, FMovieStreamerExternalTick);

/**
 * Movie streamer that allows you to use MediaFramework during level loading, etc.
 */
class FMediaMovieStreamer : public IMovieStreamer
{
public:
	FMediaMovieStreamer();
	~FMediaMovieStreamer();

	/**
	 * If you do not want FMediaMovieStreamer to play automatically,
	 * but want to control the media yourself, then call this with true.
	 * 
	 * This also means that FMediaMovieStreamer will no longer clean up the assets when it is done.
	 * You will have to call SetMediaPlayer, SetMediaSoundComponent, etc
	 * with nullptr when you are done so FMediaMovieStreamer will no longer keep its hold on them.
	 *
	 * @param bIsMediaControlledExternally True if you want to control the media.
	 */
	MEDIAMOVIESTREAMER_API void SetIsMediaControlledExternally(bool bInIsMediaControlledExternally);

	/**
	 * Sets which media player should be playing.
	 *
	 * @param InMediaPlayer
	 */
	MEDIAMOVIESTREAMER_API void SetMediaPlayer(UMediaPlayer* InMediaPlayer);

	/**
	 * Sets what media sound component we are using.
	 *
	 * @param InMediaSoundComponent Media sound component that is being used.
	 */
	MEDIAMOVIESTREAMER_API void SetMediaSoundComponent(UMediaSoundComponent* InMediaSoundComponent);

	/**
	 * Returns the current MediaSoundComponent
	 */
	UMediaSoundComponent* GetMediaSoundComponent() { return MediaSoundComponent.Get(); }

	/**
	 * Sets what to play.
	 *
	 * @param InMediaSource Media source to play.
	 */
	MEDIAMOVIESTREAMER_API void SetMediaSource(UMediaSource* InMediaSource);

	/**
	 * Sets what media texture we are using.
	 *
	 * @param InMediaSource Media source to play.
	 */
	MEDIAMOVIESTREAMER_API void SetMediaTexture(UMediaTexture* InMediaTexture);

	FMovieStreamerExternalTick MovieStreamerPostEngineTick;
	FMovieStreamerExternalTick MovieStreamerPreEngineTick;
	FMovieStreamerExternalTick MovieStreamerPostRenderTick;

	/**
	 * Called from UMediaMovieAssets when the media ends.
	 */
	void OnMediaEnd();

	/** IMovieStreamer interface */
	virtual bool Init(const TArray<FString>& InMoviePaths, TEnumAsByte<EMoviePlaybackType> InPlaybackType) override;
	virtual void PreviousViewportInterface(const TSharedPtr<ISlateViewport>& PreviousViewportInterface) override;
	virtual void ForceCompletion() override;
	virtual bool Tick(FRHICommandListBase& RHICmdList, float DeltaTime) override;
	virtual TSharedPtr<class ISlateViewport> GetViewportInterface() override;
	virtual float GetAspectRatio() const override;
	virtual FString GetMovieName() override;
	virtual bool IsLastMovieInPlaylist() override;
	virtual void Cleanup() override;
	virtual FTextureRHIRef GetTexture() override;
	virtual FOnCurrentMovieClipFinished& OnCurrentMovieClipFinished() override;

	virtual void TickPreEngine() override;
	virtual void TickPostEngine() override;
	virtual void TickPostRender() override;

	/**
	 * A detached hold leaves the game thread running the normal engine loop, which pumps IMediaModule itself.
	 * This streamer would then be pumping the same FMediaClock from the loading thread at the same time, and
	 * FMediaClock mutates its sink array mid-tick without a lock. Init also swaps the global media time source
	 * for a wall-clock one, which is only valid while nothing else is ticking. So: only supported for media that is
	 * controlled externally, which BeginDetachedHold switches to updating only itself, with the time source restored.
	 */
	virtual bool SupportsDetachedHold() const override { return bIsMediaControlledExternally; }

	/**
	 * Holds a movie whose media is controlled externally (IGameMoviePlayer::SetDetachedBackgroundPresent). Instead of the
	 * whole media framework, the movie then updates only this streamer's player, texture and sound component, and the
	 * engine loop stops updating them until Cleanup. The game thread must leave them alone until then, so open the media
	 * before the movie starts, and let its events fire on any thread (FMediaPlayerFacade::SetAreEventsSafeForAnyThread)
	 * if they must arrive during the hold. Don't start the movie from inside a media clock tick, such as a media event
	 * handler, since the tick in progress would still update the media once more.
	 *
	 * Refused, with a warning, without a player and texture, for a playlist of more than one item, or for a sound
	 * component that ticks itself, since those would still update the media from the game thread.
	 *
	 * Nothing updates the rest of the media framework while the game thread is blocked during the hold, such as inside
	 * a map load. Other media players, and listeners of the MovieStreamer*Tick events, pause until it returns.
	 */
	virtual bool BeginDetachedHold() override;

private:
	/** Delegate for when the movie is finished. */
	FOnCurrentMovieClipFinished OnCurrentMovieClipFinishedDelegate;

	/** Viewport data for displaying to Slate. */
	TSharedPtr<FMovieViewport> MovieViewport;
	/** Texture displaying to Slate. */
	TSharedPtr<FSlateTexture2DRHIRef, ESPMode::ThreadSafe> Texture;

	/** Holds the player we are using. */
	TWeakObjectPtr<UMediaPlayer> MediaPlayer;
	/** Holds the media sound component we are using. */
	TWeakObjectPtr<UMediaSoundComponent> MediaSoundComponent;
	/** Holds the media source we are using. */
	TWeakObjectPtr<UMediaSource> MediaSource;
	/** Holds the media texture we are using. */
	TWeakObjectPtr<UMediaTexture> MediaTexture;

	/** Gets the media module to interface with MediaFramework. */
	IMediaModule* GetMediaModule();

	/** True if the media is still playing. */
	bool bIsPlaying;

	/** True if somethiing else is controlling the media. */
	bool bIsMediaControlledExternally;

	/** Stores the previous time source so we can restore it when we are done. */
	TSharedPtr<IMediaTimeSource, ESPMode::ThreadSafe> PreviousTimeSource;

	/** True from BeginDetachedHold to Cleanup, while the movie updates only the held player, texture and sound component. */
	bool bIsHoldingMedia = false;

	/**
	 * The media BeginDetachedHold took off the engine loop, for Cleanup to give back. Strong references, since the loading
	 * thread updates them while the game thread runs garbage collection.
	 */
	TStrongObjectPtr<UMediaPlayer> HeldPlayer;
	TStrongObjectPtr<UMediaTexture> HeldTexture;
	TStrongObjectPtr<UMediaSoundComponent> HeldSoundComponent;
	/** The held player's facade, which the loading thread ticks during the hold. */
	TSharedPtr<FMediaPlayerFacade, ESPMode::ThreadSafe> HeldPlayerFacade;

	/** Timecode of the last tick of the held media, written only by the thread that ticks it. */
	FTimespan HeldTimecode = FTimespan::MinValue();
	/** Time between the last two ticks of the held media. */
	FTimespan HeldDeltaTime;
};
