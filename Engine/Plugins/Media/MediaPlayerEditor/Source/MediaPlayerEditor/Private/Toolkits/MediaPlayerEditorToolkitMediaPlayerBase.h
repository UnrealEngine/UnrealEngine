// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Toolkits/MediaPlayerEditorToolkitBase.h"

class UMediaPlayer;

#define UE_API MEDIAPLAYEREDITOR_API

/**
 * Base class for all Media Player Editor Toolkits using Media Players
 */
class FMediaPlayerEditorToolkitMediaPlayerBase
	: public FMediaPlayerEditorToolkitBase
{
public:
	/**
	 * Creates and initializes a new instance.
	 *
	 * @param InStyle The style set to use.
	 */
	FMediaPlayerEditorToolkitMediaPlayerBase(const TSharedRef<ISlateStyle>& InStyle);

	//~ Begin FAssetEditorToolkit
	virtual void OnClose() override;
	//~ End FAssetEditorToolkit

	//~ Begin FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& InCollector) override;
	//~ End FGCObject

protected:
	/** The media player to play the media with. */
	TObjectPtr<UMediaPlayer> MediaPlayer;

	/**
	 * Gets the playback rate for fast forward.
	 *
	 * @return Forward playback rate.
	 */
	float GetForwardRate() const;

	/**
	 * Gets the playback rate for reverse.
	 *
	 * @return Reverse playback rate.
	 */
	float GetReverseRate() const;

	//~ Begin FMediaPlayerEditorToolkitBase
	virtual void BindCommands() override;
	//~ End FMediaPlayerEditorToolkitBase
};

#undef UE_API
