// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "ProductionSettings.h"

#include "ProductionFunctionLibrary.generated.h"

/**
 * Library of Blueprint/Python accessible functions to interface with the Cinematic Production Settings
 */
UCLASS()
class UProductionFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	/** Returns an array of all available Cinematic Productions */
	UFUNCTION(BlueprintPure, Category = "Shot Management")
	static const TArray<FCinematicProduction> GetAllProductions();

	/** 
	 * Sets the input Production as the current Active Production 
	 * If no input is provided, the Active Production will be set to None
	 */
	UFUNCTION(BlueprintCallable, Category = "Shot Management")
	static void SetActiveProduction(FCinematicProduction Production = FCinematicProduction());
};
