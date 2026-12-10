// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "EntityMetaDataStoreTestTypes.generated.h"

/**
 * A metadata struct for the store tests (EntityMetaDataTests.cpp): a value that changes between two versions of a package, and a hard
 * object reference, which the store follows through object replacements and releases when the object is collected.
 *
 * The struct belongs to the tests, because no metadata struct the engine writes holds a hard object reference.
 */
USTRUCT()
struct FEntityMetaDataStoreTestValue
{
	GENERATED_BODY()

	/** A value the tests change between two versions of a package. */
	UPROPERTY()
	FTransform LocalTransform;

	/** A hard object reference, for the tests of object replacement, unresolved references and collected objects. */
	UPROPERTY()
	TObjectPtr<UObject> Origin;
};
