// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationCatalogue.h"

#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ModuleDescriptor.h"
#include "ProjectDescriptor.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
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

	// Whether the class's module ships with the public engine, so the catalogues and schemas describe the same classes
	// whatever project or restricted plugins are loaded
	static bool IsPublicEngineClass(const UClass& Class)
	{
		const FName ModuleName(FPackageName::GetShortName(Class.GetOutermost()->GetFName()));
		if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().GetModuleOwnerPlugin(ModuleName))
		{
			if (Plugin->GetLoadedFrom() != EPluginLoadedFrom::Engine)
			{
				return false;
			}

			// Relative to the engine, so the folders the workspace itself sits in do not count
			FString PluginDir = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
			FPaths::MakePathRelativeTo(PluginDir, *FPaths::ConvertRelativePathToFull(FPaths::EngineDir()));
			return !FPaths::IsRestrictedPath(PluginDir);
		}

		const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
		return !Project || !Project->Modules.ContainsByPredicate([ModuleName](const FModuleDescriptor& Module) { return Module.Name == ModuleName; });
	}

	TArray<const UClass*> FindConcreteClasses(const UClass& RootClass)
	{
		TArray<const UClass*> Classes;
		for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
		{
			const UClass* Class = *ClassIt;
			if (Class->IsChildOf(&RootClass) && Class->HasAnyClassFlags(CLASS_Native)
				&& !Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
				&& IsPublicEngineClass(*Class))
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
