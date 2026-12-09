// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "GuidConverterTest.generated.h"


/** A struct holding an FGuid member, as a struct parameter with a default does */
USTRUCT(BlueprintType)
struct FGuidConverterTestHolder
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid HeldGuid;
};

/** A struct holding a map of GUIDs whose default is not empty */
USTRUCT(BlueprintType)
struct FGuidConverterTestMapHolder
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FString, FGuid> HeldGuids = {{TEXT("First"), FGuid(1, 2, 3, 4)}};
};

/** A struct holding values with converters of their own, other than a lone FGuid */
USTRUCT(BlueprintType)
struct FGuidConverterTestConverterHolder
{
	GENERATED_BODY()

	// The vector converter claims a struct member only when it is tagged Spatial.
	UPROPERTY(meta=(Spatial))
	FVector Offset = FVector(1.0, 2.0, 3.0);

	UPROPERTY()
	TArray<FGuid> HeldGuids = {FGuid(1, 2, 3, 4)};
};

/** A struct holding a map entry whose value is a null reference */
USTRUCT(BlueprintType)
struct FGuidConverterTestNullReferenceHolder
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<FString, TObjectPtr<UObject>> HeldReferences = {{TEXT("Empty"), nullptr}};
};

UCLASS(BlueprintType)
class UGuidConverterTestObject : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, Category="GuidConverterTest")
	void TestGuidParam(FGuid TestGuid) {}

	UFUNCTION(BlueprintCallable, Category="GuidConverterTest")
	void TestDefault(FGuid TestGuid = FGuid()) {}

	UFUNCTION(BlueprintCallable, Category="GuidConverterTest")
	void TestStructDefault(FGuidConverterTestHolder Holder = FGuidConverterTestHolder()) {}

	UFUNCTION(BlueprintCallable, Category="GuidConverterTest")
	void TestMapDefault(const TMap<FName, FGuid>& Guids, FGuidConverterTestMapHolder Holder = FGuidConverterTestMapHolder()) {}

	UFUNCTION(BlueprintCallable, Category="GuidConverterTest")
	void TestConverterDefault(FGuidConverterTestConverterHolder Holder = FGuidConverterTestConverterHolder()) {}

	UFUNCTION(BlueprintCallable, Category="GuidConverterTest")
	void TestNullReferenceMapDefault(FGuidConverterTestNullReferenceHolder Holder = FGuidConverterTestNullReferenceHolder()) {}
};

/** A typed id: a struct derived from FGuid that adds nothing to it */
USTRUCT()
struct FGuidConverterTestTypedId : public FGuid
{
	GENERATED_BODY()
};

/** A struct derived from FGuid that adds a member of its own */
USTRUCT()
struct FGuidConverterTestExtendedGuid : public FGuid
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Extra = 0;
};

USTRUCT(BlueprintType)
struct FGuidConverterTest
{
	GENERATED_BODY()
public:
	UPROPERTY()
	FGuid TestGuid;

	/**
	 * TestDocumentedGuidDesc
	 */
	UPROPERTY()
	FGuid TestDocumentedGuid;

	UPROPERTY()
	FGuidConverterTestTypedId TestTypedId;

	UPROPERTY()
	FGuidConverterTestExtendedGuid TestExtendedGuid;
};
