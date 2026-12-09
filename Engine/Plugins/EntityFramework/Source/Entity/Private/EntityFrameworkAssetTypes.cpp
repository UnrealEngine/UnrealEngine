// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityFrameworkAssetTypes.h"
#include "Engine/Blueprint.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"
#include "Misc/StringOutputDevice.h"
#include "SceneGraph.entity_prefab.gen.ipp"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "uLang/SourceProject/UploadedAtFNVersion.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMPackageTypes.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseClass.h"

namespace verse {

UClass* entity_prefab::GetAssetStaticClass() const
{
	return UEntityPrefab::StaticClass();
}

namespace EntityPrefabAssetReflection {

bool bEnableVerseEntityPrefabAssetReflection = true;
FAutoConsoleVariableRef CVarEnableVerseEntityPrefabAssetReflection(
	TEXT("Valkyrie.EnableVerseEntityPrefabAssetReflection"),
	bEnableVerseEntityPrefabAssetReflection,
	TEXT("Reflect entity prefab instances in asset digest (true/false)")
);

bool bEnableVerseEntityConcretePrefabReflection = true;
FAutoConsoleVariableRef CVarEnableVerseEntityConcretePrefabReflection(
	TEXT("Entity.EnableConcreteEntityPrefabs"),
	bEnableVerseEntityConcretePrefabReflection,
	TEXT("Whether to enable marking concrete entity prefabs as <concrete>.")
);

#if WITH_VERSE_COMPILER

bool bEnableVerseEntityPrefabAccessSpecifierReflection = true;
FAutoConsoleVariableRef CVarEnableVerseEntityPrefabAccessSpecifierReflection(
	TEXT("Entity.EnableVerseEntityPrefabAccessSpecifierReflection"),
	bEnableVerseEntityPrefabAccessSpecifierReflection,
	TEXT("When enabled, emits the UEntityPrefab ReadAccess/ConstructAccess UPROPERTYs as Verse "
	     "access specifiers (<public>, <scoped{...}>, etc.) in the prefab's digest stub. "
	     "Specifiers fall back to legacy implementation when either or both are Unspecified.")
);

bool bEnableVerseEntityPrefabSuperClassReflection = true;
FAutoConsoleVariableRef CVarEnableVerseEntityPrefabSuperClassReflection(
	TEXT("Entity.EnableVerseEntityPrefabSuperClassReflection"),
	bEnableVerseEntityPrefabSuperClassReflection,
	TEXT("When enabled, emits the prefab's real editor-defined superclass when reflecting to verse.")
);

static FString FormatAccessSpecifier(const FVerseAccessSpecifier& Spec)
{
	if (!Spec.GetAccess())
	{
		return FString();
	}

	switch (Spec.GetAccess().GetValue())
	{
	case EVerseAccessLevel::Public:
		return TEXT("<public>");
	case EVerseAccessLevel::Protected:
		return TEXT("<protected>");
	case EVerseAccessLevel::Internal:
		return TEXT("<internal>");
	case EVerseAccessLevel::Private:
		return TEXT("<private>");
	case EVerseAccessLevel::EpicInternal:
		return TEXT("<epic_internal>");
	case EVerseAccessLevel::Scoped:
	{
		TConstArrayView<FString> Scopes = Spec.GetAccessScopes();
		if (Scopes.IsEmpty())
		{
			return FString();
		}
		// Sort a local copy so the emitted scopes is byte-identical across runs
		// The digest text feeds downstream caches (digest + manifest) which affects
		// asset thumbprint
		TArray<FString, TInlineAllocator<8>> SortedScopes;
		SortedScopes.Reserve(Scopes.Num());
		for (const FString& Scope : Scopes)
		{
			SortedScopes.Add(Scope);
		}
		SortedScopes.Sort();
		TStringBuilder<256> Builder;
		Builder.Append(TEXT("<scoped{"));
		for (int32 i = 0; i < SortedScopes.Num(); ++i)
		{
			if (i > 0)
			{
				Builder.Append(TEXT(","));
			}
			Builder.Append(SortedScopes[i]);
		}
		Builder.Append(TEXT("}>"));
		return FString(Builder.ToString());
	}
	default:
		return FString();
	}
}

struct FSuperClassVerseInfo
{
	FString QualifiedPath;
	FString ClassName;
	FString VersePackage;
};

static bool TryGetVniSuperClassVerseInfo(const FString& ClassObjectPath, FName VersePackageName, FSuperClassVerseInfo& OutInfo)
{
	const UVerseClass* SuperClass = FindObject<UVerseClass>(nullptr, *ClassObjectPath);
	if (!SuperClass || SuperClass->MangledPackageVersePath.IsNone() || SuperClass->PackageRelativeVersePath.IsEmpty())
	{
		return false;
	}

	const FString PackageVersePath = ::Verse::Names::Private::UnmangleCasedName(SuperClass->MangledPackageVersePath);
	const FStringView ModulePath = FPathViews::GetPath(SuperClass->PackageRelativeVersePath);
	OutInfo.QualifiedPath = ModulePath.IsEmpty() ? PackageVersePath : PackageVersePath / FString(ModulePath);
	OutInfo.ClassName = FString(FPathViews::GetPathLeaf(SuperClass->PackageRelativeVersePath));
	OutInfo.VersePackage = VersePackageName.ToString();
	return true;
}

static bool TryGetContentSuperClassVerseInfo(FStringView PackageName, FStringView ClassName, FName VersePackageName, FSuperClassVerseInfo& OutInfo)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPluginFromPath(FString(PackageName));
	if (!Plugin || Plugin->GetVersePath().IsEmpty())
	{
		return false;
	}

