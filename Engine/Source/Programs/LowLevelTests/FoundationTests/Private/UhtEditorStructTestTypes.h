// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "UhtEditorStructTestTypes.generated.h"

#if WITH_EDITOR
// A struct declared inside WITH_EDITOR. FoundationTests has no editor, and its property type is declared in no module of
// the target, so UHT has to leave the struct out.
USTRUCT()
struct FUhtEditorStructLeftOutTest
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	UPROPERTY()
	FUhtTestStructOutsideTheTarget Struct;
};

// An enum declared inside WITH_EDITOR, which UHT has to leave out of a target without the editor
UENUM()
enum class EUhtEditorEnumLeftOutTest : uint8
{
	First,
	Second,
};

// A struct inside WITH_EDITOR may derive from another struct declared there
USTRUCT()
struct FUhtEditorStructLeftOutDerivedTest : public FUhtEditorStructLeftOutTest
{
	GENERATED_BODY()

	UPROPERTY()
	EUhtEditorEnumLeftOutTest Enum = EUhtEditorEnumLeftOutTest::Second;
};
#endif // WITH_EDITOR

#if WITH_EDITOR && (WITH_TESTS || WITH_ENGINE)
// WITH_EDITOR && (WITH_TESTS || WITH_ENGINE) still needs the editor, so UHT has to leave this enum out
UENUM()
enum class EUhtEditorAndOrEnumLeftOutTest : uint8
{
	First,
};
#endif // WITH_EDITOR && (WITH_TESTS || WITH_ENGINE)

// A struct outside WITH_EDITOR next to them is still registered
USTRUCT()
struct FUhtStructBesideEditorTypesTest
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

#if WITH_EDITOR || WITH_TESTS
// WITH_EDITOR || WITH_TESTS is true in FoundationTests without the editor, so UHT has to keep this struct and enum.
// UHT treats properties in the block as wrapped by WITH_EDITOR, so the struct has none.
USTRUCT()
struct FUhtEditorOrTestsStructTest
{
	GENERATED_BODY()
};

UENUM()
enum class EUhtEditorOrTestsEnumTest : uint8
{
	First,
	Second,
};
#endif // WITH_EDITOR || WITH_TESTS
