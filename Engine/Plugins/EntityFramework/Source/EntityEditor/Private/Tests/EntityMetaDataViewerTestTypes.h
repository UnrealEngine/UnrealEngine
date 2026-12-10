// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "EntityMetaDataViewerTestTypes.generated.h"

/**
 * A metadata struct for the viewer tests (EntityMetaDataViewerTest.cpp): a value that changes between two versions of a package, and a hard
 * object reference, which the store follows through object replacements and releases when the object is collected.
 *
 * Why a struct of the tests: no metadata struct the engine writes holds a hard object reference.
 */
USTRUCT()
struct FEntityMetaDataViewerTestValue
{
	GENERATED_BODY()

	/** A value the tests change between two versions of a package. */
	UPROPERTY()
	FTransform LocalTransform;

	/** A hard object reference, for the tests of object replacement, unresolved references and collected objects. */
	UPROPERTY()
	TObjectPtr<UObject> Origin;
};

/** An entry of FEntityMetaDataViewerTestFlatValues' arrays: a title and a value. */
USTRUCT()
struct FEntityMetaDataViewerTestFlatEntry
{
	GENERATED_BODY()

	UPROPERTY()
	FName Title;

	UPROPERTY()
	FString Value;
};

/** A struct inside a struct inside FEntityMetaDataViewerTestFlatValues, for the grid's listing at any depth. */
USTRUCT()
struct FEntityMetaDataViewerTestFlatNested
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Transform;
};

/**
 * A metadata struct for the viewer grid's listing of struct fields (EntityMetaDataViewerTest.cpp): an array of structs labeled by a title
 * property, one labeled by index, a map keyed by names, and a struct listed field by field two levels down.
 *
 * Why a struct of the tests: no metadata struct the engine writes has all of these.
 */
USTRUCT()
struct FEntityMetaDataViewerTestFlatValues
{
	GENERATED_BODY()

	UPROPERTY(meta = (TitleProperty = "Title"))
	TArray<FEntityMetaDataViewerTestFlatEntry> Titled;

	UPROPERTY()
	TArray<FEntityMetaDataViewerTestFlatEntry> Untitled;

	UPROPERTY()
	TMap<FName, double> Scalars;

	UPROPERTY()
	FEntityMetaDataViewerTestFlatNested Nested;
};
