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

	/** Get the Cinematic Production matching the input ProductionID (if it exists) */
	UFUNCTION(BlueprintPure, Category = "Shot Management", meta=(ReturnDisplayName="IsValid"))
	static bool GetProduction(FGuid ProductionID, FCinematicProduction& Production);

	/** Get the active Cinematic Production (if it exists) */
	UFUNCTION(BlueprintPure, Category = "Shot Management", meta=(ReturnDisplayName = "IsValid"))
	static bool GetActiveProduction(FCinematicProduction& Production);

	/**
	 * Sets the input Production as the current Active Production 
	 * If no input is provided, the Active Production will be set to None
	 */
	UFUNCTION(BlueprintCallable, Category = "Shot Management")
	static void SetActiveProduction(FCinematicProduction Production = FCinematicProduction());

	/** Sets the Production matching the input ProductionID as the current Active Production */
	UFUNCTION(BlueprintCallable, Category = "Shot Management")
	static void SetActiveProductionByID(FGuid ProductionID);

	/** Sets the active Cinematic Production to None */
	UFUNCTION(BlueprintCallable, Category = "Shot Management")
	static void ClearActiveProduction();

	/** Returns true if input ProductionID matches the ID of the current Active Production */
	UFUNCTION(BlueprintPure, Category = "Shot Management")
	static bool IsActiveProduction(FGuid ProductionID);

	/** Add the input Cinematic Production to the Production Settings' list of productions */
	UFUNCTION(BlueprintCallable, Category = "Shot Management")
	static void AddProduction(FCinematicProduction Production);

	/** Removes the Cinematic Production matching the input ProductionID from the Prodctuion Settings' list of productions */
	UFUNCTION(BlueprintCallable, Category = "Shot Management")
	static void DeleteProduction(FGuid ProductionID);

	/** Renames the Cinematic Production matching the input ProductionID */
	UFUNCTION(BlueprintCallable, Category = "Shot Management")
	static void RenameProduction(FGuid ProductionID, FString NewName);
};
