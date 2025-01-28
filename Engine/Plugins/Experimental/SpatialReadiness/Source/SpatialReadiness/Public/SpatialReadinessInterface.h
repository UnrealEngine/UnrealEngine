// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UnreadyVolumeHandle.h"

class FUnreadyVolumeHandle;

class ISpatialReadiness
{
public:
	virtual ~ISpatialReadiness() = default;

	virtual FUnreadyVolumeHandle AddUnreadyVolume(const FBox& AABB, const FString& Description) = 0;
	virtual void RemoveUnreadyVolume(FUnreadyVolumeHandle Handle) = 0;
};