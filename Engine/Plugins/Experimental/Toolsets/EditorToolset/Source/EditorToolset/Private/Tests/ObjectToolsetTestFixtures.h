// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/UnrealType.h"

#include "ObjectToolsetTestFixtures.generated.h"

/** Nested struct used by UObjectToolsetTestContainerObject::StructProp. */
USTRUCT(BlueprintType)
struct FObjectToolsetTestStruct
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	FString Name;
};

/** Element struct used by UObjectToolsetTestContainerObject::OuterArray. */
USTRUCT(BlueprintType)
struct FObjectToolsetTestOuterStruct
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	TArray<int32> InnerItems;
};

/** Minimal object used by the ObjectToolset spec's scalar-property and changed-property tests. */
UCLASS(MinimalAPI, Blueprintable)
class UObjectToolsetTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	float ANumber = 0.f;

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	FString AString;

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	int32 Count = 0;

	UPROPERTY()
	int32 BareField = 0;
};

/** Object with array and nested-struct properties, used by the ObjectToolset spec's listing tests. */
UCLASS(MinimalAPI)
class UObjectToolsetTestContainerObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	TArray<int32> IntArray;

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	FObjectToolsetTestStruct StructProp;

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	TArray<FObjectToolsetTestOuterStruct> OuterArray;
};

/** Object with arrays that records the change type and element index of each change, used by the element tool tests. */
UCLASS(MinimalAPI)
class UObjectToolsetTestElementsObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	TArray<int32> IntArray;

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	TArray<FObjectToolsetTestOuterStruct> OuterArray;

	UPROPERTY(EditAnywhere, EditFixedSize, Category = "ObjectToolsetTest")
	TArray<int32> FixedSizeArray;

	UPROPERTY(VisibleAnywhere, Category = "ObjectToolsetTest")
	TArray<int32> ReadOnlyArray;

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	TSet<int32> IntSet;

	UPROPERTY(BlueprintReadWrite, Category = "ObjectToolsetTest")
	TMap<FString, int32> IntMap;

	/** Change type and element index of every change, as "ArrayAdd 2", in order. */
	TArray<FString> RecordedChanges;

	/** Empties IntArray each time the object is notified of a change, as an owner that rebuilds its list does. */
	bool bEmptiesIntArrayWhenNotified = false;

	/** Empties IntArray each time the object is notified that a change is about to be made. */
	bool bEmptiesIntArrayBeforeChange = false;

	/** Removes the first element of IntArray each time the object is notified that a change is about to be made. */
	bool bRemovesFirstIntArrayElementBeforeChange = false;

	/** Writes 100 to the element of IntArray each ArrayAdd names, as an owner that fills in a new element does. */
	bool bFillsAddedIntArrayElementWhenNotified = false;

	/** Moves the elements of OuterArray to new memory each time the object is notified of a change. */
	bool bMovesOuterArrayWhenNotified = false;

	/** Empties OuterArray each time the object is notified of a change. */
	bool bEmptiesOuterArrayWhenNotified = false;

#if WITH_EDITOR
	virtual void PreEditChange(FProperty* PropertyAboutToChange) override
	{
		Super::PreEditChange(PropertyAboutToChange);
		if (bEmptiesIntArrayBeforeChange)
		{
			IntArray.Reset();
		}
		if (bRemovesFirstIntArrayElementBeforeChange && !IntArray.IsEmpty())
		{
			IntArray.RemoveAt(0);
		}
	}

	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override
	{
		Super::PostEditChangeChainProperty(PropertyChangedEvent);
		const TCHAR* ChangeName = PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd ? TEXT("ArrayAdd") :
			PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayRemove ? TEXT("ArrayRemove") :
			PropertyChangedEvent.ChangeType == EPropertyChangeType::ValueSet ? TEXT("ValueSet") :
			TEXT("Other");
		const int32 Index = PropertyChangedEvent.Property ? PropertyChangedEvent.GetArrayIndex(PropertyChangedEvent.Property) : INDEX_NONE;
		RecordedChanges.Add(FString::Printf(TEXT("%s %d"), ChangeName, Index));
		if (bEmptiesIntArrayWhenNotified)
		{
			IntArray.Reset();
		}
		if (bFillsAddedIntArrayElementWhenNotified && PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd && IntArray.IsValidIndex(Index))
		{
			IntArray[Index] = 100;
		}
		if (bMovesOuterArrayWhenNotified)
		{
			TArray<FObjectToolsetTestOuterStruct> Copy = OuterArray;
			OuterArray = MoveTemp(Copy);
		}
		if (bEmptiesOuterArrayWhenNotified)
		{
			OuterArray.Reset();
		}
	}
#endif
};
