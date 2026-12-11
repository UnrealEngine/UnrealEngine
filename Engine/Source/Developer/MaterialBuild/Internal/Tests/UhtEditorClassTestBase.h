// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "UhtEditorClassTestBase.generated.h"

// Types an Engine class declared inside WITH_EDITOR derives from and uses, while game targets have no MaterialBuild.
// Engine/Private/Tests/UhtEditorClassTests.cpp checks them. Test builds only.
#if WITH_TESTS

USTRUCT()
struct FUhtEditorClassTestStruct
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

UCLASS(MinimalAPI)
class UUhtEditorClassTestBase : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 BaseValue = 0;
};

#endif // WITH_TESTS
