// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Timespan.h"
#include "Evaluation/MovieScenePropertyTemplate.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API MEDIACOMPOSITING_API

class FMovieSceneMediaPlayerStore;
class IMediaPlayerProxy;
class UMediaPlayer;
class UMediaTexture;
enum class EMediaEvent;


/**
 * Persistent data that's stored for each currently evaluating section.
 */
struct FMovieSceneMediaData
	: PropertyTemplate::FSectionData
{
	/** Default constructor. */
	UE_API FMovieSceneMediaData();

	/** Virtual destructor. */
	UE_API virtual ~FMovieSceneMediaData() override;

public:

	/**
	 * Get the media player used by this persistent data.
	 *
	 * @return The currently used media player, if any.
	 */
	UE_API UMediaPlayer* GetMediaPlayer();

	/**
	 * Get the optional proxy object used by this persistent data.
	 */
	UObject* GetPlayerProxy() { return PlayerProxy.Get(); }

	/**
	 * Get the layer index we are using (when using a proxy).
	 */
	int32 GetProxyLayerIndex() { return ProxyLayerIndex; }

	/**
	 * Get the texture index we are using (when using a proxy).
	 */
	int32 GetProxyTextureIndex() { return ProxyTextureIndex; }

	/**
	 * Set the time to seek to after opening a media source has finished.
	 *
	 * @param Time The time to seek to.
	 */
	UE_API void SeekOnOpen(FTimespan Time);

	/** Set up this persistent data object. */
	UE_API void Setup(const TSharedPtr<FMovieSceneMediaPlayerStore>& InMediaPlayerStore, const UObject* InSection, UMediaPlayer* OverrideMediaPlayer, UObject* InPlayerProxy, int32 InProxyLayerIndex, int32 InProxyTextureIndex);

	/**
	 * Called from FMovieSceneMediaSectionTemplate::Initialize.
	 */
	UE_API void Initialize(bool bIsEvaluating);

	/**
	 * Called from FMovieSceneMediaSectionTemplate::TearDown.
	 */
	UE_API void TearDown();

	/**
	 * Stores if the aspect ratio has been set yet.
	 */
	bool bIsAspectRatioSet;

	/**
	 * Indicate if player is looping from the corresponding media section parameter.
	 * We need to store this here to have it in HandleMediaPlayerEvent.
	 */
	bool bIsLooping = false;

	/**
	 * If specified, this is the playback range calculated from the section and sequencer.
	 * We need to store this here to have it in HandleMediaPlayerEvent.
	 */
	TRange<FTimespan> PlaybackRange;

private:
	/**
	 * Does the work needed so we can use our proxy media texture.
	 */
	UE_API void StartUsingProxyMediaTexture();

	/**
	 * Does the work needed when we no longer use our proxy media texture.
	 */
	UE_API void StopUsingProxyMediaTexture();

	/** Callback for media player events. */
	UE_API void HandleMediaPlayerEvent(EMediaEvent Event);

private:
	bool bOverrideMediaPlayer;

	/** The media player used by this object. */
	UMediaPlayer* MediaPlayer;
	/** Optional proxy for the media player. */
	TWeakObjectPtr<UObject> PlayerProxy;
	/** Media texture allocated from the proxy. */
	TWeakObjectPtr<UMediaTexture> ProxyMediaTexture;
	/** Layer that this section should reside in. */
	int32 ProxyLayerIndex;
	/** Index of texture allocated from the proxy. */
	int32 ProxyTextureIndex;

	/** The time to seek to after the media source is opened. */
	FTimespan SeekOnOpenTime;

	/** Pointer to the media player store this section data was setup with. Will be used to return the media player to the store on destruction. */
	TWeakPtr<FMovieSceneMediaPlayerStore> MediaPlayerStoreWeak;

	/** Owning Media Section. Used as persistent identifier for media player data. */
	FObjectKey MediaSection;
};

#undef UE_API
