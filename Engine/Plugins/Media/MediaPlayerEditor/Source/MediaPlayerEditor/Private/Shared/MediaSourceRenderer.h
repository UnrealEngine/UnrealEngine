// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MediaSourceRendererInterface.h"
#include "TickableEditorObject.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"

#include "MediaSourceRenderer.generated.h"

class UMediaPlayer;
class UMediaSource;
class UMediaTexture;
struct FMediaTextureTrackerObject;

namespace UE::MediaPlayerEditor { class FThumbnailTileVisibilityProvider; }

/** Renders a media source to a texture in editor builds. */
UCLASS()
class UMediaSourceRenderer : public UObject
	, public IMediaSourceRendererInterface
	, public FTickableEditorObject
{
	GENERATED_BODY()

public:
	/** IMediaSourceRendererInterface interface */
	virtual UMediaTexture* Open(UMediaSource* InMediaSource) override;

	/** FTickableEditorObject interface */
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UMediaSourceRenderer, STATGROUP_Tickables); }

	/** UObject interface */
	virtual void BeginDestroy() override;

private:
	/**
	 * Cleans everything up.
	 * The media textue will remain so it can be used/reused.
	 */
	void Close();

	/**
	 * Publishes a capture-sized tile-visibility request for MediaTexture via FMediaTextureTracker.
	 * Tiled/mipped readers otherwise default to loading every mip and tile of the source.
	 * No-op when there is no texture or a provider is already registered.
	 */
	void RegisterTileVisibilityProvider();

	/** Drops the tracker registration and the provider. Safe to call when never registered. */
	void UnregisterTileVisibilityProvider();

	/** Holds the player we are using. */
	UPROPERTY(Transient)
	TObjectPtr<UMediaPlayer> MediaPlayer = nullptr;

	/** Holds the media source we are using. */
	UPROPERTY(Transient)
	TObjectPtr<UMediaSource> MediaSource = nullptr;

	/** Holds the media texture we are using. */
	UPROPERTY(Transient)
	TObjectPtr<UMediaTexture> MediaTexture = nullptr;

	/** Tile-visibility provider handed to tiled/mipped readers. Null while unregistered. */
	TSharedPtr<UE::MediaPlayerEditor::FThumbnailTileVisibilityProvider, ESPMode::ThreadSafe> TileVisibilityProvider;

	/** Tracker entry binding TileVisibilityProvider to MediaTexture. Null while unregistered. */
	TSharedPtr<FMediaTextureTrackerObject, ESPMode::ThreadSafe> TextureTrackerObject;

	enum class EState
	{
		Closed,
		Opening,
		Open,
		Playing,
		NotSupported,
		Failed,
		TimedOut,
		Errored
	};
	EState CurrentState = EState::Closed;
	float WatchdogTimeRemaining = 0.0f;
	UFUNCTION()
	void OnMediaOpened(FString InURL);
	UFUNCTION()
	void OnMediaOpenFailed(FString InURL);
};
