// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationCatalogueCommandlet.h"

#include "AnimationValidationCatalogue.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"

DEFINE_LOG_CATEGORY_STATIC(LogAnimationValidationCatalogue, Log, All);

namespace UE::AnimationValidation::Catalogue::Private
{

	// Each parent must be a strict superclass, and the chain must end at a root.
	static bool CheckParentChain(const FCompiledCatalogue& Compiled, const UClass& AssetClass)
	{
		const FCompiledCatalogue* Current = &Compiled;
		const UClass* CurrentClass = &AssetClass;
		for (int32 Steps = 0; !Current->Catalogue.ParentCatalogue.IsEmpty(); ++Steps)
		{
			const FCompiledCatalogue* Parent = FindCatalogue(Current->Catalogue.ParentCatalogue);
			if (!Parent)
			{
				UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls: parent catalogue '%ls' is not compiled into the module", *Current->Name, *Current->Catalogue.ParentCatalogue);
				return false;
			}

			const UClass* ParentClass = Parent->GetAssetClass();
			if (!ParentClass)
			{
				UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls: parent catalogue %ls's asset class '%ls' cannot be loaded", *Current->Name, *Parent->Name, *Parent->Catalogue.AssetClass);
				return false;
			}
			if (ParentClass == CurrentClass || !CurrentClass->IsChildOf(ParentClass))
			{
				UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls: asset class %ls is not a strict subclass of parent catalogue %ls's class %ls", *Current->Name, *Current->Catalogue.AssetClass, *Parent->Name, *Parent->Catalogue.AssetClass);
				return false;
			}
			if (Steps >= GetCatalogues().Num())
			{
				UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls: the parent catalogue chain does not terminate", *Compiled.Name);
				return false;
			}

			Current = Parent;
			CurrentClass = ParentClass;
		}

		return true;
	}

	// Check the class hierarchy here because the build cannot verify reflected classes.
	static bool CheckCatalogue(const FCompiledCatalogue& Compiled, const UClass& AssetClass)
	{
		const FString& Name = Compiled.Name;
		const FAnimationValidationCatalogue& Catalogue = Compiled.Catalogue;
		bool bConsistent = CheckParentChain(Compiled, AssetClass);
		const TArray<const UClass*> ConcreteClasses = FindConcreteClasses(AssetClass);

		for (const FAnimationValidationRuleEntry& Rule : Catalogue.Rules)
		{
			for (const FString& ClassPath : Rule.AppliesTo)
			{
				const UClass* ListedClass = FSoftClassPath(ClassPath).TryLoadClass<UObject>();
				if (!ListedClass || !ListedClass->IsChildOf(&AssetClass))
				{
					UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls: rule %ls applies to '%ls', which is not a class under %ls", *Name, *Rule.Id, *ClassPath, *Catalogue.AssetClass);
					bConsistent = false;
				}
			}

			for (const FAnimationValidationRuleExclusion& Exclusion : Rule.NotApplicableTo)
			{
				const UClass* ExcludedClass = FSoftClassPath(Exclusion.AssetClass).TryLoadClass<UObject>();
				if (!ExcludedClass || !ExcludedClass->IsChildOf(&AssetClass))
				{
					UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls: rule %ls excludes '%ls', which is not a class under %ls", *Name, *Rule.Id, *Exclusion.AssetClass, *Catalogue.AssetClass);
					bConsistent = false;
				}
			}

			const bool bAppliesSomewhere = ConcreteClasses.ContainsByPredicate([&Compiled, &Rule](const UClass* Class) { return IsRuleApplicableTo(Compiled, Rule, *Class); });
			if (!bAppliesSomewhere)
			{
				UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls: rule %ls applies to no concrete class", *Name, *Rule.Id);
				bConsistent = false;
			}
		}

		return bConsistent;
	}


	// Compare two (file)strings with normalized line endings.
	static bool IsSameText(const FString& Existing, const FString& Generated)
	{
		return Existing.Replace(TEXT("\r\n"), TEXT("\n")) == Generated.Replace(TEXT("\r\n"), TEXT("\n"));
	}

	static bool WriteOrCheckFile(const FString& FilePath, const FString& Contents, const bool bCheckOnly)
	{
		if (bCheckOnly)
		{
			FString Existing;
			if (!FFileHelper::LoadFileToString(Existing, *FilePath))
			{
				UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls is missing; run the commandlet without -Check to generate it", *FilePath);
				return false;
			}

			if (!IsSameText(Existing, Contents))
			{
				UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls is stale; run the commandlet without -Check to regenerate it", *FilePath);
				return false;
			}

			UE_LOGF(LogAnimationValidationCatalogue, Display, "%ls is up to date", *FilePath);
			return true;
		}

		if (IFileManager::Get().FileExists(*FilePath) && IFileManager::Get().IsReadOnly(*FilePath))
		{
			UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls is read-only; check it out before regenerating", *FilePath);
			return false;
		}

		if (!FFileHelper::SaveStringToFile(Contents, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOGF(LogAnimationValidationCatalogue, Error, "Failed to write %ls", *FilePath);
			return false;
		}

		UE_LOGF(LogAnimationValidationCatalogue, Display, "Wrote %ls", *FilePath);
		return true;
	}
}

UAnimationValidationCatalogueCommandlet::UAnimationValidationCatalogueCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
	ShowErrorCount = true;
}

int32 UAnimationValidationCatalogueCommandlet::Main(const FString& Params)
{
	using namespace UE::AnimationValidation::Catalogue;
	using namespace UE::AnimationValidation::Catalogue::Private;

	FString OnlyCatalogue;
	FParse::Value(*Params, TEXT("Catalogue="), OnlyCatalogue);
	const bool bCheckOnly = FParse::Param(*Params, TEXT("Check"));

	const TConstArrayView<FCompiledCatalogue> Catalogues = GetCatalogues();
	if (Catalogues.IsEmpty())
	{
		UE_LOGF(LogAnimationValidationCatalogue, Display, "No catalogue compiled into the module (none under %ls); nothing to check", *GetCatalogueDirectory());
		return 0;
	}

	int32 NumFailures = 0;
	TArray<const FCompiledCatalogue*> Requested;
	for (const FCompiledCatalogue& Compiled : Catalogues)
	{
		if (OnlyCatalogue.IsEmpty() || Compiled.Name.Equals(OnlyCatalogue, ESearchCase::IgnoreCase))
		{
			Requested.Add(&Compiled);
		}
	}

	if (Requested.IsEmpty())
	{
		UE_LOGF(LogAnimationValidationCatalogue, Error, "No catalogue named %ls is compiled into the module", *OnlyCatalogue);
		return 1;
	}

	for (const FCompiledCatalogue* Compiled : Requested)
	{
		const UClass* AssetClass = Compiled->GetAssetClass();
		if (!AssetClass)
		{
			UE_LOGF(LogAnimationValidationCatalogue, Error, "%ls: asset class '%ls' cannot be loaded", *Compiled->Name, *Compiled->Catalogue.AssetClass);
			++NumFailures;
			continue;
		}

		if (!CheckCatalogue(*Compiled, *AssetClass))
		{
			++NumFailures;
		}

		if (!WriteOrCheckFile(FPaths::Combine(GetCatalogueDirectory(), Compiled->Name + TEXT(".schema.json")), GeneratePropertySchemaJson(*Compiled), bCheckOnly))
		{
			++NumFailures;
		}
	}

	return NumFailures == 0 ? 0 : 1;
}
