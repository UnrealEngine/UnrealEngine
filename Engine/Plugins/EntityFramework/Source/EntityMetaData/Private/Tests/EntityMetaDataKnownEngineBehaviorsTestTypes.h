// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"

#include "EntityMetaDataKnownEngineBehaviorsTestTypes.generated.h"

/*
 * Types for the KEB_RenamedOrRetypedPropertyConvertedOnLoad canary (EntityMetaDataEngineBehaviorProbesTest.cpp): a struct saved with one schema and
 * loaded with another. Fields of the same name stand for one property whose type changed between the save and the load, the
 * way a property of a component class changes between the version that saved a package and the version that loads it.
 */

/** The enum as it was when the value was saved. */
UENUM()
enum class EEntityMetaDataKEBRetypedPropertySavedEnum : uint8
{
	Kept,
	Removed,
};

/**
 * The enum as it is when the value is loaded: the value "Removed" is gone. "Other" exists only so that a field's default can differ from
 * the value saved in it ("Kept"), which tells a value loading keeps from one it drops.
 */
UENUM()
enum class EEntityMetaDataKEBRetypedPropertyCurrentEnum : uint8
{
	Kept,
	Other,
};

/** The schema the values are saved with. The test sets every field to a value other than its default, so every field is written. */
USTRUCT()
struct FEntityMetaDataKEBRetypedPropertySaved
{
	GENERATED_BODY()

	/** Same name and type on both sides: loads as saved. */
	UPROPERTY()
	int32 Unchanged = 0;

	/** Renamed to RenamedNew on the loading side, with no redirect. */
	UPROPERTY()
	int32 RenamedOld = 0;

	UPROPERTY()
	int8 Widened = 0;

	UPROPERTY()
	int64 Narrowed = 0;

	UPROPERTY()
	bool BoolToInt = false;

	UPROPERTY()
	int32 IntToBool = 0;

	/** A byte property with no enum. */
	UPROPERTY()
	uint8 ByteToInt = 0;

	UPROPERTY()
	float FloatToInt = 0.f;

	UPROPERTY()
	FName NameToString;

	UPROPERTY()
	FColor ColorToLinearColor = FColor(0, 0, 0, 0);

	UPROPERTY()
	EEntityMetaDataKEBRetypedPropertySavedEnum EnumValueKept = EEntityMetaDataKEBRetypedPropertySavedEnum::Removed;

	UPROPERTY()
	EEntityMetaDataKEBRetypedPropertySavedEnum EnumValueRemoved = EEntityMetaDataKEBRetypedPropertySavedEnum::Kept;
};

/** The schema the values are loaded with. Defaults are sentinels, so a value loading leaves alone is recognizable. */
USTRUCT()
struct FEntityMetaDataKEBRetypedPropertyCurrent
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Unchanged = 77;

	UPROPERTY()
	int32 RenamedNew = 77;

	UPROPERTY()
	int64 Widened = 77;

	UPROPERTY()
	int8 Narrowed = 77;

	UPROPERTY()
	int32 BoolToInt = 77;

	UPROPERTY()
	bool IntToBool = false;

	UPROPERTY()
	int32 ByteToInt = 77;

	UPROPERTY()
	int32 FloatToInt = 77;

	UPROPERTY()
	FString NameToString = TEXT("Default");

	UPROPERTY()
	FLinearColor ColorToLinearColor = FLinearColor(0.25f, 0.25f, 0.25f, 0.25f);

	UPROPERTY()
	EEntityMetaDataKEBRetypedPropertyCurrentEnum EnumValueKept = EEntityMetaDataKEBRetypedPropertyCurrentEnum::Other;

	UPROPERTY()
	EEntityMetaDataKEBRetypedPropertyCurrentEnum EnumValueRemoved = EEntityMetaDataKEBRetypedPropertyCurrentEnum::Kept;
};
