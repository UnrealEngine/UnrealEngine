// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnDemandModules.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Set.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "ModuleDescriptor.h"
#include "Modules/ModuleManager.h"
#include "PluginDescriptor.h"
#include "PluginReferenceDescriptor.h"
#include "UnrealConsole.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::UnrealConsole::OnDemandModules
{
	// Modules that failed to load. Never asked for again: a failed load frees the module's DLL, and loading it a second
	// time re-registers its classes, which is fatal.
	static TSet<FName> GFailedModules;

	static bool LoadModuleOnce(FName Module)
	{
		if (FModuleManager::Get().IsModuleLoaded(Module))
		{
			return true;
		}
		if (GFailedModules.Contains(Module))
		{
			return false;
		}
		if (FModuleManager::Get().LoadModule(Module))
		{
			return true;
		}
		GFailedModules.Add(Module);
		return false;
	}

	// Start the runtime modules of the plugins Plugin depends on, recursively, as boot would have before Plugin's own
	// modules: code commonly assumes them up (UGameFeaturesSubsystem::Get() dereferences an engine subsystem that only
	// exists once the GameFeatures module has started). Editor-type modules are left alone: they tend to assume a full
	// editor (RewindDebugger's startup requires LevelEditor already loaded).
	static void LoadPluginDependencyModules(const IPlugin& Plugin, TSet<FString>& Visited)
	{
		for (const FPluginReferenceDescriptor& Dependency : Plugin.GetDescriptor().Plugins)
		{
			// A disabled reference mustn't mark the plugin visited: another plugin may depend on it enabled
			if (!Dependency.bEnabled)
			{
				continue;
			}
			bool bAlreadyVisited = false;
			Visited.Add(Dependency.Name, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				continue;
			}
			if (TSharedPtr<IPlugin> DependencyPlugin = IPluginManager::Get().FindPlugin(Dependency.Name))
			{
				LoadPluginDependencyModules(*DependencyPlugin, Visited);
				for (const FModuleDescriptor& Module : DependencyPlugin->GetDescriptor().Modules)
				{
					const bool bRuntimeModule = Module.Type == EHostType::Runtime || Module.Type == EHostType::RuntimeNoCommandlet || Module.Type == EHostType::RuntimeAndProgram;
					if (bRuntimeModule && Module.IsLoadedInCurrentConfiguration())
					{
						LoadModuleOnce(Module.Name);
					}
				}
			}
		}
	}

	// Editor modules are fair game here, unlike in LoadPluginDependencyModules: this is the module something asked for,
	// and modules that assume a full editor get fixed as they turn up.
	bool StartModule(FName Module, FStringView Reason)
	{
		check(IsInGameThread());

		if (FModuleManager::Get().IsModuleLoaded(Module))
		{
			return true;
		}
		if (GFailedModules.Contains(Module))
		{
			return false;
		}

		if (TSharedPtr<IPlugin> OwnerPlugin = IPluginManager::Get().GetModuleOwnerPlugin(Module))
		{
			const FModuleDescriptor* Descriptor = OwnerPlugin->GetDescriptor().Modules.FindByPredicate([Module](const FModuleDescriptor& Candidate) { return Candidate.Name == Module; });
			if (Descriptor && !Descriptor->IsLoadedInCurrentConfiguration())
			{
				return false;
			}
			TSet<FString> Visited = { OwnerPlugin->GetName() };
			LoadPluginDependencyModules(*OwnerPlugin, Visited);
		}

		if (LoadModuleOnce(Module))
		{
			UE_LOGF(LogUnrealConsole, Display, "Loaded module '%ls' for %.*ls", *Module.ToString(), Reason.Len(), Reason.GetData());
			return true;
		}
		UE_LOGF(LogUnrealConsole, Warning, "Failed to load module '%ls' for %.*ls; not retrying it", *Module.ToString(), Reason.Len(), Reason.GetData());
		return false;
	}

	// Packages whose imports have been looked at. A package's imports only change when it is saved again, and saving
	// in this host only adds imports of modules that are already running.
	static TSet<FName> GCheckedPackages;

	static void StartModulesForPackage(FStringView PackageNameView)
	{
		// Async loads can be requested from any thread, and modules only start on the game thread
		if (!IsInGameThread())
		{
			return;
		}

		// Starting a module can load packages of its own. Their imports are that module's business: its build
		// dependencies are already loaded, and walking from here would start modules inside another module's startup.
		static bool bInWalk = false;
		if (bInWalk)
		{
			return;
		}
		TGuardValue<bool> WalkGuard(bInWalk, true);

		const FName RootPackage(PackageNameView);
		if (GCheckedPackages.Contains(RootPackage) || FPackageName::IsScriptPackage(PackageNameView) || FPackageName::IsMemoryPackage(PackageNameView))
		{
			return;
		}

		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (!AssetRegistry)
		{
			return;
		}

		const double StartTime = FPlatformTime::Seconds();
		int32 NumPackages = 0;
		int32 NumHeaderReads = 0;
		TArray<FName> Pending = { RootPackage };
		TArray<FName> ScriptPackages;
		TArray<FName> Dependencies;
		while (!Pending.IsEmpty())
		{
			const FName Package = Pending.Pop(EAllowShrinking::No);
			bool bAlreadyChecked = false;
			GCheckedPackages.Add(Package, &bAlreadyChecked);
			if (bAlreadyChecked)
			{
				continue;
			}

			++NumPackages;
			FNameBuilder PackageName(Package);
			if (FPackageName::IsScriptPackage(PackageName.ToView()))
			{
				ScriptPackages.Add(Package);
				continue;
			}

			// A package already in memory resolved its imports when it loaded
			if (FPackageName::IsMemoryPackage(PackageName.ToView()) || FindObjectFast<UPackage>(nullptr, Package))
			{
				continue;
			}

			// Only a gathered package has its imports recorded; one the registry has only seen as another package's
			// dependency, or not at all, has its header read now
			if (!AssetRegistry->GetAssetPackageDataCopy(Package).IsSet())
			{
				FString Filename;
				if (!FPackageName::DoesPackageExist(PackageName.ToString(), &Filename))
				{
					continue;
				}
				AssetRegistry->ScanFilesSynchronous({ Filename });
				++NumHeaderReads;
			}

			Dependencies.Reset();
			AssetRegistry->GetDependencies(Package, Dependencies, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
			Pending.Append(Dependencies);
		}

		UE_LOGF(LogUnrealConsole, Verbose, "Checked the imports of %d packages for %.*ls (%d headers read) in %.2fms",
			NumPackages, PackageNameView.Len(), PackageNameView.GetData(), NumHeaderReads, (FPlatformTime::Seconds() - StartTime) * 1000.0);

		// Monolithic builds register every linked module's classes and /Script package at startup, so a present
		// /Script package doesn't mean its module has started; the module's own state is what counts
		TStringBuilder<256> Reason;
		Reason << TEXT("asset ") << PackageNameView;
		for (const FName ScriptPackage : ScriptPackages)
		{
			const FName Module = FPackageName::GetShortFName(ScriptPackage);
			if (!FModuleManager::Get().IsModuleLoaded(Module) && FModuleManager::Get().ModuleExists(*Module.ToString()))
			{
				StartModule(Module, Reason.ToView());
			}
		}
	}

	void StartModulesForPackageLoads()
	{
		const FDelegateHandle SyncHandle = FCoreDelegates::OnSyncLoadPackage.AddLambda([](const FString& PackageName)
		{
			StartModulesForPackage(PackageName);
		});
		const FDelegateHandle AsyncHandle = FCoreDelegates::GetOnAsyncLoadPackage().AddLambda([](FStringView PackageName)
		{
			StartModulesForPackage(PackageName);
		});
		AddShutdownCleanup(TEXT("package load module start"), [SyncHandle, AsyncHandle]()
		{
			FCoreDelegates::OnSyncLoadPackage.Remove(SyncHandle);
			FCoreDelegates::GetOnAsyncLoadPackage().Remove(AsyncHandle);
			GCheckedPackages.Empty();
		});
	}
}
