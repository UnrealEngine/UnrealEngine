// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "UObject/Object.h"
#include "UObject/UnrealType.h"
#include "ConfigSettingsToolsetTestObjects.generated.h"

USTRUCT()
struct FConfigSettingsToolsetTestStruct
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 First = 0;

	UPROPERTY(EditAnywhere, Category = "Test")
	int32 Second = 0;
};

/** Shown inline two levels down by UConfigSettingsToolsetTestDefaultSettings, as a Mass processor is shown within a Mass module's settings. */
UCLASS(config=ConfigSettingsToolsetTestDefault, defaultconfig)
class UConfigSettingsToolsetTestNestedSettings : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(config, EditAnywhere, Category = "Test")
	int32 NestedValue = 0;
};

/** Not saved to config; shown inline by UConfigSettingsToolsetTestDefaultSettings. */
UCLASS()
class UConfigSettingsToolsetTestNoConfigSettings : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category = "Test")
	int32 Value = 0;
};

/** Shown inline by UConfigSettingsToolsetTestDefaultSettings, as each Mass module's settings are shown by the Mass settings. */
UCLASS(config=ConfigSettingsToolsetTestDefault, defaultconfig)
class UConfigSettingsToolsetTestInlineSettings : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(config, EditAnywhere, Category = "Test")
	int32 Value = 0;

	UPROPERTY(config, EditAnywhere, Category = "Test")
	TArray<int32> Values;

	UPROPERTY(VisibleAnywhere, Category = "Test", Instanced, EditFixedSize)
	TArray<TObjectPtr<UConfigSettingsToolsetTestNestedSettings>> Nested;

	/** "<member>/<changed property>" for each chain notification, as an owner's derived state would see it. */
	TArray<FString> NotifiedChains;

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override
	{
		Super::PostEditChangeChainProperty(PropertyChangedEvent);
		const auto* MemberNode = PropertyChangedEvent.PropertyChain.GetActiveMemberNode();
		NotifiedChains.Add(FString::Printf(TEXT("%s/%s"), MemberNode ? *MemberNode->GetValue()->GetName() : TEXT("None"),
			PropertyChangedEvent.Property ? *PropertyChangedEvent.Property->GetName() : TEXT("None")));
	}
#endif
};

/** A struct whose instanced member is not editable, so the details panel does not show that object. */
USTRUCT()
struct FConfigSettingsToolsetTestHolder
{
	GENERATED_BODY()

	UPROPERTY(Instanced)
	TObjectPtr<UConfigSettingsToolsetTestNestedSettings> Hidden;
};

/**
 * Settings object saved to a default config file, for the save paths only DefaultConfig objects take. The tests write
 * the project's Config/DefaultConfigSettingsToolsetTestDefault.ini, which no other file uses, and delete it afterwards.
 */
UCLASS(config=ConfigSettingsToolsetTestDefault, defaultconfig)
class UConfigSettingsToolsetTestDefaultSettings : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(config, EditAnywhere, Category = "Test")
	int32 FixedArray[3] = { 0, 0, 0 };

	UPROPERTY(VisibleAnywhere, Category = "Test", NoClear, EditFixedSize, meta = (EditInline))
	TMap<FName, TObjectPtr<UConfigSettingsToolsetTestInlineSettings>> InlineSettings;

	UPROPERTY(VisibleAnywhere, Category = "Test", meta = (EditInline))
	TObjectPtr<UConfigSettingsToolsetTestNoConfigSettings> NoConfigSettings;

	/** A plain reference, not shown inline. */
	UPROPERTY(VisibleAnywhere, Category = "Test")
	TObjectPtr<UConfigSettingsToolsetTestInlineSettings> Referenced;

	UPROPERTY(EditAnywhere, Category = "Test")
	FConfigSettingsToolsetTestHolder Holder;

	/** Shown inline but saved to a non-default config file, which the Settings editor does not save for an inline object. */
	UPROPERTY(VisibleAnywhere, Category = "Test", meta = (EditInline))
	TObjectPtr<UObject> UserConfigSettings;

	/** "<member>/<changed property>" for each chain notification, as an owner's derived state would see it. */
	TArray<FString> NotifiedChains;

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override
	{
		Super::PostEditChangeChainProperty(PropertyChangedEvent);
		const auto* MemberNode = PropertyChangedEvent.PropertyChain.GetActiveMemberNode();
		NotifiedChains.Add(FString::Printf(TEXT("%s/%s"), MemberNode ? *MemberNode->GetValue()->GetName() : TEXT("None"),
			PropertyChangedEvent.Property ? *PropertyChangedEvent.Property->GetName() : TEXT("None")));
	}
#endif
};

/** A derived settings class, for a permission list entry on it that hides a property it inherits. */
UCLASS(config=ConfigSettingsToolsetTestDefault, defaultconfig)
class UConfigSettingsToolsetTestDerivedSettings : public UConfigSettingsToolsetTestDefaultSettings
{
	GENERATED_BODY()
};

/**
 * Settings object used exclusively by ConfigSettingsToolsetTest.
 * Uses config=ConfigSettingsToolsetTest (NOT DefaultConfig) so SaveConfig()
 * writes to Saved/Config/ — a directory that is writable on all machines
 * including Horde build agents.
 */
UCLASS(config=ConfigSettingsToolsetTest)
class UConfigSettingsToolsetTestSettings : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(config, EditAnywhere, Category = "Test")
	bool bTestBoolProperty = false;

	UPROPERTY(config, EditAnywhere, Category = "Test")
	FConfigSettingsToolsetTestStruct TestStruct;

	/** TestStruct.First as of each change notification for TestStruct, standing in for runtime state a setting drives. */
	TArray<int32> NotifiedTestStructFirst;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override
	{
		Super::PostEditChangeProperty(PropertyChangedEvent);
		if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UConfigSettingsToolsetTestSettings, TestStruct))
		{
			NotifiedTestStructFirst.Add(TestStruct.First);
		}
	}
#endif
};
