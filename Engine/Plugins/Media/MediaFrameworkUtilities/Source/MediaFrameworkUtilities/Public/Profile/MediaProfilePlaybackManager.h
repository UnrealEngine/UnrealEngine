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
	 * Checks the specified media texture to see if it is being used by the media profile to play one of its media sources
	 * @param InMediaTexture The media texture to test
	 * @param OutMediaSourceIndex The media source index in the media profile that is using the texture, or INDEX_NONE if there is none
	 * @return true if the media texture is being used by the active media profile; otherwise false
	 */
	bool IsValidSourceMediaTexture(UMediaTexture* InMediaTexture, int32& OutMediaSourceIndex) const;
	
	/**
	 * Opens and begins playing the specified media source 
	 * @param InMediaSourceIndex The index of the media source within the media profile
	 * @param InConsumer If not null, this consumer will be added to the list of consumers using the open media source
	 * @return The media texture that is outputting the media source, or null if no media source exists at the specified index
	 */
	UMediaTexture* OpenSourceFromIndex(int32 InMediaSourceIndex, void* InConsumer = nullptr);

	/**
	 * Opens and begins playing the specified media source 
	 * @param InMediaSource The media source within the media profile
	 * @param InConsumer If not null, this consumer will be added to the list of consumers using the open media source
	 * @return The media texture that is outputting the media source, or null if the media source is not a valid member of the media profile
	 */
	UMediaTexture* OpenSource(UMediaSource* InMediaSource, void* InConsumer = nullptr);

	/**
	 * Gets whether a media source is currently open
	 * @param InMediaSourceIndex The index of the media source within the media profile
	 * @param InConsumer If not null, additionally checks if the specified consumer is using the media source
	 * @return true if the media source is open (and being used by InConsumer, if provided); otherwise false
	 */
	bool IsSourceOpenFromIndex(int32 InMediaSourceIndex, void* InConsumer = nullptr) const;

	/**
	 * Gets whether a media source is currently open
	 * @param InMediaSource The media source within the media profile
	 * @param InConsumer If not null, additionally checks if the specified consumer is using the media source
	 * @return true if the media source is open (and being used by InConsumer, if provided); otherwise false
	 */
	bool IsSourceOpen(UMediaSource* InMediaSource, void* InConsumer = nullptr) const;
	
	/** Arguments that control what happens when a media source is closed */
	struct FCloseSourceArgs
	{
		/** The consumer requesting the media source be closed */
		void* Consumer = nullptr;

		/** Indicates that the media player should be destroyed after closing */
		bool bDestroyMediaPlayer = false;

		/** Indicates that the media source should be closed even if it still has active consumers */
		bool bForceClose = false;

		/** Indicates that the media source should stay open even if there are no active consumers */
		bool bSoftClose = false;

		FCloseSourceArgs() { }
	};
	
	/**
	 * Closes the specified media source, and optionally destroys the media player that was playing the source
	 * @param InMediaSourceIndex The index of the media source within the media profile
	 * @param InArgs Arguments that control what happens when the media source is closed
	 */
	void CloseSourceFromIndex(int32 InMediaSourceIndex, const FCloseSourceArgs& InArgs = FCloseSourceArgs());
	
	/**
	 * Closes the specified media source, and optionally destroys the media player that was playing the source
	 * @param InMediaSource The media source within the media profile
	 * @param InArgs Arguments that control what happens when the media source is closed
	 */
	void CloseSource(UMediaSource* InMediaSource, const FCloseSourceArgs& InArgs = FCloseSourceArgs());

	/**
	 * Closes all media sources that are being played by a specified consumer
	 * @param InArgs Arguments that control what happens when the media source is closed
	 */
	void CloseSourcesForConsumer(const FCloseSourceArgs& InArgs);
	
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

	/** Registers a consumer with a specific media player */ 
	void RegisterMediaSourceConsumer(UMediaPlayer* InMediaPlayer, void* InConsumer);

	/** Unregisters a consumer with a sepcific media player */
	void UnregisterMediaSourceConsumer(UMediaPlayer* InMediaPlayer, void* InConsumer);

	/** Gets the number of consumers that have registered as using the specified media player */
	int32 GetMediaSourceConsumerCount(UMediaPlayer* InMediaPlayer) const;
	
private:
	/** A map of media players, where the hash key is the index of the media source the player is playing */
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UMediaPlayer>> MediaSourcePlayers;

	/** A list of media textures to use to output the corresponding media sources */
	UPROPERTY(Transient)
	TArray<TSoftObjectPtr<UMediaTexture>> MediaSourceTextures;

	/** Keeps track of registered consumers that are actively using an open media source */
	TMap<TObjectPtr<UMediaPlayer>, TSet<void*>> SourceConsumers;
	
	friend class UMediaProfile;
};
