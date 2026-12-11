// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorOnlyModuleClasses.h"
#include "TestHarness.h"
#include "UhtEditorClassTestTypes.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

TEST_CASE("UHT EditorClassLeftOutWithoutEditor", "[CoreUObject][UHT]")
{
#if !WITH_EDITOR
	// The header of the class compiles without the generated code of the class, and the class isn't registered
	CHECK(FindObject<UClass>(nullptr, TEXT("/Script/FoundationTests.UhtEditorClassLeftOutTestObject")) == nullptr);
#endif
}

TEST_CASE("UHT ModuleWithOnlyEditorClassesBuildsWithoutEditor", "[CoreUObject][UHT]")
{
#if !WITH_EDITOR
	// FoundationTestsEditorOnly links although UHT leaves out every class it declares, and the class isn't registered
	CHECK(FindObject<UClass>(nullptr, TEXT("/Script/FoundationTestsEditorOnly.EditorOnlyModuleTestObject")) == nullptr);
#endif
}
