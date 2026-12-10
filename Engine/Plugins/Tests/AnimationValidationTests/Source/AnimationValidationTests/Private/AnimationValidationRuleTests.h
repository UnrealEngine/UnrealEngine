// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationTestFixtures.h"
#include "AnimationValidationTestHelpers.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "ModularTest.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include "AnimationValidationRuleTests.generated.h"

/**
 * How the Modular Test Framework runs these tests: a concrete UModularTest class is one test, GetParameterNames (called when the tests are listed) makes one entry per name, and RunTest runs once per entry with GetParameterName set.
 * The abstract bases below run a catalogue family's tests against a family description (FRuleTestFamily); an asset type adds five concrete shells that return its description (BlendSpaceRuleTests.h) and defines them with IMPLEMENT_ANIMATION_VALIDATION_RULE_TESTS.
 * ValidAsset: the family's valid-asset case, built on a fresh fixture of each concrete class, reports nothing (one entry per class).
 * Rules: every rule case on every concrete class reports the id at the catalogue level where the catalogue applies the rule and stays silent elsewhere, and every message names a catalogue rule (one entry per class and case).
 * RuleCoverage: every rule has a case covering it, and every case has a matching catalogue rule.
 * CatalogueDrift: the applicability class paths resolve, and every concrete class reaches exactly one validator whose rule set is the catalogue's.
 * SchemaDrift: the generated property schema of each catalogue (Docs/Catalogue/<Type>.schema.json) matches reflection (one entry per catalogue).
 */

namespace UE::AnimationValidation::Tests
{
	/** A rule case as the generic tests run it: on the fixture base, whatever the type's fixture is. */
	struct FRuleTestCase
	{
		FName RuleId;
		FString Label;
		TFunction<bool(FFixtureBase&)> Build;
		EExpectedValidationResult ExpectedValidationResult = EExpectedValidationResult::Reported;
	};

	/** What the generic tests need to know about one asset type: its catalogue family, how to make its fixture, and its cases (the rule cases and the one valid-asset case). */
	struct FRuleTestFamily
	{
		// The prefix of the entry names, e.g. "BlendSpace"
		FString DisplayName;
		// The name of the root catalogue
		FString RootCatalogue;
		// The automation tags of every entry
		FString Tags;
		// A bare fixture for the class; a case builds the state it needs on it
		TFunction<TUniquePtr<FFixtureBase>(const UClass*)> MakeFixture;
		TArray<FRuleTestCase> Cases;

		// The one case with EExpectedValidationResult::Clean, or null; ValidAsset validates it per class and CatalogueDrift routes it
		const FRuleTestCase* FindValidAssetCase() const
		{
			return Cases.FindByPredicate([](const FRuleTestCase& Case) { return Case.ExpectedValidationResult == EExpectedValidationResult::Clean; });
		}

		// The type's cases on its own fixture type, wrapped for the generic tests; MakeFixture is the only producer of the fixture a case receives, so the cast holds
		template<typename FixtureType>
		static TArray<FRuleTestCase> MakeRuleTestCases(const TArray<TRuleCase<FixtureType>>& Cases)
		{
			TArray<FRuleTestCase> Generic;
			for (const TRuleCase<FixtureType>& Case : Cases)
			{
				Generic.Add({ Case.RuleId, Case.Label, [Build = Case.Build](FFixtureBase& Fixture) { return Build(static_cast<FixtureType&>(Fixture)); }, Case.ExpectedValidationResult });
			}

			return Generic;
		}
	};

	/** Adds the cases of the catalogues the family inherits from. */
	void AddInheritedRuleCases(FRuleTestFamily& Family);

	/** A family whose display name, root catalogue and tags are the type name, the way an asset type describes itself unless its catalogue is named otherwise. */
	template<typename FixtureType>
	FRuleTestFamily MakeRuleTestFamily(const TCHAR* TypeName, const TArray<TRuleCase<FixtureType>>& Cases)
	{
		FRuleTestFamily Family;
		Family.DisplayName = TypeName;
		Family.RootCatalogue = TypeName;
		Family.Tags = FString::Printf(TEXT("[AnimationValidation][%s][Rules]"), TypeName);
		Family.MakeFixture = [](const UClass* Class) -> TUniquePtr<FFixtureBase>
		{
			return MakeUnique<FixtureType>(Class);
		};
		Family.Cases = FRuleTestFamily::MakeRuleTestCases(Cases);
		AddInheritedRuleCases(Family);

		return Family;
	}
}

