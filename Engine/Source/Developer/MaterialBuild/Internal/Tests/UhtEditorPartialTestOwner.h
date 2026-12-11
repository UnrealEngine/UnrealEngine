// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "UhtEditorPartialTestOwner.generated.h"

// The owner class of an Engine partial declared inside WITH_EDITOR, while game targets have no MaterialBuild.
// Engine/Private/Tests/UhtEditorPartialTests.cpp checks them. Test builds only.
#if WITH_TESTS

UCLASS(MinimalAPI, Partial)
class UUhtEditorPartialTestOwner : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 OwnerValue = 0;
};

#endif // WITH_TESTS
