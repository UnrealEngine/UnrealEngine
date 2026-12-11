// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#if WITH_TESTS && WITH_EDITOR
#include "Tests/UhtEditorClassTestBase.h"
#endif

#include "UhtEditorStructTestTypes.generated.h"

#if WITH_TESTS
#if WITH_EDITOR
/**
 * An Engine struct declared inside WITH_EDITOR whose property type is in MaterialBuild, which only editor targets give
 * Engine. Game targets don't have the struct, and UHT leaves it out of them. Test builds only.
 */
USTRUCT()
struct FUhtEditorStructTestStruct
{
	GENERATED_BODY()

	UPROPERTY()
	FUhtEditorClassTestStruct Inner;

	UPROPERTY()
	int32 Value = 0;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	int32 EditorOnlyValue = 0;
#endif
};

/** An Engine enum declared inside WITH_EDITOR, which UHT leaves out of game targets */
UENUM()
enum class EUhtEditorEnumTest : uint8
{
	First,
	Second,
};

/** A struct inside WITH_EDITOR may derive from another struct declared there */
USTRUCT()
struct FUhtEditorStructTestDerived : public FUhtEditorStructTestStruct
{
	GENERATED_BODY()

	UPROPERTY()
	EUhtEditorEnumTest Enum = EUhtEditorEnumTest::Second;
};

/** A class inside WITH_EDITOR may use the struct and enum */
UCLASS()
class UUhtEditorStructTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FUhtEditorStructTestDerived Struct;

	UPROPERTY()
	TArray<EUhtEditorEnumTest> Enums;
};
#endif // WITH_EDITOR
#endif // WITH_TESTS
