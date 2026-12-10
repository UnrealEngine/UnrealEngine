// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"

#include "AnimationValidationCatalogue.generated.h"

#define UE_API ANIMATIONVALIDATION_API

class UClass;

/**
 * What a broken rule does to the runtime, in the engine's own message severities. Error fails the asset and blocks a
 * submit, Warning is reported and lets the submit through, Info is shown and never blocks.
 */
UENUM(BlueprintType)
enum class EAnimationValidationRuleSeverity : uint8
{
	// The setup is invalid or incomplete and breaks runtime behaviour: crash, assert, ensure, no output or a provably wrong output
	Error,
	// The setup is incomplete and impacts runtime behaviour: silent fallback, wasted cost, log spam, a setting that has no effect
	Warning,
	// Data is not set up but runtime behaviour is unaffected; the state may be intentional and is shown for the user to judge
	Info,
};

/** A class an inherited rule does not hold for. The catalogue file also records why and which override makes it moot; the compiled catalogue carries the class only. */
USTRUCT(BlueprintType)
struct FAnimationValidationRuleExclusion
{
	GENERATED_BODY()

	// Class path, e.g. /Script/<Module>.<AssetSubType>; the exclusion covers its subclasses too
	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation")
	FString AssetClass;
};

/** Integrity rule of an animation asset type as the engine knows it: the stable id a validator reports, the severity it reports at, and the classes it holds for. */
USTRUCT(BlueprintType)
struct FAnimationValidationRuleEntry
{
	GENERATED_BODY()

	// Stable id, <TYPE>-nnnn
	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation")
	EAnimationValidationRuleSeverity Severity = EAnimationValidationRuleSeverity::Error;

	// Class paths the rule applies to, each with its subclasses; empty means the catalogue's class and every subclass
	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation")
	TArray<FString> AppliesTo;

	// Classes the rule does not hold for
	UPROPERTY(BlueprintReadOnly, Category = "Animation Validation")
	TArray<FAnimationValidationRuleExclusion> NotApplicableTo;
};

/**
 * The catalogue of one asset type, authored as <Type>.catalogue.json under the plugin's Docs/Catalogue directory and
 * compiled into the module by the generator in AnimationValidation.Build.cs: every row is a rule constant a validator
 * reports (UE::AnimationValidation::Rules::<Type>_nnnn in the generated <Type>.catalogue.h) and the applicability data
 * decides which rules each validator runs, so the catalogue and the code cannot drift. The property surface is not
 * authored here; the commandlet generates it from reflection next to the catalogue file.
 */
struct FAnimationValidationCatalogue
{
	// Class path of the asset type, e.g. /Script/<Module>.<AssetType>
	FString AssetClass;
	bool bAppliesToSubclasses = true;
	// Catalogue this one inherits from; its asset class must be a strict subclass of the parent's. Empty for a root
	FString ParentCatalogue;
	TArray<FAnimationValidationRuleEntry> Rules;
};

namespace UE::AnimationValidation::Catalogue
{
	/** A catalogue compiled into the module, under the name of its file. */
	struct FCompiledCatalogue
	{
		FString Name;
		FAnimationValidationCatalogue Catalogue;

		// The catalogue's asset class, loaded on demand; null when the path does not resolve
		UE_API const UClass* GetAssetClass() const;
	};

	// Every catalogue compiled into the module, sorted by name; the generated AnimationValidationCatalogues.inl defines it
	UE_API TConstArrayView<FCompiledCatalogue> GetCatalogues();
	UE_API const FCompiledCatalogue* FindCatalogue(const FString& Name);

	// Whether a rule of the catalogue holds for assets of AssetClass: AppliesTo narrows, NotApplicableTo excludes, both
	// cover subclasses; a catalogue that does not apply to subclasses only holds for its own class. Decided by class path
	// along the class's inheritance chain, so it loads nothing and runs when a validator's defaults are built
	UE_API bool IsRuleApplicableTo(const FCompiledCatalogue& Catalogue, const FAnimationValidationRuleEntry& Rule, const UClass& AssetClass);

	// Includes the concrete root; only classes of public engine modules (not project or Engine/Restricted). Sort parents before children, then sorts by path.
	UE_API TArray<const UClass*> FindConcreteClasses(const UClass& RootClass);

	// The directory the catalogue files and their generated schemas live in (the plugin's Docs/Catalogue)
	UE_API FString GetCatalogueDirectory();

	// The JSON Schema of the catalogue's asset type as the commandlet writes it to <Name>.schema.json, generated from reflection; empty when the asset class does not resolve
	UE_API FString GeneratePropertySchemaJson(const FCompiledCatalogue& Catalogue);

	namespace Private
	{
		// The generated definitions build the list GetCatalogues returns from these
		UE_API FCompiledCatalogue MakeCompiledCatalogue(const TCHAR* Name, FAnimationValidationCatalogue Catalogue);
	}
}

#undef UE_API
