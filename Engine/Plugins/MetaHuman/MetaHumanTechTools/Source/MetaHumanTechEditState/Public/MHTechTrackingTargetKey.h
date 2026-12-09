// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/SoftObjectPath.h"

#include "MHTechTrackingTargetKey.generated.h"

/** Identity of one imported head asset. Preview placement is deliberately not part of the key. */
USTRUCT()
struct FMHTechTrackingTargetKey
{
	GENERATED_BODY()

	UPROPERTY()
	FSoftObjectPath AssetPath;

	friend FArchive& operator<<(FArchive& Ar, FMHTechTrackingTargetKey& Key)
	{
		return Ar << Key.AssetPath;
	}

	bool IsValid() const
	{
		return AssetPath.IsValid();
	}

	bool operator==(const FMHTechTrackingTargetKey& Other) const
	{
		return AssetPath == Other.AssetPath;
	}

	friend uint32 GetTypeHash(const FMHTechTrackingTargetKey& Key)
	{
		return GetTypeHash(Key.AssetPath);
	}
};