	// Content classes are named by their package-relative scope path with '-' between segments, so swapping
	// the separator gives the same shape as UVerseClass::PackageRelativeVersePath
	const FString RelativePath = FString(ClassName).Replace(TEXT("-"), TEXT("/"));
	const FStringView ModulePath = FPathViews::GetPath(RelativePath);
	OutInfo.QualifiedPath = ModulePath.IsEmpty() ? Plugin->GetVersePath() : Plugin->GetVersePath() / FString(ModulePath);
	OutInfo.ClassName = FString(FPathViews::GetPathLeaf(RelativePath));
	OutInfo.VersePackage = VersePackageName.ToString();
	return true;
}

static bool TryGetPrefabSuperClassVerseInfo(FStringView PackageName, FStringView AssetName, FSuperClassVerseInfo& OutInfo)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPluginFromPath(FString(PackageName));
	if (!Plugin || Plugin->GetVersePath().IsEmpty())
	{
		return false;
	}

	const FStringView RelativeDirectory = FPathViews::GetPath(PackageName.RightChop(Plugin->GetMountedAssetPath().Len()));
	OutInfo.QualifiedPath = RelativeDirectory.IsEmpty() ? Plugin->GetVersePath() : Plugin->GetVersePath() / FString(RelativeDirectory);
	OutInfo.ClassName = FString(AssetName);
	OutInfo.VersePackage = FString(::Verse::Names::GetVersePackageNameForAssets(FStringView(Plugin->GetName())));
	return true;
}

static bool TryGetSuperClassVerseInfoFromParentClassTag(const FString& ParentClassExportTextPath, FSuperClassVerseInfo& OutInfo)
{
	// Most prefabs derive directly from entity, early out if so
	static const FString EntityClassExportTextPath = FObjectPropertyBase::GetExportPath(verse::entity::StaticClass());
	if (ParentClassExportTextPath == EntityClassExportTextPath)
	{
		return false;
	}

	const FString ParentClassObjectPath = FPackageName::ExportTextPathToObjectPath(ParentClassExportTextPath);
	const FTopLevelAssetPath ParentClassPath(ParentClassObjectPath);
	if (!ParentClassPath.IsValid())
	{
		return false;
	}

	const FNameBuilder PackageName(ParentClassPath.GetPackageName());
	const FNameBuilder ClassName(ParentClassPath.GetAssetName());
	EVersePackageType ParentPackageType = EVersePackageType::Content;
	const FName VersePackageName = ::Verse::FPackageName::GetVersePackageNameFromUPackagePath(ParentClassPath.GetPackageName(), &ParentPackageType);
	if (!VersePackageName.IsNone())
	{
		switch (ParentPackageType)
		{
		case EVersePackageType::VNI:
			return TryGetVniSuperClassVerseInfo(ParentClassObjectPath, VersePackageName, OutInfo);
		case EVersePackageType::Content:
			return TryGetContentSuperClassVerseInfo(PackageName.ToView(), ClassName.ToView(), VersePackageName, OutInfo);
		default:
			return false;
		}
	}

	// Anything outside a Verse UPackage is a Blueprint generated class, i.e. another prefab
	FStringView PrefabAssetName = ClassName.ToView();
	if (!PrefabAssetName.EndsWith(TEXT("_C"), ESearchCase::CaseSensitive))
	{
		return false;
	}
	PrefabAssetName.LeftChopInline(2);

	return TryGetPrefabSuperClassVerseInfo(PackageName.ToView(), PrefabAssetName, OutInfo);
}

