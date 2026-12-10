// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Brushes/SlateImageBrush.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class UMediaPlayer;
class UMediaTexture;

namespace UE::TaggedAssetBrowser
{

/**
 * Owns the media player, texture and brush that preview movies are decoded into, and reuses them for every movie it
 * is asked to play. Preview movies are short and only one is on screen at a time, so an owner allocates a single
 * player and hands it to whichever SAssetPreviewMovie needs it rather than paying for a player per widget.
 *
 * The consequence is that a player drives one movie at a time: the last widget to ask for playback wins, and asking
 * for the movie that is already playing is a no-op rather than a restart. Playback is therefore not tied to the
 * lifetime of any one widget.
 *
 * That makes stopping the owner's job, and an owner does it by selection: Stop() whenever the asset being previewed
 * changes, letting whichever widget still wants a movie ask for it again.
 *
 * Playback therefore tracks the selection and not whether anything is painting the widget. A preview can keep
 * decoding unseen while its slot is collapsed or its tab is switched away, until the next selection change stops it.
 * Following paint instead would need a per-widget heartbeat and a claim on the player, which is more machinery than
 * one small looping clip is worth.
 *
 * Owners are expected to be long lived UI (an asset browser, an asset editor) that outlives the widgets it shares
 * the player with; the player itself owns nothing beyond its transient media objects.
 */
class FAssetPreviewMoviePlayer : public TSharedFromThis<FAssetPreviewMoviePlayer>
{
public:
	explicit FAssetPreviewMoviePlayer(const FVector2D& InImageSize = FVector2D(256.f, 192.f));
	~FAssetPreviewMoviePlayer();

	/** Whether the path names a media source that exists. Resolved through the asset registry, so nothing is loaded. */
	static bool IsPlayableMovie(const FSoftObjectPath& InMoviePath);

	/** Loads and plays the movie, replacing whatever this player was playing. Returns whether the movie could be opened. */
	bool PlayMovie(const FSoftObjectPath& InMoviePath);

	/** Stops playback and releases the media source. */
	void Stop();

	/** The brush movies are rendered into. Valid for the lifetime of this player; only its contents change per movie. */
	const FSlateBrush* GetImageBrush() const { return ImageBrush.Get(); }

	void SetImageSize(const FVector2D& InImageSize);

	/**
	 * Resizes the brush to the dimensions of whatever is currently playing.
	 *
	 * Media opens asynchronously, so the real dimensions are not known when playback is requested; until
	 * they are, the brush keeps the size it was constructed with. Callers poll this while displaying.
	 */
	void UpdateImageSizeFromMedia();

private:
	bool IsPlayingMovie(const FSoftObjectPath& InMoviePath) const { return bIsPlaying && CurrentMoviePath == InMoviePath; }

	TStrongObjectPtr<UMediaPlayer> MediaPlayer;
	TStrongObjectPtr<UMediaTexture> MediaTexture;
	TUniquePtr<FSlateImageBrush> ImageBrush;
	FSoftObjectPath CurrentMoviePath;
	bool bIsPlaying = false;
};

/**
 * Displays a movie asset through a player supplied by the owner, so several of these can share one player. Sizing is
 * left to the caller, as with a thumbnail widget.
 *
 * The widget only ever asks the player to start a movie; it never stops one. Destroying it leaves the player running,
 * because the widget replacing it has already asked for its own movie by then. Stopping belongs to the player's
 * owner, which does it when the selection changes rather than when this widget stops being visible.
 */
class SAssetPreviewMovie : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAssetPreviewMovie)
		{
		}
		/** The media source asset to play. */
		SLATE_ARGUMENT(FSoftObjectPath, MoviePath)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FAssetPreviewMoviePlayer>& InMoviePlayer);

	/** Plays a different movie through the same player. */
	void SetMoviePath(const FSoftObjectPath& InMoviePath);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TSharedPtr<FAssetPreviewMoviePlayer> MoviePlayer;
};

} // namespace UE::TaggedAssetBrowser
