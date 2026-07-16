// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "MTFTestContext.h"
#include "TestItemDetails.generated.h"

USTRUCT(BlueprintType)
struct FPluginDetails
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Plugin")
	FString PluginName;

	UPROPERTY(VisibleAnywhere, Category = "Plugin", meta = (ToolTip = "Identifier this plugin is mounted by - a plugin name or Verse path, as passed to -ModularTest.Run"))
	FString MountRef;

	UPROPERTY(VisibleAnywhere, Category = "Plugin")
	FString MountState;

	UPROPERTY(VisibleAnywhere, Category = "Plugin")
	TArray<FString> CompanionEntries;
};

USTRUCT(BlueprintType)
struct FSuiteDetails
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Suite")
	FString PluginName;

	UPROPERTY(VisibleAnywhere, Category = "Suite")
	FString SuiteName;
};

USTRUCT(BlueprintType)
struct FTestCaseDetails
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Test Case")
	FString PluginName;

	UPROPERTY(VisibleAnywhere, Category = "Test Case")
	FString SuiteName;

	UPROPERTY(VisibleAnywhere, Category = "Test Case")
	FString TestName;
	
	UPROPERTY(VisibleAnywhere, Category = "Test Case")
	EMTFTestContext Context = EMTFTestContext::None;

	UPROPERTY(VisibleAnywhere, Category = "Test Case", meta = (Collapsed = false))
	FString Tags;
};

UCLASS()
class UPluginDetailsObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = "Details", meta = (ShowOnlyInnerProperties))
	FPluginDetails Details;
};

UCLASS()
class USuiteDetailsObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = "Details", meta = (ShowOnlyInnerProperties))
	FSuiteDetails Details;
};

UCLASS()
class UTestCaseDetailsObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = "Details", meta = (ShowOnlyInnerProperties))
	FTestCaseDetails Details;
};