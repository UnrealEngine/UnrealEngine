// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/PluginManifestBaker.h"

#include "Algo/Sort.h"
#include "Interfaces/IPluginManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

#if WITH_EDITOR

namespace UE::ToolsetRegistry
{

UToolsetRegistryManifest* GetOrBakeManifestForPlugin(FName PluginName)
{
	// Per-plugin cache of unfiltered manifests. The cook splitter uses this to avoid
	// re-baking a manifest during cook.
	static TMap<FName, TStrongObjectPtr<UToolsetRegistryManifest>> Cache;

	if (const TStrongObjectPtr<UToolsetRegistryManifest>* Cached = Cache.Find(PluginName))
	{
		return Cached->Get();
	}
	UToolsetRegistryManifest* Manifest = BakeManifestForPlugin(PluginName, GetTransientPackage());
	if (Manifest)
	{
		Cache.Add(PluginName, TStrongObjectPtr<UToolsetRegistryManifest>(Manifest));
	}
	return Manifest;
}


UToolsetRegistryManifest* BakeManifestForPlugin(FName PluginName, UObject* Outer)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName.ToString());
	if (!Plugin)
	{
		return nullptr;
	}

	if (!UToolsetRegistry::IsAvailable())
	{
		return nullptr;
	}

	// Classes owned by the plugin live either in its /Script/<Module> packages (C++
	// UCLASS) or under its content mount /<PluginName>/... (Python-generated UClasses,
	// e.g. /EditorToolset/Python/editor_toolset/toolsets/actor_PY).
	TSet<FString> ScriptPackageNames;
	for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
	{
		ScriptPackageNames.Add(FString::Printf(TEXT("/Script/%s"), *Module.Name.ToString()));
	}
	const FString PluginContentPrefix = FString::Printf(TEXT("/%s/"), *PluginName.ToString());

	UToolsetRegistryManifest* Manifest =
		NewObject<UToolsetRegistryManifest>(Outer, NAME_None, RF_Public | RF_Standalone);
	Manifest->PluginName = PluginName;

	struct FToolsetClass
	{
		FString Name;
		UClass* Class = nullptr;
	};
	TArray<FToolsetClass> ToolsetClasses;
	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		UClass* Class = *ClassIt;
		if (!Class->ImplementsInterface(UToolsetProvider::StaticClass()))
		{
			continue;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}
		const FString OuterName = Class->GetOutermost()->GetName();
		const bool bInScriptModule = ScriptPackageNames.Contains(OuterName);
		const bool bInContentMount = OuterName.StartsWith(PluginContentPrefix);
		if (!bInScriptModule && !bInContentMount)
		{
			continue;
		}
		if (!UToolsetRegistry::IsToolsetClassRegistered(Class))
		{
			continue;
		}

		ToolsetClasses.Add({ FFunctionLibraryToolset::GetToolsetClassName(Class), Class });
	}

	// Object iteration order follows each process's object table, and the manifest keeps its insertion order.
	Algo::Sort(ToolsetClasses, [](const FToolsetClass& InLHS, const FToolsetClass& InRHS)
	{
		return FCString::Strcmp(*InLHS.Name, *InRHS.Name) < 0;
	});

	for (const FToolsetClass& ToolsetClass : ToolsetClasses)
	{
		FToolsetManifestEntry Entry = BakeEntryForToolsetClass(ToolsetClass.Class);
		if (Entry.Tools.IsEmpty())
		{
			continue;
		}

		Manifest->Toolsets.Add(FName(*ToolsetClass.Name), MoveTemp(Entry));
	}

	if (Manifest->Toolsets.IsEmpty())
	{
		// Created with RF_Standalone above, so it would survive GC unless we drop the flags.
		Manifest->ClearFlags(RF_Standalone | RF_Public);
		return nullptr;
	}

	return Manifest;
}

} // namespace UE::ToolsetRegistry

#endif // WITH_EDITOR
