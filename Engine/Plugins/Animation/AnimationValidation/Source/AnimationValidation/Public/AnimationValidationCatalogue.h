// Copyright Epic Games, Inc. All Rights Reserved.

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
UENUM()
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
struct FAnimationValidationRuleExclusion
{
	// Class path, e.g. /Script/<Module>.<AssetSubType>; the exclusion covers its subclasses too
	FString AssetClass;
};

/**
 * One integrity rule of an animation asset type as the engine knows it: the stable id a validator reports, the severity
 * it reports at, and the classes it holds for. The catalogue file carries more for people (title, description,
 * rationale, sources), which the generator leaves out.
 */
struct FAnimationValidationRuleEntry
{
	// Stable id, <TYPE>-nnnn
	FString Id;
	EAnimationValidationRuleSeverity Severity = EAnimationValidationRuleSeverity::Error;
	// Class paths the rule applies to, each with its subclasses; empty means the catalogue's class and every subclass
	TArray<FString> AppliesTo;
	// Classes the rule does not hold for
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

	// Native, non-abstract classes derived from RootClass, the root itself included when it qualifies; parents before
	// their children, then by path
	UE_API TArray<const UClass*> FindConcreteClasses(const UClass& RootClass);

	namespace Private
	{
		// The generated definitions build the list GetCatalogues returns from these
		UE_API FCompiledCatalogue MakeCompiledCatalogue(const TCHAR* Name, FAnimationValidationCatalogue Catalogue);
	}
}

#undef UE_API
