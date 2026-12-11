// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "ScriptPackageDeveloperTestTypes.generated.h"

// Types of the developer module MaterialBuild in the runtime package /Script/Engine, as Engine types moved to MaterialBuild
// are with the UHT ScriptPackage specifier. Cooked games have the package but not the types, so the class is optional and
// the struct and enum are used only by it and by MaterialBuild's own types. The Engine loading tests and the UnrealEd cook-save tests check them. Test builds
// only.
#if WITH_TESTS

UENUM(ScriptPackage=Engine)
enum class EScriptPackageDeveloperTestEnum : uint8
{
	First,
	Second,
};

USTRUCT(ScriptPackage=Engine)
struct FScriptPackageDeveloperTestStruct
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	UPROPERTY()
	EScriptPackageDeveloperTestEnum Enum = EScriptPackageDeveloperTestEnum::First;
};

UCLASS(Optional, ScriptPackage=Engine)
class UScriptPackageDeveloperTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FScriptPackageDeveloperTestStruct Struct;

	UPROPERTY()
	TObjectPtr<UScriptPackageDeveloperTestObject> Other;
};

// In MaterialBuild's own package and not optional: a developer module is never in a cooked game, so its types may use the
// shared types anywhere
UCLASS()
class UScriptPackageDeveloperTestUser : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FScriptPackageDeveloperTestStruct Struct;

	UPROPERTY()
	TObjectPtr<UScriptPackageDeveloperTestObject> Object;
};

#endif // WITH_TESTS
