// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationRuleTests.h"

#include "Animation/AnimationAsset.h"
#include "AnimationAssetRuleCases.h"
#include "AnimationValidationCatalogue.h"
#include "AnimationValidatorBase.h"
#include "Containers/Set.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/DataValidation.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidationRuleTests)

using namespace UE::AnimationValidation::Catalogue;
using namespace UE::AnimationValidation::Tests;

void UE::AnimationValidation::Tests::AddInheritedRuleCases(FRuleTestFamily& Family)
{
	const UClass* RootClass = FindCatalogueClass(Family.RootCatalogue);
	const FRuleTestCase* ValidAsset = Family.FindValidAssetCase();
	if (!RootClass || !RootClass->IsChildOf<UAnimationAsset>() || !ValidAsset)
	{
		return;
	}

	// Copied out first: adding to Cases can move the valid-asset case
	const TFunction<bool(FFixtureBase&)> BuildValidAsset = ValidAsset->Build;
	for (const TRuleCase<FFixtureBase>& Case : AnimationAsset::GetRuleCases())
	{
		Family.Cases.Add({ Case.RuleId, Case.Label, [BuildValidAsset, Change = Case.Build](FFixtureBase& Fixture) { return BuildValidAsset(Fixture) && Change(Fixture); }, Case.ExpectedValidationResult });
	}
}


FText UAnimationValidationRuleTestBase::GetDisplayName_Implementation() const
{
	const FRuleTestFamily* Family = GetFamily();
	return FText::AsCultureInvariant(FString::Printf(TEXT("%s.%s"), Family ? *Family->DisplayName : TEXT("Unknown"), *GetEntryName()));
}

FString UAnimationValidationRuleTestBase::GetTags_Implementation() const
{
	const FRuleTestFamily* Family = GetFamily();
	return Family ? Family->Tags : FString();
}

const FRuleTestFamily* UAnimationValidationRuleTestBase::FindFamily(const UClass& AssetClass)
{
	TArray<UClass*> TestClasses;
	GetDerivedClasses(UAnimationValidationRuleTestBase::StaticClass(), TestClasses);

	const FRuleTestFamily* Found = nullptr;
	const UClass* FoundRootClass = nullptr;
	for (const UClass* TestClass : TestClasses)
	{
		if (TestClass->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}

		const FRuleTestFamily* Family = TestClass->GetDefaultObject<UAnimationValidationRuleTestBase>()->GetFamily();
		const UClass* RootClass = Family ? FindCatalogueClass(Family->RootCatalogue) : nullptr;
		if (RootClass && AssetClass.IsChildOf(RootClass) && (!FoundRootClass || RootClass->IsChildOf(FoundRootClass)))
		{
			Found = Family;
			FoundRootClass = RootClass;
		}
	}

	return Found;
}

const FRuleTestFamily* UAnimationValidationRuleTestBase::LoadFamily(FCatalogueFamily& OutCatalogues)
{
	const FRuleTestFamily* Family = GetFamily();
	if (!Family)
	{
		AddError(TEXT("The test class returns no family"));
		return nullptr;
	}

	return OutCatalogues.Load(*this, *Family->RootCatalogue) ? Family : nullptr;
}

FString UAnimationValidationTest_ValidAsset::GetEntryName() const
{
	return FString::Printf(TEXT("Rules.%s.ValidAsset"), *GetParameterName().ToString());
}

TArray<FName> UAnimationValidationTest_ValidAsset::GetParameterNames_Implementation() const
{
	const FRuleTestFamily* Family = GetFamily();
	const UClass* RootClass = Family ? FindCatalogueClass(Family->RootCatalogue) : nullptr;
	return RootClass ? GetConcreteClassNames(*RootClass) : TArray<FName>();
}

