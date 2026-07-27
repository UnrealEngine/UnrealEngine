// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFPluginMount.h"

#include "Algo/TopologicalSort.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "ModularTestLog.h"
#include "ModuleDescriptor.h"
#include "Modules/ModuleManager.h"
#include "MTFResolverWaterfall.h"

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

	bool AreRequiredPluginsEnabled(const FString& PluginName, FString* OutMissingDependency)
	{
		IPluginManager& PluginManager = IPluginManager::Get();

		TSharedPtr<IPlugin> Plugin = PluginManager.FindPlugin(PluginName);
		if (!Plugin.IsValid())
		{
			return false;
		}

		const FString Platform = FPlatformMisc::GetUBTPlatform();
		const EBuildConfiguration Configuration = FApp::GetBuildConfiguration();
		const EBuildTargetType TargetType = FApp::GetBuildTargetType();

		for (const FPluginReferenceDescriptor& Dep : Plugin->GetDescriptor().Plugins)
		{
			if (!Dep.bEnabled || Dep.bOptional)
			{
				continue;
			}

			// Mirror the engine's own reference gating - a dep not enabled for this platform/config/target is not required here.
			if (!Dep.IsEnabledForPlatform(Platform) || !Dep.IsEnabledForTargetConfiguration(Configuration) || !Dep.IsEnabledForTarget(TargetType))
			{
				continue;
			}

			// ExplicitlyLoaded deps are sibling companions the runner mounts itself, each gated on its own mount.
			TSharedPtr<IPlugin> DepPlugin = PluginManager.FindPlugin(Dep.Name);
			if (DepPlugin.IsValid() && DepPlugin->GetDescriptor().bExplicitlyLoaded)
			{
				continue;
			}

			if (!PluginManager.FindEnabledPlugin(Dep.Name).IsValid())
			{
				if (OutMissingDependency)
				{
					*OutMissingDependency = Dep.Name;
				}

				return false;
			}
		}

		return true;
	}

	bool AreRequiredModulesAvailable(const FString& PluginName, FString* OutMissingModule)
	{
		check(IsInGameThread());

		if (OutMissingModule)
		{
			OutMissingModule->Reset();
		}

		TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
		if (!Plugin.IsValid())
		{
			return false;
		}

		FModuleManager& ModuleManager = FModuleManager::Get();

		static TSet<FString> RegisteredBinariesDirs;
		FString PluginBinariesPath;

		// Modular builds locate plugin modules through the manifest in the plugin's Binaries dir, which is only
		// registered during mount. Register it up front so ModuleExists answers for not-yet-mounted plugins too.
		if (Plugin->GetDescriptor().Modules.Num() > 0)
		{
			PluginBinariesPath = FPaths::Combine(*FPaths::GetPath(Plugin->GetDescriptorFileName()), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory());

			bool bAlreadyRegistered = false;
			RegisteredBinariesDirs.Add(PluginBinariesPath, &bAlreadyRegistered);

			if (!bAlreadyRegistered)
			{
				ModuleManager.AddBinariesDirectory(*PluginBinariesPath, Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project);
			}
		}

		for (const FModuleDescriptor& Module : Plugin->GetDescriptor().Modules)
		{
			if (Module.LoadingPhase == ELoadingPhase::None || !Module.IsLoadedInCurrentConfiguration() || ModuleManager.IsModuleLoaded(Module.Name))
			{
				continue;
			}

			if (!ModuleManager.ModuleExists(*Module.Name.ToString()))
			{
				if (OutMissingModule)
				{
					*OutMissingModule = Module.Name.ToString();
				}

				// Forget the registration so a rebuild of the plugin in this session is rescanned on the next call.
				RegisteredBinariesDirs.Remove(PluginBinariesPath);

				return false;
			}
		}

		return true;
	}

	static TMap<FString, FString> GCompanionSkipReasons;

	void ResetCompanionSkipReasons()
	{
		GCompanionSkipReasons.Reset();
	}

	void RecordCompanionSkipReason(const FString& UnresolvedRef, const FString& Reason)
	{
		GCompanionSkipReasons.Add(UnresolvedRef, Reason);
	}

	bool FindCompanionSkipReason(const FString& UnresolvedRef, FString& OutReason)
	{
		if (const FString* Reason = GCompanionSkipReasons.Find(UnresolvedRef))
		{
			OutReason = *Reason;
			return true;
		}

		return false;
	}

	TMap<FString, FString> GetCompanionSkipReasons()
	{
		return GCompanionSkipReasons;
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
			FString MissingDependency;
			if (!AreRequiredPluginsEnabled(DepName, &MissingDependency))
			{
				UE_LOGF(LogModularTest, Display, "%ls Skipping ExplicitlyLoaded dep '%ls' of '%ls': required plugin '%ls' is not enabled in this process.", InLogContextPrefix, *DepName, *RootPluginName, *MissingDependency);
				continue;
			}

			FString MissingModule;
			if (!AreRequiredModulesAvailable(DepName, &MissingModule))
			{
				UE_LOGF(LogModularTest, Display, "%ls Skipping ExplicitlyLoaded dep '%ls' of '%ls': module '%ls' is not built into this binary.", InLogContextPrefix, *DepName, *RootPluginName, *MissingModule);
				continue;
			}

			UE_LOGF(LogModularTest, Display, "%ls Mounting ExplicitlyLoaded dep '%ls' of '%ls'.", InLogContextPrefix, *DepName, *RootPluginName);
			const bool bDepMounted = PluginManager.MountExplicitlyLoadedPlugin(DepName);
			if (!bDepMounted)
			{
				UE_LOGF(LogModularTest, Error, "%ls Failed to mount ExplicitlyLoaded dep '%ls' of '%ls'.", InLogContextPrefix, *DepName, *RootPluginName);
			}
		}
	}

	void MountTestCompanions(
		const TArray<FModularTestUnresolvedPluginRef>& CompanionNames,
		TFunction<void(TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>>)> OnComplete,
		TFunction<bool()> IsCancelled,
		const TCHAR* InLogContextPrefix)
	{
		if (CompanionNames.IsEmpty())
		{
			OnComplete({});
			return;
		}

		// Run all companions through the resolver waterfall in one batch.
		// Each resolver is responsible for the full loading sequence (dep mounting + plugin mount).
		// Lower-priority resolvers handle inputs not claimed by higher-priority ones.
		const FString LogPrefix(InLogContextPrefix);
		UE::MTF::Private::RunResolverWaterfall<IModularTestResolvedPluginHandle>(
			NSLOCTEXT("ModularTestFramework", "MountTestCompanions.Title", "Resolving Test Plugins"),
			CompanionNames,
			[](IModularTestResolver* R, TConstArrayView<FModularTestUnresolvedPluginRef> Inputs, TFunction<void(TArray<FModularTestResolvedPluginResult>)> Callback)
			{
				R->ResolvePlugins(Inputs, MoveTemp(Callback));
			},
			[RequestedNames = CompanionNames, LogPrefix, OnComplete = MoveTemp(OnComplete)](TArray<FModularTestResolvedPluginResult> PluginResults) mutable
			{
				IPluginManager& PM = IPluginManager::Get();
				TMap<FModularTestUnresolvedPluginRef, TSharedRef<IModularTestResolvedPluginHandle>> LoadedTestCompanions;

				for (FModularTestResolvedPluginResult& Result : PluginResults)
				{
					if (!Result.HandleOrError.HasValue())
					{
						UE_LOGF(LogModularTest, Error, "%ls Resolver returned error for '%ls': %ls", *LogPrefix, *Result.UnresolvedName.ToString(), *Result.HandleOrError.GetError().ToString());
						continue;
					}

					TSharedRef<IModularTestResolvedPluginHandle> Handle = Result.HandleOrError.GetValue();
					const FString& ResolvedName = Handle->GetResolvedName();

					TSharedPtr<IPlugin> Plugin = PM.FindPlugin(ResolvedName);
					if (!Plugin.IsValid() || !Plugin->IsEnabled() || !Plugin->IsMounted())
					{
						UE_LOGF(LogModularTest, Error, "%ls Resolver claimed success for '%ls' (as '%ls') but plugin is not mounted.", *LogPrefix, *Result.UnresolvedName.ToString(), *ResolvedName);
						continue;
					}

					UE_LOGF(LogModularTest, Display, "%ls Successfully loaded TestCompanion '%ls' (as '%ls').", *LogPrefix, *Result.UnresolvedName.ToString(), *ResolvedName);
					LoadedTestCompanions.Add(Result.UnresolvedName, Handle);
				}

				// Log companions that no resolver could handle.
				for (const FModularTestUnresolvedPluginRef& Unresolved : RequestedNames)
				{
					const bool bWasResolved = PluginResults.ContainsByPredicate([&Unresolved](const FModularTestResolvedPluginResult& R) { return R.UnresolvedName == Unresolved; });
					if (bWasResolved)
					{
						continue;
					}

					// A companion a resolver intentionally skipped is expected, not an error; anything unrecorded is a real failure.
					FString SkipReason;
					if (FindCompanionSkipReason(Unresolved.ToString(), SkipReason))
					{
						UE_LOGF(LogModularTest, Display, "%ls Skipping TestCompanion '%ls': %ls.", *LogPrefix, *Unresolved.ToString(), *SkipReason);
						continue;
					}

					UE_LOGF(LogModularTest, Error, "%ls Failed to resolve TestCompanion '%ls'. Ensure the .uplugin exists and ExplicitlyLoaded is true.", *LogPrefix, *Unresolved.ToString());
				}

				if (LoadedTestCompanions.IsEmpty())
				{
					UE_LOGF(LogModularTest, Warning, "%ls No test companion plugins could be loaded.", *LogPrefix);
				}

				OnComplete(MoveTemp(LoadedTestCompanions));
			},
			MoveTemp(IsCancelled));
	}
}
