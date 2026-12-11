// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

#include "UhtEditorPartialTestTypes.generated.h"

#if WITH_EDITOR
// A partial declared inside WITH_EDITOR, the only type of its header. FoundationTests has no editor, and neither its owner
// class nor its property types are declared in any module of the target, so UHT has to leave the partial out. Partials
// aren't objects that can be looked up at runtime: the check is that UHT and the build of FoundationTests succeed.
UPARTIAL(UUhtTestOwnerOutsideTheTarget)
struct FUhtEditorPartialLeftOutTestData
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	UPROPERTY()
	FUhtTestStructOutsideTheTarget Struct;
};
#endif // WITH_EDITOR
