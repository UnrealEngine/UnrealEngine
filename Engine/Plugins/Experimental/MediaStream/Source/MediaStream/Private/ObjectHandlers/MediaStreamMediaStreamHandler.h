// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IMediaStreamObjectHandler.h"

class FMediaStreamMediaStreamHandler : public IMediaStreamObjectHandler
{
public:
	static UClass* GetClass();

	//~ Begin IMediaStreamObjectHandler
	virtual UMediaPlayer* CreateOrUpdatePlayer(UMediaStream* InMediaStream, UObject* InObject, UMediaPlayer* InCurrentPlayer) override;
	//~ End IMediaStreamObjectHandler
};
