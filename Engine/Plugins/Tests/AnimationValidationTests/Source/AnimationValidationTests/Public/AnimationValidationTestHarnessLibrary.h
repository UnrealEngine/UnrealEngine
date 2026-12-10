// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "AnimationValidationTestHarnessLibrary.generated.h"

class UClass;
class UObject;

/** Scripting helpers for the test harness that belong to no asset type. */
UCLASS()
class UAnimationValidationTestHarnessLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	* Fast path for deleting test created assets (side-steps reference gathering and forced GC).
	*
	* @param	Assets			Assets a test created
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static void DestroyTestAssets(const TArray<UObject*>& Assets);

	/**
	* Lists the BlueprintCallable functions the UClass declares itself, not inherited ones.
	*
	* @param	Class			Class to read
	*
	* @return	The function names, sorted
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static TArray<FString> GetExposedFunctionNames(UClass* Class);

	/**
	* Captures what one log category writes until EndLogCapture. One capture at a time; a second Begin is refused.
	*
	* @param	Category		Log category to capture
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static void BeginLogCapture(FName Category);

	/**
	* Ends the capture BeginLogCapture started.
	*
	* @return	The captured lines
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static TArray<FString> EndLogCapture();

	/**
	* Reads the current page of a Message Log listing.
	*
	* @param	LogName			Name of the listing
	*
	* @return	The text of every message, oldest first; empty when the listing is not registered
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static TArray<FString> GetMessageLogLines(FName LogName);
};