void UAnimationValidationTest_ValidAsset::RunTest_Implementation(UModularTestSuite* Suite)
{
	FCatalogueFamily Catalogues;
	const FRuleTestFamily* Family = LoadFamily(Catalogues);
	if (!Family)
	{
		return;
	}

	const FString ClassName = GetParameterName().ToString();
	const UClass* Class = Catalogues.FindConcreteClass(ClassName);
	if (!Class)
	{
		AddError(FString::Printf(TEXT("%s is not a concrete class of the family"), *ClassName));
		return;
	}

	const FRuleTestCase* ValidAsset = Family->FindValidAssetCase();
	if (!ValidAsset)
	{
		AddError(TEXT("The family has no valid-asset case"));
		return;
	}

	const TUniquePtr<FFixtureBase> Fixture = Family->MakeFixture(Class);
	if (!ValidAsset->Build(*Fixture))
	{
		AddError(FString::Printf(TEXT("%s: the valid asset %s cannot be built on this class"), *ClassName, *ValidAsset->Label));
		return;
	}

	FDataValidationContext Context;
	RunValidator(*this, *Fixture->GetAsset(), Context);
	AssertEqual_Int(FString::Printf(TEXT("New %s: no issues (%s)"), *ClassName, *DescribeIssues(Context)), Context.GetIssues().Num(), 0);
}


FString UAnimationValidationTest_Rules::GetEntryName() const
{
	return FString::Printf(TEXT("Rules.%s"), *GetParameterName().ToString());
}

TArray<FName> UAnimationValidationTest_Rules::GetParameterNames_Implementation() const
{
	TArray<FName> Names;
	const FRuleTestFamily* Family = GetFamily();
	const UClass* RootClass = Family ? FindCatalogueClass(Family->RootCatalogue) : nullptr;
	if (!RootClass)
	{
		return Names;
	}

	for (const FName& ClassName : GetConcreteClassNames(*RootClass))
	{
		for (const FRuleTestCase& Case : Family->Cases)
		{
			// The valid asset names no rule; the ValidAsset test runs it
			if (Case.ExpectedValidationResult != EExpectedValidationResult::Clean)
			{
				Names.Add(FName(FString::Printf(TEXT("%s.%s.%s"), *ClassName.ToString(), *Case.RuleId.ToString(), *Case.Label)));
			}
		}
	}

	return Names;
}

void UAnimationValidationTest_Rules::RunTest_Implementation(UModularTestSuite* Suite)
{
	// "<Class>.<RuleId>.<Label>": the class the case runs on, the rule it is for and which of the rule's cases
	const FString Parameter = GetParameterName().ToString();
	FString ClassName;
	FString RuleAndLabel;
	FString RuleId;
	FString Label;
	if (!Parameter.Split(TEXT("."), &ClassName, &RuleAndLabel) || !RuleAndLabel.Split(TEXT("."), &RuleId, &Label))
	{
		AddError(FString::Printf(TEXT("Parameter '%s' is not <Class>.<RuleId>.<Label>"), *Parameter));
		return;
	}

	FCatalogueFamily Catalogues;
	const FRuleTestFamily* Family = LoadFamily(Catalogues);
	if (!Family)
	{
		return;
	}

	const UClass* Class = Catalogues.FindConcreteClass(ClassName);
	const FName RuleName(*RuleId);
	const FRuleTestCase* Case = Family->Cases.FindByPredicate([&RuleName, &Label](const FRuleTestCase& Candidate) { return Candidate.RuleId == RuleName && Candidate.Label == Label; });
	if (!Class || !Case)
	{
		AddError(FString::Printf(TEXT("No class %s or no case %s for rule %s"), *ClassName, *Label, *RuleId));
		return;
	}

	const TUniquePtr<FFixtureBase> Fixture = Family->MakeFixture(Class);
	if (!Case->Build(*Fixture))
	{
		if (Case->ExpectedValidationResult == EExpectedValidationResult::NotReported)
		{
			AddMessage(FString::Printf(TEXT("Rule %s on %s: %s cannot be produced on this class"), *RuleId, *ClassName, *Label));
		}
		else
		{
			AddError(FString::Printf(TEXT("Rule %s on %s: %s could not be built"), *RuleId, *ClassName, *Label));
		}
		return;
	}

	FDataValidationContext Context;
	RunValidator(*this, *Fixture->GetAsset(), Context);

	if (Case->ExpectedValidationResult == EExpectedValidationResult::NotReported)
	{
		// The engine accepts the state, so the rule must not report it on any class
		AssertFalse(FString::Printf(TEXT("Rule %s on %s: %s is not reported (%s)"), *RuleId, *ClassName, *Label, *DescribeIssues(Context)), IsRuleReported(Context, *RuleId, TOptional<EMessageSeverity::Type>()));
	}
	else if (Catalogues.IsApplicable(RuleId, *Class))
	{
		// Where the catalogue applies the rule it fires at the catalogue's level
		const FAnimationValidationRuleEntry* Rule = nullptr;
		Catalogues.FindRule(RuleId, Rule);
		const FString SeverityName = Rule ? StaticEnum<EAnimationValidationRuleSeverity>()->GetNameStringByValue(static_cast<int64>(Rule->Severity)) : FString();
		AssertTrue(FString::Printf(TEXT("Rule %s on %s: %s is reported at severity %s (%s)"), *RuleId, *ClassName, *Label, *SeverityName, *DescribeIssues(Context)), Rule && IsRuleReported(Context, *RuleId, ToMessageSeverity(Rule->Severity)));
	}
	else
	{
		// Elsewhere the same state must not report this id
		AssertFalse(FString::Printf(TEXT("Rule %s on %s: not applicable, %s stays silent (%s)"), *RuleId, *ClassName, *Label, *DescribeIssues(Context)), IsRuleReported(Context, *RuleId, TOptional<EMessageSeverity::Type>()));
	}

	// Nothing the validator says may bypass the catalogue
	const TSet<FName> RuleIds = Catalogues.GetRuleIds();
	for (const FDataValidationContext::FIssue& Issue : Context.GetIssues())
	{
		const FString Text = GetIssueText(Issue);
		bool bNamesCatalogueRule = false;
		for (const FName& CatalogueRuleId : RuleIds)
		{
			bNamesCatalogueRule |= Text.Contains(CatalogueRuleId.ToString() + TEXT(":"));
		}
		AssertTrue(FString::Printf(TEXT("Every issue names a catalogue rule: %s"), *Text), bNamesCatalogueRule);
	}
}

