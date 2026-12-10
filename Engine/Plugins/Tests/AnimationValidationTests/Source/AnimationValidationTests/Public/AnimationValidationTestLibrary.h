// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationCatalogue.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/ObjectMacros.h"

#include "AnimationValidationTestLibrary.generated.h"

class UClass;
class UObject;

/**
 * One message the validator reported for an asset, at the catalogue severity its engine severity maps to.
 * Mirrors FDataValidationContext::FIssue, which scripts cannot read.
 */
USTRUCT(BlueprintType)
struct FAnimationValidationTestIssue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation Tests")
	EAnimationValidationRuleSeverity Severity = EAnimationValidationRuleSeverity::Info;

	// "<RuleId>: <detail>", as the validator phrases every catalogue message
	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation Tests")
	FString Message;
};

/** Scripting helpers into the AnimationValidation plugin for the Python parity tests. */
UCLASS()
class UAnimationValidationTestLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	* Runs the validator the editor routes the asset to.
	*
	* @param	Asset			Asset to validate
	*
	* @return	Every message of the validator with its severity; empty for a null asset, and empty with a logged Error for an asset no family validator accepts
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static TArray<FAnimationValidationTestIssue> ValidateAsset(UObject* Asset);

	/**
	* Lists the rules of a catalogue family that apply to the class.
	*
	* @param	RootCatalogue	Name of the family's root catalogue
	* @param	AssetClass		Class the rules apply to
	*
	* @return	The catalogue rows of the applicable rules
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static TArray<FAnimationValidationRuleEntry> GetCatalogueRules(const FString& RootCatalogue, UClass* AssetClass);

	/**
	* Lists every C++ rule case, reported and not reported, of the catalogue family that covers the class.
	*
	* @param	AssetClass		Class of the family, or a class derived from it
	*
	* @return	"<RuleId>.<Label>" of every case; empty when no family covers the class
	*/
	UFUNCTION(BlueprintCallable, Category = "Animation Validation Tests")
	static TArray<FString> GetRuleCaseNames(UClass* AssetClass);
};
