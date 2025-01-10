// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class UMediaPlayer;
class UMediaStream;
class UObject;

/**
 * Implement this interface to add a new object handler.
 * If the derived class has a static UClass* Class then it can be added without specifying it.
 */
class IMediaStreamObjectHandler : public TSharedFromThis<IMediaStreamObjectHandler>
{
public:
	virtual ~IMediaStreamObjectHandler() = default;

	/**
	 * Create a media player for the provided object.
	 * @param InMediaStream The container for the player.
	 * @param InObject The object for which to create a player.
	 * @param InCurrentPlayer The current player to update or null.
	 * @return A player or nullptr.
	 */
	virtual UMediaPlayer* CreateOrUpdatePlayer(UMediaStream* InMediaStream, UObject* InObject, UMediaPlayer* InCurrentPlayer) = 0;
};