FString UAnimationValidationTest_RuleCoverage::GetEntryName() const
{
	return TEXT("Catalogue.Coverage");
}

void UAnimationValidationTest_RuleCoverage::RunTest_Implementation(UModularTestSuite* Suite)
{
	FCatalogueFamily Catalogues;
	const FRuleTestFamily* Family = LoadFamily(Catalogues);
	if (!Family)
	{
		return;
	}

	// The rule constants a validator reports are generated from the rows, so a row no validator checks is otherwise silent; this is what catches it
	const TSet<FName> RuleIds = Catalogues.GetRuleIds();
	TSet<FName> ReportedCaseIds;
	TSet<FString> CaseNames;
	int32 ValidAssetCases = 0;
	for (const FRuleTestCase& Case : Family->Cases)
	{
		const FString CaseName = FString::Printf(TEXT("%s.%s"), *Case.RuleId.ToString(), *Case.Label);
		bool bAlreadyNamed = false;
		CaseNames.Add(CaseName, &bAlreadyNamed);
		AssertFalse(FString::Printf(TEXT("The case %s is named once"), *CaseName), bAlreadyNamed);

		if (Case.ExpectedValidationResult == EExpectedValidationResult::Clean)
		{
			++ValidAssetCases;
			continue;
		}

		if (Case.ExpectedValidationResult == EExpectedValidationResult::Reported)
		{
			ReportedCaseIds.Add(Case.RuleId);
		}

		AssertTrue(FString::Printf(TEXT("Rule %s: the case %s names a catalogue rule"), *Case.RuleId.ToString(), *Case.Label), RuleIds.Contains(Case.RuleId));
	}

	AssertEqual_Int(TEXT("The family has one valid-asset case"), ValidAssetCases, 1);

	for (const FName& RuleId : RuleIds)
	{
		AssertTrue(FString::Printf(TEXT("Rule %s: has a Reported case"), *RuleId.ToString()), ReportedCaseIds.Contains(RuleId));
	}
}

FString UAnimationValidationTest_CatalogueDrift::GetEntryName() const
{
	return TEXT("Catalogue.Drift");
}

