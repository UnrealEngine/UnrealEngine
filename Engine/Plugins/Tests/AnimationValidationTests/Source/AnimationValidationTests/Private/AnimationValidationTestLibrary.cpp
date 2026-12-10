// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationTestLibrary.h"

#include "AnimationValidationCatalogue.h"
#include "AnimationValidationRuleTests.h"
#include "AnimationValidationTestHelpers.h"
#include "AssetRegistry/AssetData.h"
#include "EditorValidatorBase.h"
#include "Logging/LogMacros.h"
#include "Misc/DataValidation.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidationTestLibrary)

TArray<FAnimationValidationTestIssue> UAnimationValidationTestLibrary::ValidateAsset(UObject* Asset)
{
	using namespace UE::AnimationValidation::Tests;

	TArray<FAnimationValidationTestIssue> Issues;
	if (!Asset)
	{
		return Issues;
	}

	FString Error;
	UClass* ValidatorClass = FindFamilyValidatorClass(*Asset, Error);
	if (!ValidatorClass)
	{
		UE_LOGF(LogAnimationValidationTests, Error, "%ls", *Error);
		return Issues;
	}

	UEditorValidatorBase* Validator = NewObject<UEditorValidatorBase>(GetTransientPackage(), ValidatorClass);
	FDataValidationContext Context;
	Validator->ValidateLoadedAsset(FAssetData(Asset, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering), Asset, Context);

	for (const FDataValidationContext::FIssue& Issue : Context.GetIssues())
	{
		FAnimationValidationTestIssue& Reported = Issues.AddDefaulted_GetRef();
		Reported.Severity = ToRuleSeverity(Issue.Severity);
		Reported.Message = GetIssueText(Issue);
	}

	return Issues;
}

TArray<FAnimationValidationRuleEntry> UAnimationValidationTestLibrary::GetCatalogueRules(const FString& RootCatalogue, UClass* AssetClass)
{
	using namespace UE::AnimationValidation::Catalogue;

	TArray<FAnimationValidationRuleEntry> Rules;
	if (!AssetClass)
	{
		return Rules;
	}

	const UClass* RootClass = UE::AnimationValidation::Tests::FindCatalogueClass(RootCatalogue);
	if (!RootClass)
	{
		UE_LOGF(LogAnimationValidationTests, Error, "The %ls catalogue is not compiled in or its class does not resolve", *RootCatalogue);
		return Rules;
	}

	for (const FCompiledCatalogue* Compiled : UE::AnimationValidation::Tests::GetFamilyCatalogues(*RootClass))
	{
		for (const FAnimationValidationRuleEntry& Rule : Compiled->Catalogue.Rules)
		{
			if (IsRuleApplicableTo(*Compiled, Rule, *AssetClass))
			{
				Rules.Add(Rule);
			}
		}
	}

	return Rules;
}

TArray<FString> UAnimationValidationTestLibrary::GetRuleCaseNames(UClass* AssetClass)
{
	using namespace UE::AnimationValidation::Tests;

	const FRuleTestFamily* Family = AssetClass ? UAnimationValidationRuleTestBase::FindFamily(*AssetClass) : nullptr;
	if (!Family)
	{
		return {};
	}

	TArray<FString> Names;
	for (const FRuleTestCase& Case : Family->Cases)
	{
		if (Case.ExpectedValidationResult != EExpectedValidationResult::Clean)
		{
			Names.Add(FString::Printf(TEXT("%s.%s"), *Case.RuleId.ToString(), *Case.Label));
		}
	}

	return Names;
}
