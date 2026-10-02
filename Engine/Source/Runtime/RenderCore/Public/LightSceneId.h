// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/TypeHash.h"

class FLightSceneId
{
public:
	FLightSceneId() = default;
	explicit FLightSceneId(int32 InIndex) : Index(InIndex) {}

	bool IsValid() const { return Index != INDEX_NONE; }

	friend uint32 GetTypeHash(FLightSceneId Id)
	{
		return GetTypeHash(Id.Index);
	}

	bool operator==(const FLightSceneId& B) const = default;

	int32 GetIndex() const { return Index; }

protected:
	int32 Index = INDEX_NONE;
};
