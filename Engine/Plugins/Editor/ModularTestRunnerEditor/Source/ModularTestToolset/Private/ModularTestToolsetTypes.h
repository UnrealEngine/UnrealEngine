// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"
#include "ModularTestToolsetTypes.generated.h"

/**
 * Information about a single test-enabled plugin (one entry per .uplugin with a TestConfig block).
 */
USTRUCT(BlueprintType)
struct FModularTestFrameworkPluginInfo
{
	GENERATED_BODY()

	/** The plugin whose .uplugin declared TestConfig. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTestFramework")
	FString OwningPluginName;

	/** The companion plugins that hosts the actual tests. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTestFramework")
	TArray<FString> TestCompanionNames;

	/** Absolute path to the owning plugin's root directory. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTestFramework")
	FString OwningPluginBaseDir;
};

/**
 * On-disk layout for authoring tests in a companion plugin.
 */
USTRUCT(BlueprintType)
struct FModularTestFrameworkPluginLayout
{
	GENERATED_BODY()

	/** True if the companion plugin was found. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTest")
	bool bFound = false;

	/** Companion plugin name. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTest")
	FString PluginName;

	/** Plugin root directory. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTest")
	FString BaseDir;

	/** Absolute path to the .uplugin descriptor. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTest")
	FString UPluginPath;

	/** <BaseDir>/Content. May not exist on disk yet. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTest")
	FString ContentDir;

	/** Where new .py test files must be placed. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTest")
	FString PythonTestsDir;

	/** Where new verse test files must be placed. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTest")
	FString VerseTestsDir;
};

/**
 * A single overridable UFUNCTION on a Modular Test Framework base class.
 */
USTRUCT(BlueprintType)
struct FModularTestFrameworkOverridableMethod
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ModularTestFramework")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "ModularTestFramework")
	FString Description;

	UPROPERTY(BlueprintReadOnly, Category = "ModularTestFramework")
	FString ReturnType;
};

/**
 * Reflected API of a Modular Test Framework base class — its UClass and its overridable UFUNCTIONs.
 */
USTRUCT(BlueprintType)
struct FModularTestFrameworkClassApi
{
	GENERATED_BODY()

	/** The reflected UClass. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTestFramework")
	TObjectPtr<UClass> Class;

	/** UFUNCTIONs subclasses are meant to override (BlueprintNativeEvent). Inherited methods included. */
	UPROPERTY(BlueprintReadOnly, Category = "ModularTestFramework")
	TArray<FModularTestFrameworkOverridableMethod> OverridableMethods;
};