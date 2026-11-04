// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/TypeHash.h"

namespace UE::AssetProvenance
{
/**
 * Names one sensitive value of a working manifest, from CollectSensitiveInfo until the signature that follows it.
 * Transient: its meaning is private to the IDataProvenance implementation that handed it out.
 */
struct FSensitiveDataHandle
{
	/** Assigned by the IDataProvenance implementation. INDEX_NONE names nothing. */
	int32 Value = INDEX_NONE;

	friend bool operator==(FSensitiveDataHandle, FSensitiveDataHandle) = default;
	friend uint32 GetTypeHash(FSensitiveDataHandle InHandle) { return GetTypeHash(InHandle.Value); }
};
}
