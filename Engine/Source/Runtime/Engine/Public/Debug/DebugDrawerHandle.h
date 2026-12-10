// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreTypes.h"
#include "Templates/TypeHash.h"

/** Identifies a registration with UDebugDrawService. Invalid when default constructed or when registration failed. */
class FDebugDrawerHandle
{
public:
	FDebugDrawerHandle() = default;

	bool IsValid() const
	{
		return Id != 0;
	}

	void Reset()
	{
		Id = 0;
	}

	bool operator==(const FDebugDrawerHandle& Other) const = default;

	friend uint32 GetTypeHash(const FDebugDrawerHandle& Handle)
	{
		return GetTypeHash(Handle.Id);
	}

private:
	friend class UDebugDrawService;

	explicit FDebugDrawerHandle(uint64 InId)
		: Id(InId)
	{
	}

	uint64 Id = 0;
};
