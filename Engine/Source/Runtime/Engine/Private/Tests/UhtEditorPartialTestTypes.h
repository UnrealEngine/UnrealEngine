// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#if WITH_TESTS && WITH_EDITOR
#include "Tests/UhtEditorClassTestBase.h"
#include "Tests/UhtEditorPartialTestOwner.h"
#endif

#include "UhtEditorPartialTestTypes.generated.h"

#if WITH_TESTS
#if WITH_EDITOR
// An Engine partial declared inside WITH_EDITOR whose owner class and property types are in MaterialBuild, which only
// editor targets give Engine. Game targets don't have the partial, and UHT leaves it out of them. Test builds only.
UPARTIAL(UUhtEditorPartialTestOwner)
struct FUhtEditorPartialTestData
{
	GENERATED_BODY()

	UPROPERTY()
	int32 PartialValue = 0;

	UPROPERTY()
	FUhtEditorClassTestStruct Struct;

	UPROPERTY()
	TObjectPtr<UUhtEditorPartialTestOwner> Other;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	int32 EditorOnlyValue = 0;
#endif
};
#endif // WITH_EDITOR
#endif // WITH_TESTS