struct EntityPrefabAssetReflection : public ::Verse::AssetReflection::FOverrideImpl, public ::Verse::AssetReflection::FInstancedAssetImpl
{
	EntityPrefabAssetReflection(const FTopLevelAssetPath& InVerseAssetClass, const FTopLevelAssetPath& InUEAssetClass)
		: ::Verse::AssetReflection::FOverrideImpl(InVerseAssetClass, InUEAssetClass)
		, ::Verse::AssetReflection::FInstancedAssetImpl(InVerseAssetClass.GetAssetName().ToString())
	{
	}

	virtual FString GetAssetObjectPath(const FAssetData& AssetData) const override { return AssetData.GetObjectPathString(); }
	virtual FString GetAssetName(const FAssetData& AssetData) const override { return AssetData.AssetName.ToString() + TEXT("_asset"); }

	virtual bool CanAccessInstancedAsset(const FInstancedAssetQueryInput& Input) const override
	{
		return bEnableVerseEntityPrefabAssetReflection; // internal for now
	}

	void ReflectInstancedAsset(FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input, const FDefinition& Definition) const
	{
		FEntityPrefabMetaData PrefabMetaData;
		const bool bHasPrefabMetaData = (bEnableVerseEntityConcretePrefabReflection || bEnableVerseEntityPrefabAccessSpecifierReflection)
			&& FEntityPrefabMetaData::TryReadFromAssetData(Input.Asset.Data, PrefabMetaData);

		// In the absence of the appropriate metadata, default to old behavior of not marking prefabs as concrete
		const bool bIsConcrete = bEnableVerseEntityConcretePrefabReflection
			&& bHasPrefabMetaData
			&& PrefabMetaData.bIsConcrete;

		// User-authored access specifiers override the previous derived access specifiers
		// and inject a construct access specifier on the class type. For backwards compaitibility reasons
		// only use the user authored access specifiers if both are not Unspecified. 
		// Older assets that predate these fields deserialize the FVerseAccessSpecifiers to Unspecified by default.
		const bool bHasReadAccessOverride = bEnableVerseEntityPrefabAccessSpecifierReflection
			&& bHasPrefabMetaData
			&& PrefabMetaData.ReadAccess.GetAccess();
		const bool bHasConstructAccessOverride = bEnableVerseEntityPrefabAccessSpecifierReflection
			&& bHasPrefabMetaData
			&& PrefabMetaData.ConstructAccess.GetAccess();

		uLang::CUTF8String SuperClassString = "entity";
		FSuperClassVerseInfo SuperClassInfo;
		bool bHasSuperClassOverride = false;
		if (bEnableVerseEntityPrefabSuperClassReflection && VerseFN::UploadedAtFNVersion::AssetModulesDefaultToProjectScope(Input.VerseUploadedAtFNVersion))
		{
			FString ParentClassPath;
			if (Input.Asset.Data.GetTagValue(FBlueprintTags::ParentClassPath, ParentClassPath))
			{
				bHasSuperClassOverride = TryGetSuperClassVerseInfoFromParentClassTag(ParentClassPath, SuperClassInfo);
			}
		}

		if (bHasSuperClassOverride)
		{
			Output.DependencyPackages.Add(FULangConversionUtils::FStringToULangStr(SuperClassInfo.VersePackage));
			Output.UsingPaths.Add(FULangConversionUtils::FStringToULangStr(SuperClassInfo.QualifiedPath));

			SuperClassString = uLang::CUTF8String("(%s:)%s", *FULangConversionUtils::FStringToULangStr(SuperClassInfo.QualifiedPath), *FULangConversionUtils::FStringToULangStr(SuperClassInfo.ClassName));
		}

		Output.UsingPaths.Add("/Verse.org/Native"); // For import_as

		uLang::CUTF8String ConcreteSpecifier = bIsConcrete ? "<concrete>" : "";

		FString ClassImport = Input.Asset.Data.GetObjectPathString() + TEXT("_C");

		Output.Manifest.AppendFormat("%s@import_as(\"%s\")\n",
			*Input.Indent,
			TCHAR_TO_UTF8(*ClassImport));

		// The prefab presave writes both UPROPERTYs atomically, so we emit user-authored specifiers only when both halves
		// are present. Otherwise fall back to the package's default scope on the name and
		// emit no construct-access specifier.
		if (bHasReadAccessOverride && bHasConstructAccessOverride)
		{
			const uLang::CUTF8String Name(TCHAR_TO_UTF8(*Definition.Name));
			const uLang::CUTF8String ReadAccess(TCHAR_TO_UTF8(*FormatAccessSpecifier(PrefabMetaData.ReadAccess)));
			const uLang::CUTF8String ConstructAccess(TCHAR_TO_UTF8(*FormatAccessSpecifier(PrefabMetaData.ConstructAccess)));

			Output.Manifest.AppendFormat("%s%s%s := class%s%s(%s){}\n",
				*Input.Indent,
				Name.AsCString(),
				ReadAccess.AsCString(),
				ConstructAccess.AsCString(),
				*ConcreteSpecifier,
				SuperClassString.AsCString());
		}
		else
		{
			const uLang::CUTF8String NameAndAccess = Definition.GetNameAndAccessAsString(Input);

			Output.Manifest.AppendFormat("%s%s := class%s(%s){}\n",
				*Input.Indent,
				NameAndAccess.AsCString(),
				*ConcreteSpecifier,
				SuperClassString.AsCString());
		}

		Output.ClassImports.Add(FSoftObjectPath(ClassImport));
	}

