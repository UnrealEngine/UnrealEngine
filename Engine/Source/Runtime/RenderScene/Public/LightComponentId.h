// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/ThreadSafeCounter.h"
#include "Templates/TypeHash.h"

#define UE_API RENDERSCENE_API

/**
 * Class used to identify ULightComponents on the rendering thread without having to pass the pointer around,
 * Which would make it easy for people to access game thread variables from the rendering thread.
 */
class FLightComponentId
{
public:
	FLightComponentId()
		: IDValue(0)
	{
	}

	inline bool IsValid() const
	{
		return IDValue > 0;
	}

	inline bool operator==(FLightComponentId OtherId) const
	{
		return IDValue == OtherId.IDValue;
	}
	
	inline bool operator<(FLightComponentId OtherId) const
	{
		return IDValue < OtherId.IDValue;
	}

	friend uint32 GetTypeHash(FLightComponentId Id)
	{
		return GetTypeHash(Id.IDValue);
	}

	UE_API static FLightComponentId GetNextId();

private:
	uint32 IDValue;

	static UE_API FThreadSafeCounter NextLightId;

	FLightComponentId(uint32 InIDValue)
	: IDValue(InIDValue)
	{
	}
};

#undef UE_API
