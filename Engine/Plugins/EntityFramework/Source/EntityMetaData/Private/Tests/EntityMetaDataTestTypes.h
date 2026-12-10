// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Misc/Optional.h"
#include "Templates/SubclassOf.h"
#include "UObject/Interface.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ScriptInterface.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "EntityMetaDataTestTypes.generated.h"

/** Metadata structs for the EntityMetaData tests: one member per way a metadata struct can reference an object. */

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UEntityMetaDataTestInterface : public UInterface
{
	GENERATED_BODY()
};

class IEntityMetaDataTestInterface
{
	GENERATED_BODY()
};

UCLASS()
class UEntityMetaDataTestObject : public UObject, public IEntityMetaDataTestInterface
{
	GENERATED_BODY()
};

USTRUCT()
struct FEntityMetaDataTestInner
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> Hard;

	UPROPERTY()
	TWeakObjectPtr<UObject> Weak;
};

/** Hard and weak references through reflected properties only. */
USTRUCT()
struct FEntityMetaDataTestReferences
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Payload = 0;

	UPROPERTY()
	TObjectPtr<UObject> Hard;

	UPROPERTY()
	TWeakObjectPtr<UObject> Weak;

	UPROPERTY()
	TScriptInterface<IEntityMetaDataTestInterface> Interface;

	UPROPERTY()
	TSubclassOf<UObject> Class;

	UPROPERTY()
	TObjectPtr<UObject> StaticArray[2];

	UPROPERTY()
	TArray<TObjectPtr<UObject>> Array;

	UPROPERTY()
	TSet<TObjectPtr<UObject>> Set;

	UPROPERTY()
	TMap<TObjectPtr<UObject>, TObjectPtr<UObject>> Map;

	UPROPERTY()
	TOptional<TObjectPtr<UObject>> Optional;

	UPROPERTY()
	FEntityMetaDataTestInner Nested;

	UPROPERTY()
	TArray<FEntityMetaDataTestInner> NestedArray;

	/** A path, never resolved: not a reference. */
	UPROPERTY()
	FSoftObjectPath SoftPath;

	/** Not serialized: not a reference. */
	UPROPERTY(SkipSerialization)
	TObjectPtr<UObject> Skipped;
};

USTRUCT()
struct FEntityMetaDataTestSoftReferences
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftObjectPtr<UObject> Soft;

	UPROPERTY()
	TSoftClassPtr<UObject> SoftClass;

	UPROPERTY()
	TObjectPtr<UObject> Hard;
};
