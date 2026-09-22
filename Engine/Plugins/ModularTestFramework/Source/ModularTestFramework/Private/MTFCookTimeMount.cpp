// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "CoreGlobals.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "ModularTestLog.h"
#include "MTFPluginMount.h"

namespace UE::MTF
{
	static constexpr const TCHAR* CookMountLogPrefix = TEXT("[ModularTest.Cook]");

	// IsTestCompanionPlugin alone is not enough here: it also matches ExplicitlyLoaded MTF-dependent plugins with no
	// VNI to cook. Requiring CanContainVerse too keeps this to plugins that actually publish a VNI package.
	static bool NeedsCookTimeVniMount(const IPlugin& Plugin)
	{
		return Plugin.CanContainVerse() && IsTestCompanionPlugin(Plugin);
	}

	static TArray<FString> GetCookTimeMountPluginNames()
	{
		TArray<FString> PluginNames;

		// An MTF companion plugin is ExplicitlyLoaded by design, so it is never part of the normal boot-time enabled set;
		// MountExplicitlyLoadedPlugin itself does not require IsEnabled(), only that the plugin exists and is ExplicitlyLoaded.
		for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
		{
			if (NeedsCookTimeVniMount(*Plugin))
			{
				PluginNames.Add(Plugin->GetName());
			}
		}

		return PluginNames;
	}

	static void MountPluginForCook(const FString& PluginName)
	{
		// Some discovered companions have their own dependency that is simply unavailable in this process (e.g. one
		// scoped to a different editor context) - that is routine and permanent, not a problem to report every run.
		const FMTFLoadabilityInfo Loadability = ComputeLoadabilityTier(PluginName);
		if (Loadability.Tier != EMTFLoadabilityTier::MountNow)
		{
			UE_LOGF(LogModularTest, Verbose, "%ls Skipping '%ls' for this cook: %ls. Its VNI package will not be cooked.", CookMountLogPrefix, *PluginName, *Loadability.ReasonText);
			return;
		}

		IPluginManager& PluginManager = IPluginManager::Get();

		TSharedPtr<IPlugin> Plugin = PluginManager.FindPlugin(PluginName);
		if (!Plugin.IsValid())
		{
			UE_LOGF(LogModularTest, Warning, "%ls Plugin '%ls' passed loadability but is no longer discoverable; its VNI package will not be cooked.", CookMountLogPrefix, *PluginName);
			return;
		}

		// Another discovered companion may already have mounted this one as its own dependency; MountExplicitlyLoadedPlugin has no re-mount guard of its own.
		if (Plugin->IsMounted())
		{
			UE_LOGF(LogModularTest, Verbose, "%ls Plugin '%ls' is already mounted; its VNI package is already cooking into this target.", CookMountLogPrefix, *PluginName);
			return;
		}

		// Genuinely unexpected past this point: ComputeLoadabilityTier already confirmed MountNow above.
		FString BlockingReason;
		if (!MountRequiredPlugins(PluginName, &BlockingReason, CookMountLogPrefix))
		{
			UE_LOGF(LogModularTest, Error, "%ls Cannot mount '%ls' for this cook: %ls. Its VNI package will not be cooked.", CookMountLogPrefix, *PluginName, *BlockingReason);
			return;
		}

		if (!PluginManager.MountExplicitlyLoadedPlugin(PluginName))
		{
			UE_LOGF(LogModularTest, Error, "%ls Mounting '%ls' for this cook failed; its VNI package will not be cooked.", CookMountLogPrefix, *PluginName);
			return;
		}

		// MountExplicitlyLoadedPlugin reports success even when a module fails to load; only the module manager knows the truth.
		FString UnloadedModule;
		if (!AreMountedModulesLoaded(PluginName, &UnloadedModule))
		{
			UE_LOGF(LogModularTest, Error, "%ls Plugin '%ls' mounted for this cook, but module '%ls' failed to load; its VNI package will not be cooked.", CookMountLogPrefix, *PluginName, *UnloadedModule);
			return;
		}

		UE_LOGF(LogModularTest, Display, "%ls Mounted '%ls' so its VNI package cooks into this target.", CookMountLogPrefix, *PluginName);
	}

	static void MountPluginsForCook()
	{
		if (!IsRunningCookCommandlet())
		{
			return;
		}

		// A single-plugin DLC cook or FastCook run only cooks that plugin's own content; the GFP mount observer
		// already covers its dependencies there. A broader DLC cook (no -DlcPluginOnly) still needs this sweep.
		if ((IsRunningDLCCookCommandlet() && FParse::Param(FCommandLine::Get(), TEXT("DlcPluginOnly"))) || FParse::Param(FCommandLine::Get(), TEXT("FastCook")))
		{
			UE_LOGF(LogModularTest, Verbose, "%ls Skipping cook-time mount; this is a narrow (DLC or FastCook) cook.", CookMountLogPrefix);
			return;
		}

		// The cooker only saves a Verse package that is resident under a registered mount point when it sweeps startup packages.
		const TArray<FString> PluginNames = GetCookTimeMountPluginNames();
		UE_LOGF(LogModularTest, Display, "%ls Found %d MTF companion plugin(s) to mount for this cook.", CookMountLogPrefix, PluginNames.Num());

		for (const FString& PluginName : PluginNames)
		{
			MountPluginForCook(PluginName);
		}
	}

	// A commandlet returns out of PreInit before EndOfEngineInit is reached, so the cook is met at its own entry point.
	static FDelayedAutoRegisterHelper GRegisterCookTimeMount(EDelayedRegisterRunPhase::ObjectSystemReady, []()
	{
		FCoreDelegates::OnCommandletPreMain.AddStatic(&MountPluginsForCook);
	});
}

#endif // WITH_EDITOR
