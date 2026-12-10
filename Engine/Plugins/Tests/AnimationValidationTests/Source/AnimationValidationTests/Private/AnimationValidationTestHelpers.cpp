// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationTestHelpers.h"

#include "AnimationValidatorBase.h"
#include "AssetRegistry/AssetData.h"
#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "Misc/OutputDeviceRedirector.h"
#include "ModularTest.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogAnimationValidationTests);

namespace UE::AnimationValidation::Tests
{
	using UE::AnimationValidation::Catalogue::FCompiledCatalogue;
	using UE::AnimationValidation::Catalogue::FindCatalogue;
	using UE::AnimationValidation::Catalogue::FindConcreteClasses;
	using UE::AnimationValidation::Catalogue::GetCatalogues;
	using UE::AnimationValidation::Catalogue::IsRuleApplicableTo;

	TArray<FName> GetConcreteClassNames(const UClass& RootClass)
	{
		TArray<FName> Names;
		for (const UClass* Class : FindConcreteClasses(RootClass))
		{
			Names.Add(Class->GetFName());
		}

		return Names;
	}

	const UClass* FindCatalogueClass(const FString& CatalogueName)
	{
		const FCompiledCatalogue* Compiled = FindCatalogue(CatalogueName);
		return Compiled ? Compiled->GetAssetClass() : nullptr;
	}

	TArray<const FCompiledCatalogue*> GetFamilyCatalogues(const UClass& RootClass)
	{
		TArray<const FCompiledCatalogue*> Family;
		for (const FCompiledCatalogue& Compiled : GetCatalogues())
		{
			const UClass* AssetClass = Compiled.GetAssetClass();
			if (AssetClass && (AssetClass->IsChildOf(&RootClass) || RootClass.IsChildOf(AssetClass)))
			{
				Family.Add(&Compiled);
			}
		}

		return Family;
	}

	TArray<FName> GetFamilyCatalogueNames(const FString& RootCatalogue)
	{
		TArray<FName> Names;
		if (const UClass* RootClass = FindCatalogueClass(RootCatalogue))
		{
			for (const FCompiledCatalogue* Compiled : GetFamilyCatalogues(*RootClass))
			{
				Names.Add(FName(*Compiled->Name));
			}
		}

		return Names;
	}

	EMessageSeverity::Type ToMessageSeverity(const EAnimationValidationRuleSeverity Severity)
	{
		switch (Severity)
		{
		case EAnimationValidationRuleSeverity::Error:
			return EMessageSeverity::Error;
		case EAnimationValidationRuleSeverity::Warning:
			return EMessageSeverity::Warning;
		default:
			return EMessageSeverity::Info;
		}
	}

	EAnimationValidationRuleSeverity ToRuleSeverity(const EMessageSeverity::Type Severity)
	{
		switch (Severity)
		{
		case EMessageSeverity::Error:
			return EAnimationValidationRuleSeverity::Error;
		case EMessageSeverity::PerformanceWarning:
		case EMessageSeverity::Warning:
			return EAnimationValidationRuleSeverity::Warning;
		default:
			return EAnimationValidationRuleSeverity::Info;
		}
	}

	bool FCatalogueFamily::Load(UModularTest& Test, const TCHAR* RootName)
	{
		const UClass* RootClass = FindCatalogueClass(RootName);
		if (!RootClass)
		{
			Test.AddError(FString::Printf(TEXT("The %s catalogue is not compiled in or its class does not resolve"), RootName));
			return false;
		}

		Members = GetFamilyCatalogues(*RootClass);
		ConcreteClasses = FindConcreteClasses(*RootClass);

		return true;
	}

	TSet<FName> FCatalogueFamily::GetRuleIds() const
	{
		TSet<FName> Ids;
		for (const FCompiledCatalogue* Member : Members)
		{
			for (const FAnimationValidationRuleEntry& Rule : Member->Catalogue.Rules)
			{
				Ids.Add(FName(*Rule.Id));
			}
		}

		return Ids;
	}

	const FCompiledCatalogue* FCatalogueFamily::FindRule(const FString& RuleId, const FAnimationValidationRuleEntry*& OutRule) const
	{
		for (const FCompiledCatalogue* Member : Members)
		{
			for (const FAnimationValidationRuleEntry& Rule : Member->Catalogue.Rules)
			{
				if (Rule.Id == RuleId)
				{
					OutRule = &Rule;
					return Member;
				}
			}
		}

		OutRule = nullptr;
		return nullptr;
	}

