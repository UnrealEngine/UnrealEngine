// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
