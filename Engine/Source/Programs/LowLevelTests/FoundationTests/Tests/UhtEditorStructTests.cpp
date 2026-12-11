// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"
#include "UhtEditorStructTestTypes.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

TEST_CASE("UHT EditorStructsAndEnumsLeftOutWithoutEditor", "[CoreUObject][UHT]")
{
#if !WITH_EDITOR
	// The header compiles without the generated code of the struct and enum, and neither is registered
	CHECK(FindObject<UScriptStruct>(nullptr, TEXT("/Script/FoundationTests.UhtEditorStructLeftOutTest")) == nullptr);
	CHECK(FindObject<UScriptStruct>(nullptr, TEXT("/Script/FoundationTests.UhtEditorStructLeftOutDerivedTest")) == nullptr);
	CHECK(FindObject<UEnum>(nullptr, TEXT("/Script/FoundationTests.EUhtEditorEnumLeftOutTest")) == nullptr);
	CHECK(FindObject<UEnum>(nullptr, TEXT("/Script/FoundationTests.EUhtEditorAndOrEnumLeftOutTest")) == nullptr);
#endif

	// A struct of the same header outside WITH_EDITOR is registered
	CHECK(FindObject<UScriptStruct>(nullptr, TEXT("/Script/FoundationTests.UhtStructBesideEditorTypesTest")) == FUhtStructBesideEditorTypesTest::StaticStruct());

	// A struct and enum inside WITH_EDITOR || WITH_TESTS are registered, since that condition holds without the editor too
	CHECK(FindObject<UScriptStruct>(nullptr, TEXT("/Script/FoundationTests.UhtEditorOrTestsStructTest")) == FUhtEditorOrTestsStructTest::StaticStruct());
	CHECK(FindObject<UEnum>(nullptr, TEXT("/Script/FoundationTests.EUhtEditorOrTestsEnumTest")) == StaticEnum<EUhtEditorOrTestsEnumTest>());
}
