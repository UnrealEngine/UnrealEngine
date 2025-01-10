// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/EngineSubsystem.h"

#include "MediaStreamObjectHandlerSubsystem.generated.h"

class UMediaPlayer;
class UMediaStream;

/**
 * Subsystem for blueprint-style interaction with the Object Handler Manager.
 */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = "Media Stream")
class UMediaStreamObjectHandlerSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * @return Gets the instance of this subsystem.
	 */
	UFUNCTION(BlueprintPure, Category = "Media Stream|Object")
	static MEDIASTREAM_API UMediaStreamObjectHandlerSubsystem* Get();

	/**
	 * Checks whether the given class has a class handler. Checks each super class too.
	 * @param InClass The class to check.
	 * @return True if any handler can handle the class.
	 */
	UFUNCTION(BlueprintPure, Category = "Media Stream|Object")
	MEDIASTREAM_API bool CanHandleObject(const UClass* InClass) const;

	/**
	 * Checks whether a class has a handler registered.
	 * @param InClass The class to check. Must be an exact match.
	 * @return True if the handler is registered.
	 */
	UFUNCTION(BlueprintPure, Category = "Media Stream|Object")
	MEDIASTREAM_API bool HasObjectHandler(const UClass* InClass) const;

	/**
	 * Creates a media player for a given Media Stream and source object.
	 * @param InMediaStream The Media Stream container.
	 * @param InPlaybackSource The playback source.
	 * @param InCurrentPlayer The current player to update or null.
	 * @return A media player or nullptr on failure.
	 */
	UFUNCTION(BlueprintCallable, Category = "Media Stream|Object")
	MEDIASTREAM_API UMediaPlayer* CreateMediaPlayer(UMediaStream* InMediaStream, UObject* InPlaybackSource, UMediaPlayer* InCurrentPlayer) const;
};
