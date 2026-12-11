// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "EditorOnlyModuleClasses.generated.h"

#if WITH_EDITOR
// The only reflected type in its module. Without the editor UHT leaves it out, so the module's generated init file
// registers nothing but still has to exist for UBT to compile.
UCLASS()
class UEditorOnlyModuleTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Value = 0;
};
#endif // WITH_EDITOR