	bool FCatalogueFamily::IsApplicable(const FString& RuleId, const UClass& AssetClass) const
	{
		const FAnimationValidationRuleEntry* Rule = nullptr;
		const FCompiledCatalogue* Owner = FindRule(RuleId, Rule);
		return Owner && IsRuleApplicableTo(*Owner, *Rule, AssetClass);
	}

	const UClass* FCatalogueFamily::FindConcreteClass(const FString& ClassName) const
	{
		const UClass* const* Found = ConcreteClasses.FindByPredicate([&ClassName](const UClass* Class) { return Class->GetName() == ClassName; });
		return Found ? *Found : nullptr;
	}

	TArray<UClass*> FindAcceptingValidatorClasses(const UObject& Asset)
	{
		TArray<UClass*> Classes;
		const UEditorValidatorSubsystem* ValidatorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>() : nullptr;
		if (!ValidatorSubsystem)
		{
			return Classes;
		}

		ValidatorSubsystem->ForEachEnabledValidator([&Asset, &Classes](UEditorValidatorBase* Validator)
		{
			const UAnimationValidatorBase* AnimationValidator = Cast<UAnimationValidatorBase>(Validator);
			if (AnimationValidator && AnimationValidator->AcceptsAsset(Asset))
			{
				Classes.Add(Validator->GetClass());
			}
			return true;
		}, false);

		return Classes;
	}

	UClass* FindFamilyValidatorClass(const UObject& Asset, FString& OutError)
	{
		const TArray<UClass*> Accepting = FindAcceptingValidatorClasses(Asset);
		if (Accepting.Num() == 1)
		{
			OutError.Reset();
			return Accepting[0];
		}

		TArray<FString> Names;
		for (const UClass* Class : Accepting)
		{
			Names.Add(Class->GetName());
		}
		OutError = FString::Printf(TEXT("%s is accepted by %d animation validators (%s); expecting just one to apply"), *Asset.GetPathName(), Accepting.Num(), *FString::Join(Names, TEXT(", ")));

		return nullptr;
	}

	UAnimationValidatorBase* MakeFamilyValidator(UModularTest& Test, UObject& Asset)
	{
		FString Error;
		UClass* ValidatorClass = FindFamilyValidatorClass(Asset, Error);
		if (!ValidatorClass)
		{
			Test.AddError(Error);
			return nullptr;
		}

		return NewObject<UAnimationValidatorBase>(GetTransientPackage(), ValidatorClass);
	}

	void RunValidator(UModularTest& Test, UObject& Asset, FDataValidationContext& OutContext)
	{
		if (UAnimationValidatorBase* Validator = MakeFamilyValidator(Test, Asset))
		{
			Validator->ValidateLoadedAsset(FAssetData(&Asset, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering), &Asset, OutContext);
		}
	}

	FString GetIssueText(const FDataValidationContext::FIssue& Issue)
	{
		if (Issue.Message.IsEmpty() && Issue.TokenizedMessage.IsValid())
		{
			return Issue.TokenizedMessage->ToText().ToString();
		}

		return Issue.Message.ToString();
	}

	bool IsRuleReported(const FDataValidationContext& Context, const TCHAR* RuleId, const TOptional<EMessageSeverity::Type> Severity)
	{
		for (const FDataValidationContext::FIssue& Issue : Context.GetIssues())
		{
			if ((!Severity.IsSet() || Issue.Severity == Severity.GetValue()) && GetIssueText(Issue).Contains(RuleId))
			{
				return true;
			}
		}

		return false;
	}

	FString DescribeIssues(const FDataValidationContext& Context)
	{
		TArray<FString> Lines;
		for (const FDataValidationContext::FIssue& Issue : Context.GetIssues())
		{
			Lines.Add(GetIssueText(Issue));
		}

		return FString::Join(Lines, TEXT(" | "));
	}

	FScopedLogCategoryCapture::FScopedLogCategoryCapture(const FName InCategory)
		: Category(InCategory)
	{
		GLog->AddOutputDevice(&Device);
	}

	FScopedLogCategoryCapture::~FScopedLogCategoryCapture()
	{
		GLog->RemoveOutputDevice(&Device);
	}

	TArray<FString> FScopedLogCategoryCapture::TakeLines()
	{
		GLog->Flush();

		TArray<FBufferedLine> Buffered;
		Device.GetContents(Buffered);

		TArray<FString> Lines;
		for (const FBufferedLine& Line : Buffered)
		{
			if (Line.Category == Category)
			{
				Lines.Add(Line.Data.Get());
			}
		}

		return Lines;
	}
}
