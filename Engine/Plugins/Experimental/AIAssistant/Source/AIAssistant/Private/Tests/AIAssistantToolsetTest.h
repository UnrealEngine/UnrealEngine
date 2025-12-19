// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AIAssistantToolset.h"

#include "AIAssistantToolsetTest.generated.h"

/** Fake Toolset that does nothing. */
UCLASS(Blueprintable)
class UFakeToolset : public UAIAssistantToolset
{
	GENERATED_BODY()

public:

	/** Simple tool that does nothing. */
	UFUNCTION(BlueprintCallable, Category=Fake)
	FString SimpleTool(const FString& InString)
	{
		return InString;
	}

	/** UFunction for internal use, should not be marked as tool. */
	UFUNCTION(meta=(BlueprintInternalUseOnly=true))
	void SimpleInternalMethod() { }

	TSharedPtr<FJsonObject> GetExpectedSchema();

};

/** Fake Toolset that does nothing except update version. */
UCLASS(Blueprintable)
class UFakeToolsetUpdatesVersion : public UAIAssistantToolset
{
	GENERATED_BODY()

public:

	static inline FString MY_VERSION = FString("1.999.the_best");

	/** Simple tool that does nothing. */
	UFUNCTION(BlueprintCallable, Category=Fake)
	FString SimpleTool(const FString& InString)
	{
		return InString;
	}

	// Override the ToolsetVersion property.
	virtual void PostInitProperties() override
	{
		ToolsetVersion = MY_VERSION;
		Super::PostInitProperties();
	}

};

/** Fake Toolset that has method with default parameters. */
UCLASS(Blueprintable)
class UFakeToolsetWithDefaultParams : public UAIAssistantToolset
{
	GENERATED_BODY()

public:

	/** Method with some params with default values. */
	UFUNCTION(BlueprintCallable, Category=Fake)
	FString ToolWithDefaults(const FString& InString, int InValue=42)
	{
		return FString::Printf(TEXT("%s: %d"), *InString, InValue);
	}

	TSharedPtr<FJsonObject> GetExpectedSchema();
};

/** Fake Toolset with no tools. */
UCLASS(Blueprintable)
class UFakeToolsetWithNoTools : public UAIAssistantToolset
{
	GENERATED_BODY()

public:
	TSharedPtr<FJsonObject> GetExpectedSchema();

};

/** Fake Toolset that has method with TArray parameters. */
UCLASS(Blueprintable)
class UFakeToolsetWithArrayParams : public UAIAssistantToolset
{
	GENERATED_BODY()

public:

	/** Method with some params with TArray values. */
	UFUNCTION(BlueprintCallable, Category=Fake)
	TArray<float> ToolWithArrays(const TArray<int> ArrayParamOne, TArray<FString> ArrayParamTwo)
	{
		return TArray<float>();
	}

	TSharedPtr<FJsonObject> GetExpectedSchema();
};

/** Fake Toolset that has method with TMap parameters. */
UCLASS(Blueprintable)
class UFakeToolsetWithMapParams : public UAIAssistantToolset
{
	GENERATED_BODY()

public:

	/** Method with some params with TMap values. */
	UFUNCTION(BlueprintCallable, Category=Fake)
	TMap<FString, float> ToolWithMaps(const TMap<FString, int> MapParamOne, TMap<FString, FString> MapParamTwo)
	{
		return TMap<FString, float>();
	}

	TSharedPtr<FJsonObject> GetExpectedSchema();
};

/** Fake Toolset that has method with TSet parameters. */
UCLASS(Blueprintable)
class UFakeToolsetWithSetParams : public UAIAssistantToolset
{
	GENERATED_BODY()

public:

	/** Method with some params with TSet values. */
	UFUNCTION(BlueprintCallable, Category=Fake)
	TSet<float> ToolWithSets(const TSet<int> SetParamOne, TSet<FString> SetParamTwo)
	{
		return TSet<float>();
	}

	TSharedPtr<FJsonObject> GetExpectedSchema();
};
