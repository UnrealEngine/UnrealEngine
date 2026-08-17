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
#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/Toolset.h"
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

	TOptional<FToolsetManifestEntry> TryLoadManifestEntryForClass(TNotNull<UClass*> ToolsetClass)
	{
		const FName PluginName = GetOwningPluginNameForClass(ToolsetClass);
		if (PluginName.IsNone())
		{
			return {};
		}

		const FString ManifestObjectPath = GetCookedManifestObjectPath(PluginName);
		UToolsetRegistryManifest* Manifest = LoadObject<UToolsetRegistryManifest>(nullptr, *ManifestObjectPath);
		if (!Manifest)
		{
			return {};
		}

		const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(ToolsetClass);
		const FToolsetManifestEntry* EntryPtr = Manifest->Toolsets.Find(FName(*ToolsetName));
		if (!EntryPtr || EntryPtr->Tools.IsEmpty())
		{
			return {};
		}

		// Copy out: the loaded UToolsetRegistryManifest UAsset isn't rooted by anyone here,
		// so a returned pointer/reference would dangle after GC. The copy is the entry's
		// JsonSchema plus per-tool strings/sets -- non-trivial but paid once per registration.
		return *EntryPtr;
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

		const TSharedPtr<FJsonObject> SchemaObject = Internal::JsonStringToJsonObject(Entry.JsonSchema);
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
		SchemaObject->SetArrayField(TEXT("tools"), Filtered);
		Entry.JsonSchema = Internal::JsonToString(SchemaObject.ToSharedRef());
	}
}
