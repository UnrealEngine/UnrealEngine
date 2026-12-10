// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Interface.h"
#include "UObject/Object.h"

#include "ScriptPackageTestTypes.generated.h"

// Types of RenderAssets that keep the /Script/Engine path, as types moved out of Engine do with the UHT ScriptPackage
// specifier. Tests/ScriptPackageTests.cpp checks them without Engine; the Engine loading tests and the Kismet editor
// tests check them with it. Test builds only, so no shipping program has them.
#if WITH_TESTS

// Blueprint and Python types, so the editor tests can use them as Blueprint variables and from Python
UENUM(BlueprintType, ScriptPackage=Engine)
enum class EScriptPackageTestEnum : uint8
{
	First,
	Second,
};

USTRUCT(BlueprintType, ScriptPackage=Engine)
struct FScriptPackageTestStruct
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	int32 Value = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	EScriptPackageTestEnum Enum = EScriptPackageTestEnum::First;
};

UINTERFACE(ScriptPackage=Engine)
class UScriptPackageTestInterface : public UInterface
{
	GENERATED_BODY()
};

class IScriptPackageTestInterface
{
	GENERATED_BODY()
};

UCLASS(Blueprintable, BlueprintType, ScriptPackage=Engine)
class UScriptPackageTestObject : public UObject, public IScriptPackageTestInterface
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	FScriptPackageTestStruct Struct;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	TObjectPtr<UScriptPackageTestObject> Other;

	UFUNCTION(BlueprintCallable, Category = "Test")
	int32 Twice(int32 InValue) const
	{
		return InValue * 2;
	}
};

#endif // WITH_TESTS
