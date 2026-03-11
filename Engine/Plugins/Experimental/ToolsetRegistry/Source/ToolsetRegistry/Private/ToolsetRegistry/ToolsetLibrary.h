// Copyright Epic Games, Inc. All Rights Reserved. 

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "ToolsetRegistry/ToolsetImage.h"

#include "ToolsetLibrary.generated.h"

/// Provides functions that are critical to Python toolset operation but which are not available
/// in and cannot be added to any other BFPL.
UCLASS(BlueprintType, MinimalAPI)
class UToolsetLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	/*
	 * Returns the Blueprint visible properties in the class as JSON Schema.
	 * @param Struct The struct to extract properties from.
	 * @return A JSON Schema formatted string that describes the properties.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static FString ListStructProperties(UStruct* Struct);

	/*
	 * Returns the values of the requested properties.
	 * @param Object The object from which to extract properties.
	 * @param PropertyNames The names of the properties to extract.
	 * @return A JSON formatted string that contains the values of the requested properties.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static FString GetObjectProperties(const UObject* Object, const TArray<FName>& PropertyNames);

	/*
	 * Sets the values of specific properties in an Object.
	 * @param Object The object to modify.
	 * @param PropertiesJson The property names and values in a JSON formatted string.
	 * @return True if all properties could be set.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static bool SetObjectProperties(UObject* Object, const FString& PropertiesJson);

	/*
	 * Returns the list of subclasses that derive from a class.
	 * Uses the Asset Registry to find native and BP subclasses.
	 * @param BaseClass The class to get subclasses from.
	 * @return The list of native and BP classes that derive from the base class.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static TArray<UClass*> GetDerivedClasses(UClass* BaseClass);

	/*
	 * Returns the list of substructs that derive from a struct.
	 * Iterates all loaded UScriptStruct objects to find matching substructs.
	 * @param BaseStruct The struct to get substructs from.
	 * @return The list of loaded structs that derive from the base struct.
	 */
	UFUNCTION(BlueprintCallable, Category = "Toolset Library")
	static TArray<UScriptStruct*> GetDerivedStructs(UScriptStruct* BaseStruct);
};

// Provides workarounds for the lack of async tool call support. Once we have that,
// we should remove these functions and implement a tool that directly takes a screenshot and
// returns a ToolsetImage.
UCLASS(BlueprintType, MinimalAPI)
class UToolsetLibraryTemp : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:

	// Converts the file name of a screenshot into a full path based on UEs default logic.
	UFUNCTION(BlueprintCallable, Category = "Toolset Library Temp")
	static FString ScreenshotPath(const FString& Filename);

	// Converts a screenshot image on disk to a ToolsetImage.
	UFUNCTION(BlueprintCallable, Category = "Toolset Library Temp")
	static FToolsetImage ScreenshotToImage(const FString& FullPath);
};

