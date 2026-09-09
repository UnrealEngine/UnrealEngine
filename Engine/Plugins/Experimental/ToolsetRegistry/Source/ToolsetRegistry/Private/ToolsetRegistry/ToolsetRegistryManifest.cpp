// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetRegistryManifest.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Templates/SharedPointer.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetJsonSchema.h"
#include "ToolsetRegistry/ToolsetManifestPaths.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetRegistryManifest)

namespace UE::ToolsetRegistry
{
	bool IsBakedParamNullable(const UFunction* OwningFunction, FName ParamName)
	{
		check(OwningFunction);
		const UClass* OwningClass = OwningFunction->GetOwnerClass();
		check(OwningClass);

		const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(OwningClass);
		check(!ToolsetName.IsEmpty());

		FToolsetRegistry* Registry = FToolsetRegistry::Get();
		check(Registry);

		const TSharedPtr<FToolset> Toolset = Registry->Find(ToolsetName);
		check(Toolset);

		// Subclasses of FToolset that dispatch UFunctions must override GetManifestEntry; the
		// reference converter's null check assumes a manifest-driven dispatch path.
		const FToolsetManifestEntry* Entry = Toolset->GetManifestEntry();
		check(Entry);

		const FToolsetToolManifestEntry* Tool = Entry->Tools.Find(OwningFunction->GetFName());
		check(Tool);
		return Tool->NullableParams.Contains(ParamName);
	}

	FName GetOwningPluginName(const UPackage* Package)
	{
		if (!Package)
		{
			return NAME_None;
		}
		const FString MountPoint = FPackageName::GetPackageMountPoint(Package->GetName()).ToString();
		if (MountPoint.IsEmpty() || !IPluginManager::Get().FindPlugin(MountPoint).IsValid())
		{
			return NAME_None;
		}
		return FName(*MountPoint);
	}

	FName GetOwningPluginNameForClass(TNotNull<const UClass*> ToolsetClass)
	{
		const FString PackageName = ToolsetClass->GetPackage()->GetName();
		static const FString ScriptPrefix(TEXT("/Script/"));
		if (!PackageName.StartsWith(ScriptPrefix))
		{
			return NAME_None;
		}

		const FName ModuleName(*PackageName.RightChop(ScriptPrefix.Len()));
		for (const TSharedRef<IPlugin>& Candidate : IPluginManager::Get().GetEnabledPlugins())
		{
			if (Candidate->GetDescriptor().Modules.ContainsByPredicate(
				[ModuleName](const FModuleDescriptor& Module) { return Module.Name == ModuleName; }))
			{
				return FName(*Candidate->GetName());
			}
		}
		return NAME_None;
	}

	void FilterEntryToRuntimeCallable(FToolsetManifestEntry& Entry, const FString& ToolsetName)
	{
		TSet<FString> SurvivingFullNames;
		for (auto It = Entry.Tools.CreateIterator(); It; ++It)
		{
			if (!It->Value.bRuntimeCallable)
			{
				It.RemoveCurrent();
				continue;
			}
			SurvivingFullNames.Add(
				FString::Printf(TEXT("%s.%s"), *ToolsetName, *It->Key.ToString()));
		}

		if (!ensureMsgf(!Entry.JsonSchema.IsEmpty(),
			TEXT("Entry for toolset '%s' has empty JsonSchema; skipping schema rewrite"),
			*ToolsetName))
		{
			return;
		}

		// Held by value: the Set below drops Entry's reference, and CatalogTools points into this tree.
		const TSharedPtr<FJsonObject> SchemaObject = Entry.JsonSchema.Get().GetJsonObject();
		const TArray<TSharedPtr<FJsonValue>>* CatalogTools = nullptr;
		if (!ensureMsgf(SchemaObject.IsValid() &&
				SchemaObject->TryGetArrayField(TEXT("tools"), CatalogTools),
			TEXT("Entry for toolset '%s' has malformed JsonSchema (missing 'tools' array); skipping schema rewrite"),
			*ToolsetName))
		{
			return;
		}

		TArray<TSharedPtr<FJsonValue>> Filtered;
		Filtered.Reserve(SurvivingFullNames.Num());
		for (const TSharedPtr<FJsonValue>& ToolValue : *CatalogTools)
		{
			const TSharedPtr<FJsonObject>* ToolObject = nullptr;
			FString CatalogName;
			if (ToolValue.IsValid() &&
				ToolValue->TryGetObject(ToolObject) &&
				(*ToolObject)->TryGetStringField(TEXT("name"), CatalogName) &&
				SurvivingFullNames.Contains(CatalogName))
			{
				Filtered.Add(ToolValue);
			}
		}
		// Copy rather than mutate: Entry is routinely a copy of the manifest asset's entry, and a
		// copy shares its schema, so editing in place would filter the asset's own catalog too.
		const TSharedRef<FJsonObject> FilteredSchema = MakeShared<FJsonObject>(*SchemaObject);
		FilteredSchema->SetArrayField(TEXT("tools"), Filtered);
		Entry.JsonSchema.Set(FToolsetJsonSchema(FilteredSchema));
	}
}