void UAnimationValidationTest_CatalogueDrift::RunTest_Implementation(UModularTestSuite* Suite)
{
	FCatalogueFamily Catalogues;
	const FRuleTestFamily* Family = LoadFamily(Catalogues);
	if (!Family)
	{
		return;
	}

	// The build generates the ids, severities and rule constants from the rows; the applicability class paths are the one thing in a row it cannot resolve
	for (const FCompiledCatalogue* Member : Catalogues.Members)
	{
		for (const FAnimationValidationRuleEntry& Rule : Member->Catalogue.Rules)
		{
			for (const FString& ClassPath : Rule.AppliesTo)
			{
				AssertIsValid(FString::Printf(TEXT("Rule %s: appliesTo %s resolves to a class"), *Rule.Id, *ClassPath), FSoftClassPath(ClassPath).TryLoadClass<UObject>());
			}

			for (const FAnimationValidationRuleExclusion& Exclusion : Rule.NotApplicableTo)
			{
				AssertIsValid(FString::Printf(TEXT("Rule %s: notApplicableTo %s resolves to a class"), *Rule.Id, *Exclusion.AssetClass), FSoftClassPath(Exclusion.AssetClass).TryLoadClass<UObject>());
			}
		}
	}

	/**
	 * Routing: every concrete class of the family reaches exactly one enabled animation validator, so no subclass goes unvalidated or doubly reported.
	 * That validator's rule set is the catalogue's applicability for the class, in both directions.
	 */
	const FRuleTestCase* ValidAsset = Family->FindValidAssetCase();
	if (!ValidAsset)
	{
		AddError(TEXT("The family has no valid-asset case"));
		return;
	}

	for (const UClass* Class : Catalogues.ConcreteClasses)
	{
		const FString ClassName = Class->GetName();
		const TUniquePtr<FFixtureBase> Fixture = Family->MakeFixture(Class);
		if (!ValidAsset->Build(*Fixture))
		{
			AddError(FString::Printf(TEXT("%s: the valid asset %s cannot be built on this class"), *ClassName, *ValidAsset->Label));
			continue;
		}
		UObject& Asset = *Fixture->GetAsset();

		TArray<FString> Names;
		for (const UClass* ValidatorClass : FindAcceptingValidatorClasses(Asset))
		{
			Names.Add(ValidatorClass->GetName());
		}
		AssertEqual_Int(FString::Printf(TEXT("%s: accepted by exactly one animation validator (%s)"), *ClassName, *FString::Join(Names, TEXT(", "))), Names.Num(), 1);

		if (const UAnimationValidatorBase* Validator = MakeFamilyValidator(*this, Asset))
		{
			const FString ValidatorName = Validator->GetClass()->GetName();
			const TSet<FName> Enabled(Validator->GetEnabledRuleIds());

			TSet<FName> Applicable;
			for (const FCompiledCatalogue* Member : Catalogues.Members)
			{
				for (const FAnimationValidationRuleEntry& Rule : Member->Catalogue.Rules)
				{
					if (IsRuleApplicableTo(*Member, Rule, *Class))
					{
						Applicable.Add(FName(*Rule.Id));
					}
				}
			}

			for (const FName& Id : Enabled)
			{
				AssertTrue(FString::Printf(TEXT("%s enables %s and the catalogue applies it to %s"), *ValidatorName, *Id.ToString(), *ClassName), Applicable.Contains(Id));
			}

			for (const FName& Id : Applicable)
			{
				AssertTrue(FString::Printf(TEXT("%s applies to %s and %s enables it"), *Id.ToString(), *ClassName, *ValidatorName), Enabled.Contains(Id));
			}
		}
	}
}

FString UAnimationValidationTest_SchemaDrift::GetEntryName() const
{
	// Not "Catalogue.Drift.<Catalogue>": a name nested under Catalogue.Drift turns that test into a group and the framework no longer runs it as a test
	return FString::Printf(TEXT("Catalogue.Schema.%s"), *GetParameterName().ToString());
}

TArray<FName> UAnimationValidationTest_SchemaDrift::GetParameterNames_Implementation() const
{
	const FRuleTestFamily* Family = GetFamily();
	return Family ? GetFamilyCatalogueNames(Family->RootCatalogue) : TArray<FName>();
}

