// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"

#include "AsyncPhysicsTimestamp.generated.h"

USTRUCT()
struct FAsyncPhysicsTimestamp
{
	GENERATED_BODY()

	/** Check if the server and local frames are valid */
	bool IsValid() const
	{
		return ServerFrame != INDEX_NONE && LocalFrame != INDEX_NONE;
	}
	UPROPERTY()
	int32 ServerFrame = INDEX_NONE;

	UPROPERTY()
	int32 LocalFrame = INDEX_NONE;

};
