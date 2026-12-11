// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "UhtEditorClassTestTypes.generated.h"

#if WITH_EDITOR
// A class declared inside WITH_EDITOR, the only type of its header. FoundationTests has no editor, and neither its parent
// nor its property types are declared in any module of the target, so UHT has to leave the class out.
UCLASS()
class UUhtEditorClassLeftOutTestObject : public UUhtTestBaseOutsideTheTarget
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Value = 0;

	UPROPERTY()
	FUhtTestStructOutsideTheTarget Struct;
};
#endif // WITH_EDITOR
