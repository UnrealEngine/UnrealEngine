// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"

#include "PropertyValueIteratorTestObject.generated.h"

#if WITH_TESTS

USTRUCT()
struct FPropertyValueIteratorTestStruct
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Number = 0;

	bool operator==(const FPropertyValueIteratorTestStruct& Other) const
	{
		return Number == Other.Number;
	}

	friend uint32 GetTypeHash(const FPropertyValueIteratorTestStruct& Struct)
	{
		return ::GetTypeHash(Struct.Number);
	}
};

UCLASS()
class UPropertyValueIteratorTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TMap<FName, int32> NameToIntMap;

	UPROPERTY()
	TMap<FName, FPropertyValueIteratorTestStruct> NameToStructMap;

	UPROPERTY()
	TMap<FPropertyValueIteratorTestStruct, int32> StructToIntMap;

	UPROPERTY()
	TMap<TObjectPtr<UObject>, int32> ObjectToIntMap;

	UPROPERTY()
	TMap<TSoftObjectPtr<UObject>, int32> SoftObjectToIntMap;
};

UCLASS()
class UPropertyValueIteratorNestedContainerTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<TOptional<int32>> OptionalIntArray;

	UPROPERTY()
	TMap<FName, TOptional<int32>> NameToOptionalIntMap;

	UPROPERTY()
	TOptional<TArray<int32>> IntArrayOptional;
};

#endif // WITH_TESTS
