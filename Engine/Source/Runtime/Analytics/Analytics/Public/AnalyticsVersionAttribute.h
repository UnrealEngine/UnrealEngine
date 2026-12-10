// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AnalyticsEventAttribute.h"

/**
 * Basic Major.Minor.Patch version triple for tagging analytics event schemas.
 * @remarks This version attribute is reserved for analytics use cases, and is subject to change to support downstream analytics and telemetry uses.
 */
struct FAnalyticsVersionAttribute
{
	uint8 Major = 0;
	uint8 Minor = 0;
	uint8 Patch = 0;

	/**
	 * Serializes as a string.
	 * @return String representation of the analytics version attribute.
	 */
	FString ToString() const
	{
		return FString::Printf(TEXT("%d.%d.%d"), Major, Minor, Patch);
	}

	/** 
	 * Serializes as a JSON object for direct use as an analytics event attribute value.
	 * @return JSON fragment representation of the analytics version attribute.
	 */
	FJsonFragment ToJsonFragment() const
	{
		return FJsonFragment(FString::Printf(TEXT("{\"Major\":%d,\"Minor\":%d,\"Patch\":%d}"), Major, Minor, Patch));
	}
};
