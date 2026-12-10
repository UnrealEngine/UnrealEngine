// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "VerseTestNativeImportAsStruct.generated.h"

USTRUCT()
struct FVerseTestNativeImportAsStruct
{
	GENERATED_BODY()

	int64 Property = 0;

	// This property tests that Verse-imported UHT structs with nullable object
	// pointers don't trip the validation that Verse references are non-null
	// when reading an instance of the struct from a class field.
	UPROPERTY()
	TObjectPtr<UObject> NullableObjectPtr;
};

struct alignas(16) FAlignMeTo16Bytes
{
	int64 Property;
	int64 OtherProperty;
};

USTRUCT()
struct FVerseTestNativeImportAsStruct16
{
	GENERATED_BODY()

	FAlignMeTo16Bytes AlignMeTo16Bytes{};
};
