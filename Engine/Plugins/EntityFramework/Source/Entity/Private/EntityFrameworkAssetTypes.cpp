// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityFrameworkAssetTypes.h"
#include "EntityPrefab.h"
#include "HAL/IConsoleManager.h"
#include "Misc/StringBuilder.h"
#include "Misc/StringOutputDevice.h"
#include "SceneGraph.entity_prefab.gen.ipp"
#include "uLang/Common/Text/UTF8StringBuilder.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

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

struct EntityPrefabAssetReflection : public ::Verse::AssetReflection::FOverrideImpl, public ::Verse::AssetReflection::FInstancedAssetImpl
{
	EntityPrefabAssetReflection(const FTopLevelAssetPath& InVerseAssetClass, const FTopLevelAssetPath& InUEAssetClass)
		: ::Verse::AssetReflection::FOverrideImpl(InVerseAssetClass, InUEAssetClass)
		, ::Verse::AssetReflection::FInstancedAssetImpl(InVerseAssetClass.GetAssetName().ToString())
	{
		RedirectorType = ERedirectorType::ClassAlias;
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
		bool bHasPrefabMetaData = false;
		if (bEnableVerseEntityConcretePrefabReflection || bEnableVerseEntityPrefabAccessSpecifierReflection)
		{
			FString PrefabMetaDataStr;
			if (Input.Asset.Data.GetTagValue(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve(), PrefabMetaDataStr))
			{
				FStringOutputDevice ErrorPipe;
				const TCHAR* DeserializeResult = FEntityPrefabMetaData::StaticStruct()->ImportText(
					*PrefabMetaDataStr, &PrefabMetaData, nullptr, PPF_None, &ErrorPipe,
					FEntityPrefabMetaData::StaticStruct()->GetName());
				bHasPrefabMetaData = (DeserializeResult != nullptr);
			}
		}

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

			// TODO: Prefabs must remain <final> until SOL-9782 is fixed properly.
			Output.Manifest.AppendFormat("%s%s%s := class%s<final>%s(entity){}\n",
				*Input.Indent,
				Name.AsCString(),
				ReadAccess.AsCString(),
				ConstructAccess.AsCString(),
				*ConcreteSpecifier);
		}
		else
		{
			const uLang::CUTF8String NameAndAccess = Definition.GetNameAndAccessAsString(Input);

			// TODO: Prefabs must remain <final> until SOL-9782 is fixed properly.
			Output.Manifest.AppendFormat("%s%s := class<final>%s(entity){}\n",
				*Input.Indent,
				NameAndAccess.AsCString(),
				*ConcreteSpecifier);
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

