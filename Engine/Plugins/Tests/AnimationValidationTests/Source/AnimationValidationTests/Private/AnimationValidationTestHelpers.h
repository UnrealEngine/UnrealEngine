// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationCatalogue.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Logging/LogMacros.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/BufferedOutputDevice.h"
#include "Misc/DataValidation.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UAnimationValidatorBase;
class UClass;
class UModularTest;
class UObject;

DECLARE_LOG_CATEGORY_EXTERN(LogAnimationValidationTests, Log, All);

/**
 * What every catalogue family's tests need from the AnimationValidation plugin: the family's catalogues and concrete classes, the validator the editor would route an asset to, the issues it reports read by rule id, and a capture of one log category.
 * A type's handle lives in TestHandles/<Type>TestHandle.h, its fixture in <Type>TestFixtures.h and its rule cases in <Type>RuleCases.h, under Tests::<Type>.
 */
namespace UE::AnimationValidation::Tests
{
	/** The names of the native, non-abstract classes under RootClass, the root included when it qualifies: the parameter names of the per-class tests. */
	TArray<FName> GetConcreteClassNames(const UClass& RootClass);

	/** The asset class of a compiled catalogue; null when the catalogue is not compiled in or its class does not resolve. */
	const UClass* FindCatalogueClass(const FString& CatalogueName);

	/** A family's catalogues: the root, every compiled catalogue whose class derives from the root's class, and the catalogues of the classes the root's class derives from. */
	TArray<const Catalogue::FCompiledCatalogue*> GetFamilyCatalogues(const UClass& RootClass);

	/** The names of a family's catalogues (GetFamilyCatalogues), empty when the root catalogue does not resolve. */
	TArray<FName> GetFamilyCatalogueNames(const FString& RootCatalogue);

	// The engine message level a catalogue severity reports at, and back
	EMessageSeverity::Type ToMessageSeverity(EAnimationValidationRuleSeverity Severity);
	EAnimationValidationRuleSeverity ToRuleSeverity(EMessageSeverity::Type Severity);

	/** The validation result a rule case expects once its state is built on a fixture. */
	enum class EExpectedValidationResult : uint8
	{
		// The state violates the rule: reported at the catalogue's level on every class the catalogue applies the rule to, and on no other
		Reported,
		// The state satisfies the rule although it resembles a violation: reported on no class
		NotReported,
		// The family's valid asset, a state no rule reports on any class; the one case without a rule, which the ValidAsset test validates per class and CatalogueDrift routes
		Clean,
	};

	/**
	 * A rule case of a family: a state built on that family's fixture and the validation result expected of it.
	 * Every rule of the catalogue has at least one Reported case, written to work on every concrete class of the family, since the level and the classes a rule applies to come from the catalogue.
	 * The table also holds the family's one valid-asset case (VALID_ASSET_CASE): the fixture itself is a bare package, so what a clean asset of the type looks like is stated where its poisons are.
	 */
	template<typename FixtureType>
	struct TRuleCase
	{
		// The id of the compiled rule constant the case is for (UE::AnimationValidation::Rules::<Type>_nnnn.Id); none on the valid-asset case
		FName RuleId;
		// Names the breaking state; "<Class>.<RuleId>.<Label>" is the test entry, so the label is unique per rule
		FString Label;
		// Sets the fixture up and applies the state; false when this class cannot produce it, which skips a NotReported case and fails any other
		TFunction<bool(FixtureType&)> Build;
		EExpectedValidationResult ExpectedValidationResult = EExpectedValidationResult::Reported;
	};

/**
 * One row of a family's case table, added to the TArray<TRuleCase<...>> named Table in scope: the compiled rule constant, the label as a bare identifier and the Build lambda.
 * Variadic so the commas inside the lambda pass through.
 */
#define RULE_CASE(Rule, Label, ...) Table.Add({ Rule.Id, TEXT(#Label), __VA_ARGS__ })
#define RULE_CASE_NOT_REPORTED(Rule, Label, ...) Table.Add({ Rule.Id, TEXT(#Label), __VA_ARGS__, UE::AnimationValidation::Tests::EExpectedValidationResult::NotReported })
#define VALID_ASSET_CASE(Label, ...) Table.Add({ NAME_None, TEXT(#Label), __VA_ARGS__, UE::AnimationValidation::Tests::EExpectedValidationResult::Clean })

	/** The family's catalogues (GetFamilyCatalogues) and the concrete classes the family covers. */
	struct FCatalogueFamily
	{
		TArray<const Catalogue::FCompiledCatalogue*> Members;
		TArray<const UClass*> ConcreteClasses;

		// False (with errors on the test) when the root catalogue is not compiled in or its class does not resolve
		bool Load(UModularTest& Test, const TCHAR* RootName);

		// Every rule id of the family's catalogues: all a validator can report, since the rule constants are generated from the rows
		TSet<FName> GetRuleIds() const;

		// The catalogue that holds a rule id and the row itself, or null
		const Catalogue::FCompiledCatalogue* FindRule(const FString& RuleId, const FAnimationValidationRuleEntry*& OutRule) const;

		// Whether the family's catalogues apply the rule to assets of the class
		bool IsApplicable(const FString& RuleId, const UClass& AssetClass) const;

		// The concrete class of the family with this name, or null
		const UClass* FindConcreteClass(const FString& ClassName) const;
	};

	// The enabled animation validators that accept the asset through the real routing (class coverage and supersession)
	TArray<UClass*> FindAcceptingValidatorClasses(const UObject& Asset);

	// The validator class the family routes the asset to; null, with the reason in OutError, unless exactly one accepts it
	UClass* FindFamilyValidatorClass(const UObject& Asset, FString& OutError);

	// A fresh instance of the validator the family routes the asset to, so runs share no state; null (with an error on the test) unless exactly one accepts
	UAnimationValidatorBase* MakeFamilyValidator(UModularTest& Test, UObject& Asset);

	// Runs the family's validator on the asset and collects its issues in OutContext; errors on the test when no single validator accepts the asset
	void RunValidator(UModularTest& Test, UObject& Asset, FDataValidationContext& OutContext);

	// The text of an issue; a message with a fix action arrives tokenized, a plain one carries the text directly
	FString GetIssueText(const FDataValidationContext::FIssue& Issue);

	// Whether an issue of the context names the rule id and, when a severity is given, was reported at that severity
	bool IsRuleReported(const FDataValidationContext& Context, const TCHAR* RuleId, TOptional<EMessageSeverity::Type> Severity);

	// Every issue of the context, joined with " | " into the one line an assertion message has
	FString DescribeIssues(const FDataValidationContext& Context);

	/** The lines one log category writes while this is alive, through a buffered device on GLog. */
	class FScopedLogCategoryCapture
	{
	public:
		explicit FScopedLogCategoryCapture(FName InCategory);
		~FScopedLogCategoryCapture();

		FName GetCategory() const
		{
			return Category;
		}

		// The category's lines so far, consumed; flushes GLog first because a buffered device is fed from the logging thread
		TArray<FString> TakeLines();

	private:
		FName Category;
		FBufferedOutputDevice Device;
	};
}
