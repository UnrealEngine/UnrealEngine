// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "MediaProfilePlaybackManager.generated.h"

class UMediaSource;
class UMediaTexture;
class UMediaPlayer;
class UMediaProfile;

/** Manages playback of media items within a media profile */
UCLASS()
class MEDIAFRAMEWORKUTILITIES_API UMediaProfilePlaybackManager : public UObject
{
	GENERATED_BODY()

public:
	UMediaProfilePlaybackManager(const FObjectInitializer& ObjectInitializer);
	
public:
	/**
	 * Gets the media texture that is outputting the specified media source
	 * @param InMediaSourceIndex The index of the media source within the media profile
	 * @return The media texture for the specified media source, or null if no media source exists at the specified index
	 */
	UMediaTexture* GetSourceMediaTextureFromIndex(int32 InMediaSourceIndex) const;

	/**
	 * Gets the media texture that is outputting the specified media source
	 * @param InMediaSource The media source within the media profile
	 * @return The media texture for the specified media source, or null if the media source is not a valid member of the media profile
	 */
	UMediaTexture* GetSourceMediaTexture(UMediaSource* InMediaSource) const;

	/**
	 * Opens and begins playing the specified media source 
	 * @param InMediaSourceIndex The index of the media source within the media profile
	 * @return The media texture that is outputting the media source, or null if no media source exists at the specified index
	 */
	UMediaTexture* OpenSourceFromIndex(int32 InMediaSourceIndex);

	/**
	 * Opens and begins playing the specified media source 
	 * @param InMediaSource The media source within the media profile
	 * @return The media texture that is outputting the media source, or null if the media source is not a valid member of the media profile
	 */
	UMediaTexture* OpenSource(UMediaSource* InMediaSource);

	/**
	 * Closes the specified media source, and optionally destroys the media player that was playing the source
	 * @param InMediaSourceIndex The index of the media source within the media profile
	 * @param bDestroyMediaPlayer Optional parameter to destroy the media player playing the source or not
	 */
	void CloseSourceFromIndex(int32 InMediaSourceIndex, bool bDestroyMediaPlayer = false);
	
	/**
	 * Closes the specified media source, and optionally destroys the media player that was playing the source
	 * @param InMediaSource The media source within the media profile
	 * @param bDestroyMediaPlayer Optional parameter to destroy the media player playing the source or not
	 */
	void CloseSource(UMediaSource* InMediaSource, bool bDestroyMediaPlayer = false);

private:
	/**
	 * Attempts to find an existing media player for the specified source, and creates one if an existing one is not found
	 * @param InMediaSourceIndex The index of the media source within the media profile
	 * @return The media player for the media source, or null if no media source exists at the specified index
	 */
	UMediaPlayer* FindOrCreateMediaPlayerForIndex(int32 InMediaSourceIndex);

	/**
	 * Processes a change to a media source's slot index, moving any existing media players around to the correct media textures
	 * @param InOriginalMediaSourceIndex The original index of the media source, or INDEX_NONE if we are processing an insert
	 * @param InNewMediaSourceIndex The new index of the media source, or INDEX_NONE if we are processing a delete
	 */
	void ChangeMediaSourceIndex(int32 InOriginalMediaSourceIndex, int32 InNewMediaSourceIndex);
	
	/** Gets the media profile that owns this playback manager */
	UMediaProfile* GetOwningMediaProfile() const;
	
private:
	/** A map of media players, where the hash key is the index of the media source the player is playing */
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UMediaPlayer>> MediaSourcePlayers;

	/** A list of media textures to use to output the corresponding media sources */
	UPROPERTY(Transient)
	TArray<TSoftObjectPtr<UMediaTexture>> MediaSourceTextures;

	friend class UMediaProfile;
};
