// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"

#include "VerseSimulationAttribConfig.generated.h"

UCLASS(config=Engine)
class UVerseSimulationAttribConfig : public UObject
{
	GENERATED_BODY()

public:
	static bool IsAllowedEditableProperty(const FProperty* Property, bool bIsTuple, TArray<FString>& OutErrorMessages);

	AUTORTFM_ENABLE ~UVerseSimulationAttribConfig() override = default;

private:

	bool PassesTupleFilter(bool bIsTuple, TArray<FString>& OutErrorMessages) const;
	bool PassesArrayFilter(const FProperty* Property, TArray<FString>& OutErrorMessages) const;
	bool PassesPropertyFilter(const FProperty* Property, TArray<FString>& OutErrorMessages) const;
	bool PassesObjectPropertyFilter(const FProperty* Property, TArray<FString>& OutErrorMessages) const;

#if WITH_EDITOR
	UFUNCTION()
	static TArray<UClass*> GetAllowedClassesForClassPicker();
#endif // WITH_EDITOR

	UPROPERTY(config)
	TArray<FName> AllowedEditablePropertyNames = { TEXT("ArrayProperty"), TEXT("BoolProperty"), TEXT("EnumProperty"), TEXT("MapProperty"), TEXT("NumericProperty"), TEXT("ObjectProperty"), TEXT("OptionalProperty"), TEXT("StructProperty"), TEXT("VerseStringProperty"), TEXT("VRestValueProperty")};

	UPROPERTY(config)
	TArray<FName> DisallowedEditablePropertyNames;

	UPROPERTY(config)
	TArray<FSoftClassPath> DisallowedObjectPropertyClasses;

	UPROPERTY(config)
	bool bAllowTuples = false;

	UPROPERTY(config)
	bool bAllowMultidimensionalArrays = false;

	UPROPERTY(config)
	bool bFilterProperties = true;

	UPROPERTY(config)
	bool bFilterObjectProperties = true;
};
