// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/TypeHash.h"

/** Keys an ambient lighting volume's capture state on the render thread. New per render state, so a recreate never inherits state; invalid without one. */
struct FAmbientLightingVolumeCaptureId
{
	uint64 Value = 0;

	bool IsValid() const
	{
		return Value != 0;
	}

	bool operator==(FAmbientLightingVolumeCaptureId Other) const
	{
		return Value == Other.Value;
	}

	friend uint32 GetTypeHash(FAmbientLightingVolumeCaptureId Id)
	{
		return GetTypeHash(Id.Value);
	}
};
