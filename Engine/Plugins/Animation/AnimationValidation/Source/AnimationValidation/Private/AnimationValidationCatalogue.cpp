// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimationValidationCatalogue.h"

#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectIterator.h"

namespace UE::AnimationValidation::Catalogue
{
	const UClass* FCompiledCatalogue::GetAssetClass() const
	{
		return FSoftClassPath(Catalogue.AssetClass).TryLoadClass<UObject>();
	}

	const FCompiledCatalogue* FindCatalogue(const FString& Name)
	{
		return GetCatalogues().FindByPredicate([&Name](const FCompiledCatalogue& Compiled) { return Compiled.Name == Name; });
	}

	// Whether the class or one of its ancestors has this path; the catalogue names classes by path so nothing is loaded here
	static bool IsClassOrAncestor(const UClass& Class, const FString& ClassPath)
	{
		for (const UClass* Current = &Class; Current; Current = Current->GetSuperClass())
		{
			if (Current->GetPathName() == ClassPath)
			{
				return true;
			}
		}

		return false;
	}

	bool IsRuleApplicableTo(const FCompiledCatalogue& Compiled, const FAnimationValidationRuleEntry& Rule, const UClass& AssetClass)
	{
		const FAnimationValidationCatalogue& Catalogue = Compiled.Catalogue;
		if (!IsClassOrAncestor(AssetClass, Catalogue.AssetClass))
		{
			return false;
		}
		if (!Catalogue.bAppliesToSubclasses && AssetClass.GetPathName() != Catalogue.AssetClass)
		{
			return false;
		}

		if (!Rule.AppliesTo.IsEmpty())
		{
			const bool bListed = Rule.AppliesTo.ContainsByPredicate([&AssetClass](const FString& ClassPath) { return IsClassOrAncestor(AssetClass, ClassPath); });
			if (!bListed)
			{
				return false;
			}
		}

		return !Rule.NotApplicableTo.ContainsByPredicate([&AssetClass](const FAnimationValidationRuleExclusion& Exclusion) { return IsClassOrAncestor(AssetClass, Exclusion.AssetClass); });
	}

	static int32 GetInheritanceDepth(const UClass& Class)
	{
		int32 Depth = 0;
		for (const UClass* Super = Class.GetSuperClass(); Super; Super = Super->GetSuperClass())
		{
			++Depth;
		}

		return Depth;
	}

	TArray<const UClass*> FindConcreteClasses(const UClass& RootClass)
	{
		TArray<const UClass*> Classes;
		for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
		{
			const UClass* Class = *ClassIt;
			if (Class->IsChildOf(&RootClass) && Class->HasAnyClassFlags(CLASS_Native)
				&& !Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				Classes.Add(Class);
			}
		}

		Classes.Sort([](const UClass& A, const UClass& B)
		{
			const int32 DepthA = GetInheritanceDepth(A);
			const int32 DepthB = GetInheritanceDepth(B);
			return DepthA != DepthB ? DepthA < DepthB : A.GetPathName() < B.GetPathName();
		});

		return Classes;
	}

	namespace Private
	{
		FCompiledCatalogue MakeCompiledCatalogue(const TCHAR* Name, FAnimationValidationCatalogue Catalogue)
		{
			FCompiledCatalogue Compiled;
			Compiled.Name = Name;
			Compiled.Catalogue = MoveTemp(Catalogue);
			return Compiled;
		}
	}
}