	virtual void QueryInstancedAsset(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override
	{
		Output.AddFragment(
			FDefinition { .Name = Input.Asset.Data.AssetName.ToString(), .AccessLevel = Input.Asset.GetAccessLevel()},
			[this](FInstancedAssetReflectionOutput& Output, const FInstancedAssetReflectionInput& Input)
			{
				check(Input.Definitions.Num() == 1);
				const FDefinition& Definition = Input.Definitions[0];
				ReflectInstancedAsset(Output, Input, Definition);
			});

		Output.AddMakeAssetFragment(Input);
	}

	virtual void AddRedirectorFragments(FInstancedAssetQueryOutput& Output, const FInstancedAssetQueryInput& Input) const override
	{
		Output.AddRedirectorAliasFragment();

		if (VerseFN::UploadedAtFNVersion::EnableAdditionalRedirectorAliases(Input.VerseUploadedAtFNVersion))
		{
			Output.AddAssetRedirectorAliasFragment();
		}
	}
};

::Verse::AssetReflection::FRegistrar Registrar;
#endif

void Register()
{
#if WITH_VERSE_COMPILER
	TSharedRef<EntityPrefabAssetReflection> AssetReflectionOverride = MakeShared<EntityPrefabAssetReflection>(
		entity_prefab::StaticClass()->GetStructPathName(), 
		UEntityPrefab::StaticClass()->GetStructPathName());

	Registrar
		.RegisterOverrides(
		{
			AssetReflectionOverride,
		})
		.RegisterInstancedAssets(
		{
			AssetReflectionOverride,
		});

#endif
}

void Unregister()
{
#if WITH_VERSE_COMPILER
	Registrar.Unregister();
#endif
}

}

}