void UAnimationValidationTest_SchemaDrift::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString CatalogueName = GetParameterName().ToString();
	const FCompiledCatalogue* Compiled = FindCatalogue(CatalogueName);
	if (!Compiled)
	{
		AddError(FString::Printf(TEXT("The %s catalogue is not compiled into the module"), *CatalogueName));
		return;
	}

	/**
	 * The schema is generated here from reflection, with the generator the commandlet writes the file with, and compared with the file on disk.
	 * A difference means the asset type changed since the rules were authored, which the rules citing its properties have to be read against.
	 */
	const FString SchemaPath = FPaths::Combine(GetCatalogueDirectory(), CatalogueName + TEXT(".schema.json"));
	FString OnDisk;
	if (!FFileHelper::LoadFileToString(OnDisk, *SchemaPath))
	{
		AddError(FString::Printf(TEXT("%s is missing; run -run=AnimationValidationCatalogue to generate it"), *SchemaPath));
		return;
	}

	const FString FromReflection = GeneratePropertySchemaJson(*Compiled);
	if (OnDisk.Replace(TEXT("\r\n"), TEXT("\n")).Equals(FromReflection.Replace(TEXT("\r\n"), TEXT("\n")), ESearchCase::CaseSensitive))
	{
		return;
	}

	// The named entries of a schema, "property <Name>" and "function <Name>", so the two compare entry by entry
	const TCHAR* PropertyEntryPrefix = TEXT("property ");
	const auto GetSchemaEntries = [PropertyEntryPrefix](const FString& SchemaJson)
	{
		TMap<FString, TSharedPtr<FJsonValue>> Entries;
		TSharedPtr<FJsonObject> Schema;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(SchemaJson), Schema) || !Schema.IsValid())
		{
			return Entries;
		}

		const TSharedPtr<FJsonObject>* Properties = nullptr;
		const TSharedPtr<FJsonObject>* Facts = nullptr;
		const TSharedPtr<FJsonObject>* Functions = nullptr;
		if (Schema->TryGetObjectField(TEXT("properties"), Properties))
		{
			for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Entry : (*Properties)->Values)
			{
				Entries.Add(PropertyEntryPrefix + FString(Entry.Key), Entry.Value);
			}
		}
		if (Schema->TryGetObjectField(TEXT("x-ue"), Facts) && (*Facts)->TryGetObjectField(TEXT("functions"), Functions))
		{
			for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Entry : (*Functions)->Values)
			{
				Entries.Add(TEXT("function ") + FString(Entry.Key), Entry.Value);
			}
		}

		return Entries;
	};

	const TMap<FString, TSharedPtr<FJsonValue>> Before = GetSchemaEntries(OnDisk);
	const TMap<FString, TSharedPtr<FJsonValue>> After = GetSchemaEntries(FromReflection);

	TArray<FString> Changes;
	TArray<FString> AddedEditable;
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : After)
	{
		const TSharedPtr<FJsonValue>* Previous = Before.Find(Entry.Key);
		if (!Previous)
		{
			Changes.Add(TEXT("added ") + Entry.Key);

			const FProperty* Property = Entry.Key.StartsWith(PropertyEntryPrefix) ? FindFProperty<FProperty>(Compiled->GetAssetClass(), *Entry.Key.RightChop(FCString::Strlen(PropertyEntryPrefix))) : nullptr;
			if (Property && Property->HasAnyPropertyFlags(CPF_Edit))
			{
				AddedEditable.Add(Property->GetName());
			}
		}
		else if (!FJsonValue::CompareEqual(**Previous, *Entry.Value))
		{
			Changes.Add(TEXT("changed ") + Entry.Key);
		}
	}

	for (const TPair<FString, TSharedPtr<FJsonValue>>& Entry : Before)
	{
		if (!After.Contains(Entry.Key))
		{
			Changes.Add(TEXT("removed ") + Entry.Key);
		}
	}

	FString Message = FString::Printf(TEXT("%s does not match the asset type's reflection (run -run=AnimationValidationCatalogue to regenerate it): %s"), *SchemaPath, Changes.IsEmpty() ? TEXT("the entries match, the difference is elsewhere in the file") : *FString::Join(Changes, TEXT("; ")));
	if (!AddedEditable.IsEmpty())
	{
		Message += FString::Printf(TEXT(". Each added editable property (%s) needs a catalogue rule with its cases, or a recorded reason for none"), *FString::Join(AddedEditable, TEXT(", ")));
	}
	AddError(Message);
}
