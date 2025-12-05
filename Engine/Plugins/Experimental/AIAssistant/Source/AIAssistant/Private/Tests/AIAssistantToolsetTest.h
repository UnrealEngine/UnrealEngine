// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "AIAssistantToolset.h"

#include "AIAssistantToolsetTest.generated.h"

/** Fake Toolset that does nothing. */
UCLASS(Blueprintable)
class UFakeToolset : public  UAIAssistantToolset
{
	GENERATED_BODY()

public:

	/** Simple tool that does nothing. */
	UFUNCTION(BlueprintCallable, Category=Fake)
	FString SimpleTool(const FString& InString)
	{
		return InString;
	}
};

/** Fake Toolset that does nothing except update version and description. */
UCLASS(Blueprintable)
class UFakeToolset2 : public  UAIAssistantToolset
{
	GENERATED_BODY()

public:

	static inline FString MY_VERSION = FString("1.999.the_best");
	static inline FString MY_DESCRIPTION = FString("Do nothing number two");

	/** Simple tool that does nothing. */
	UFUNCTION(BlueprintCallable, Category=Fake)
	FString SimpleTool(const FString& InString)
	{
		return InString;
	}

	// Override the ToolsetVersion, ToolsetDescription properties.
	virtual void PostInitProperties() override
	{
		ToolsetVersion = MY_VERSION;
		ToolsetDescription = MY_DESCRIPTION;
		Super::PostInitProperties();
	}

};
