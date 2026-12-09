// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/ObjectMacros.h"

#include "TypedElementDatabaseDebugTypes.generated.h"

UENUM()
enum class ETedsDebugEnum : int8
{
	Red,
	Blue,
	Green,
	Yellow,
	Black,
	Pink,
	Orange,
	Purple
};

USTRUCT(meta=(EditorDataStorage_DynamicColumnTemplate))
struct FTestDynamicColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FString TestString;

	// Note: Not trivial type to check that non-default move/copying works
	// Should work regardless of UPROPERTY
	TArray<int32> IntArray;
};

USTRUCT(meta=(EditorDataStorage_DynamicColumnTemplate))
struct FTestDynamicTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Reports its own destruction through a counter the test owns, so a test can verify that whoever holds the
 * struct ran its destructor. The counter is deliberately not a UPROPERTY so an instance that was zeroed but
 * never constructed leaves it null and reports nothing. The user declared destructor is what keeps the struct
 * out of the plain-old-data and no-destructor categories.
 */
USTRUCT()
struct FTestDestructionCounter
{
	GENERATED_BODY()

	/** Value a default constructed instance carries, chosen so it can't be mistaken for zeroed memory. */
	static constexpr int32 ConstructedMarker = 0x5A5A5A5A;

	~FTestDestructionCounter()
	{
		if (DestructionCount != nullptr)
		{
			++(*DestructionCount);
		}
	}

	int32* DestructionCount = nullptr;
	int32 Marker = ConstructedMarker;
};
