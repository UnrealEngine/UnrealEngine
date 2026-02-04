// Copyright Epic Games, Inc. All Rights Reserved. 

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "ToolsetImage.h"

#include "ToolsetLibrary.generated.h"

UCLASS(BlueprintType)
class TOOLSETREGISTRY_API UToolsetLibraryTemp : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:

	// TEMP JSON UTILS
	// These functions are used by get/set/list properties but we should either move them to JsonUtilities
	// or promote them to a core part of ToolsetRegistry (if we want to have them use custom JSON exporters).

	/// Returns a JSON Schema formatted string that describes the Blueprint visible properties in the class.
	UFUNCTION(BlueprintCallable, Category = "Toolset Library Temp")
	static FString ListClassProperties(UClass* Class);

	/// Returns a JSON formatted string that contains the values of the requested properties.
	UFUNCTION(BlueprintCallable, Category = "Toolset Library Temp")
	static FString GetObjectProperties(const UObject* Object, const TArray<FName>& PropertyNames);

	/// Sets UObject properties to the values contained in the Json formatted string.
	UFUNCTION(BlueprintCallable, Category = "Toolset Library Temp")
	static bool SetObjectProperties(UObject* Object, const FString& PropertiesJson);

	// TEMP SCREENSHOT UTILS
	// These functions are workarounds for the lack of async tool call support. Once we have that,
	// we should remove these functions and implement a tool that directly takes a screenshot and
	// returns a ToolsetImage.

	// Converts the file name of a screenshot into a full path based on UEs default logic.
	UFUNCTION(BlueprintCallable, Category = "Toolset Library Temp")
	static FString ScreenshotPath(const FString& Filename);

	// Converts a screenshot image on disk to a ToolsetImage.
	UFUNCTION(BlueprintCallable, Category = "Toolset Library Temp")
	static FToolsetImage ScreenshotToImage(const FString& FullPath);
};
