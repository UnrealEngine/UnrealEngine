// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"

#include "ProvenanceDataPayload.generated.h"

/**
 * What one standard wrote through IDataProvenance::Save.
 *
 * A struct rather than a bare TArray because the reflection system does not support a container inside a container,
 * and these are stored per standard in a map.
 */
USTRUCT()
struct FProvenanceDataPayload
{
	GENERATED_BODY()

	/** Opaque here on purpose: only the standard that produced these bytes knows how to read them. */
	UPROPERTY()
	TArray<uint8> Bytes;
};