/**
 * Defines the GetFamily override of a type's five shells; FamilyGetter returns the type's FRuleTestFamily by const reference.
 * The UCLASS declarations stay in the type's header: the header tool reads them as text and expands no macro of ours.
 */
#define IMPLEMENT_ANIMATION_VALIDATION_RULE_TESTS(TypeName, FamilyGetter) \
	const UE::AnimationValidation::Tests::FRuleTestFamily* UAnimationValidationTest_##TypeName##ValidAsset::GetFamily() const { return &FamilyGetter(); } \
	const UE::AnimationValidation::Tests::FRuleTestFamily* UAnimationValidationTest_##TypeName##Rules::GetFamily() const { return &FamilyGetter(); } \
	const UE::AnimationValidation::Tests::FRuleTestFamily* UAnimationValidationTest_##TypeName##RuleCoverage::GetFamily() const { return &FamilyGetter(); } \
	const UE::AnimationValidation::Tests::FRuleTestFamily* UAnimationValidationTest_##TypeName##CatalogueDrift::GetFamily() const { return &FamilyGetter(); } \
	const UE::AnimationValidation::Tests::FRuleTestFamily* UAnimationValidationTest_##TypeName##SchemaDrift::GetFamily() const { return &FamilyGetter(); }

/** Shared base of the generic tests: the family they run against, and the entry naming and tags. */
UCLASS(Abstract)
class UAnimationValidationRuleTestBase : public UModularTest
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override;
	virtual FString GetTags_Implementation() const override;

	// The family whose root catalogue class is the closest base of the class among the registered shells; null when none covers it
	static const UE::AnimationValidation::Tests::FRuleTestFamily* FindFamily(const UClass& AssetClass);

protected:
	// The asset type's family; a shell returns its own
	virtual const UE::AnimationValidation::Tests::FRuleTestFamily* GetFamily() const
	{
		return nullptr;
	}

	// The part of the entry name after the family prefix: "Rules.<parameter>", "Catalogue.Coverage". A dot nests in the automation tree; no entry may equal a group another entry nests under, or the framework treats it as that group and never runs it
	virtual FString GetEntryName() const
	{
		return FString();
	}

	// The family and its catalogues, loaded; null (with errors on the test) when either is missing
	const UE::AnimationValidation::Tests::FRuleTestFamily* LoadFamily(UE::AnimationValidation::Tests::FCatalogueFamily& OutCatalogues);
};

/** A valid asset of each concrete class of the family, authored by the valid-asset case, reports nothing. One entry per class. */
UCLASS(Abstract)
class UAnimationValidationTest_ValidAsset : public UAnimationValidationRuleTestBase
{
	GENERATED_BODY()

public:
	virtual TArray<FName> GetParameterNames_Implementation() const override;
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;

protected:
	virtual FString GetEntryName() const override;
};

/**
 * Every rule case on every concrete class: the id is reported with the catalogue level where the catalogue applies the rule and stays silent where it does not, and every message names a catalogue rule.
 * One entry per class and case, named "<Class>.<RuleId>.<Label>".
 */
UCLASS(Abstract)
class UAnimationValidationTest_Rules : public UAnimationValidationRuleTestBase
{
	GENERATED_BODY()

public:
	virtual TArray<FName> GetParameterNames_Implementation() const override;
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;

protected:
	virtual FString GetEntryName() const override;
};

/** Ensures that every rule has a test covering it, and every test actually has a matching rule it is testing */
UCLASS(Abstract)
class UAnimationValidationTest_RuleCoverage : public UAnimationValidationRuleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;

protected:
	virtual FString GetEntryName() const override;
};

/** Catalogues, validator rule sets and asset routing agree for the whole family. */
UCLASS(Abstract)
class UAnimationValidationTest_CatalogueDrift : public UAnimationValidationRuleTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;

protected:
	virtual FString GetEntryName() const override;
};

/**
 * The generated property schema of each catalogue of the family matches the asset type's reflection, so a change to the type shows up next to the rules that cite it.
 * One entry per catalogue; a stale file is regenerated by -run=AnimationValidationCatalogue.
 */
UCLASS(Abstract)
class UAnimationValidationTest_SchemaDrift : public UAnimationValidationRuleTestBase
{
	GENERATED_BODY()

public:
	virtual TArray<FName> GetParameterNames_Implementation() const override;
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;

protected:
	virtual FString GetEntryName() const override;
};
