// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFPluginMount.h"

#include "Algo/TopologicalSort.h"
#include "Interfaces/IPluginManager.h"
#include "ModularTestLog.h"

namespace UE::MTF
{
	void TopoSortPlugins(TArray<FString>& InOutNames, const TSet<FString>& AllowedSet, TMap<FString, TSet<FString>>* OutFullDeps)
	{
		IPluginManager& PluginManager = IPluginManager::Get();
		TMap<FString, TArray<FString>> DepGraph;

		for (const FString& Name : InOutNames)
		{
			TArray<FString>& Deps = DepGraph.FindOrAdd(Name);
			TSharedPtr<IPlugin> Plugin = PluginManager.FindPlugin(Name);
			if (!Plugin.IsValid())
			{
				continue;
			}

			TSet<FString>* FullDeps = OutFullDeps ? &OutFullDeps->FindOrAdd(Name) : nullptr;

			for (const FPluginReferenceDescriptor& DepRef : Plugin->GetDescriptor().Plugins)
			{
				if (!DepRef.bEnabled)
				{
					continue;
				}

				if (FullDeps)
				{
					FullDeps->Add(DepRef.Name);
				}

				if (AllowedSet.Contains(DepRef.Name))
				{
					Deps.Add(DepRef.Name);
				}
			}
		}

		TArray<FString> OriginalOrder = InOutNames;
		const bool bSorted = Algo::TopologicalSort(InOutNames,
			[&DepGraph](const FString& Name)
			{
				const TArray<FString>* Deps = DepGraph.Find(Name);
				return Deps ? *Deps : TArray<FString>{};
			});

		if (!bSorted)
		{
			UE_LOGF(LogModularTest, Error, "[MTFPluginMount] Circular dependency detected in plugin graph - using discovery order, names=%ls", *FString::Join(OriginalOrder, TEXT(",")));
			InOutNames = MoveTemp(OriginalOrder);
		}
	}

	void MountExplicitlyLoadedDependencies(const FString& RootPluginName, const TCHAR* InLogContextPrefix)
	{
		IPluginManager& PluginManager = IPluginManager::Get();

		TSet<FString> TransitiveExplicit;
		TArray<FString> Frontier;
		Frontier.Add(RootPluginName);

		TSet<FString> Visited;
		Visited.Add(RootPluginName);

		while (!Frontier.IsEmpty())
		{
			const FString Current = Frontier.Pop();
			TSharedPtr<IPlugin> CurrentPlugin = PluginManager.FindPlugin(Current);
			if (!CurrentPlugin.IsValid())
			{
				continue;
			}

			for (const FPluginReferenceDescriptor& Dep : CurrentPlugin->GetDescriptor().Plugins)
			{
				if (!Dep.bEnabled || Visited.Contains(Dep.Name))
				{
					continue;
				}
				Visited.Add(Dep.Name);

				TSharedPtr<IPlugin> DepPlugin = PluginManager.FindPlugin(Dep.Name);
				if (!DepPlugin.IsValid() || !DepPlugin->GetDescriptor().bExplicitlyLoaded)
				{
					continue;
				}

				Frontier.Add(Dep.Name);
				if (!DepPlugin->IsMounted())
				{
					TransitiveExplicit.Add(Dep.Name);
				}
			}
		}

		if (TransitiveExplicit.IsEmpty())
		{
			return;
		}

		TArray<FString> SortedNames = TransitiveExplicit.Array();
		TopoSortPlugins(SortedNames, TransitiveExplicit);

		for (const FString& DepName : SortedNames)
		{
			UE_LOGF(LogModularTest, Display, "%ls Mounting ExplicitlyLoaded dep '%ls' of '%ls'.", InLogContextPrefix, *DepName, *RootPluginName);
			const bool bDepMounted = PluginManager.MountExplicitlyLoadedPlugin(DepName);
			if (!bDepMounted)
			{
				UE_LOGF(LogModularTest, Error, "%ls Failed to mount ExplicitlyLoaded dep '%ls' of '%ls'.", InLogContextPrefix, *DepName, *RootPluginName);
			}
		}
	}

	void MountTestCompanions(const TArray<FString>& CompanionNames, const TCHAR* InLogContextPrefix)
	{
		IPluginManager& PluginManager = IPluginManager::Get();

		for (const FString& CompanionName : CompanionNames)
		{
			if (CompanionName.IsEmpty())
			{
				continue;
			}

			TSharedPtr<IPlugin> Existing = PluginManager.FindPlugin(CompanionName);
			if (Existing.IsValid() && Existing->IsEnabled() && Existing->IsMounted())
			{
				continue;
			}

			MountExplicitlyLoadedDependencies(CompanionName, InLogContextPrefix);

			const bool bMounted = PluginManager.MountExplicitlyLoadedPlugin(CompanionName);
			if (!bMounted)
			{
				UE_LOGF(LogModularTest, Error, "%ls Companion plugin mount failed '%ls'.", InLogContextPrefix, *CompanionName);
			}
			else
			{
				UE_LOGF(LogModularTest, Display, "%ls Companion plugin mounted '%ls'.", InLogContextPrefix, *CompanionName);
			}
		}
	}
}
