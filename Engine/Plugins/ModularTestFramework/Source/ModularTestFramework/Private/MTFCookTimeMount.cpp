// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "CoreGlobals.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "ModularTestLog.h"
#include "MTFPluginMount.h"
#include "SolarisVerseBuildGate.h"

namespace UE::MTF
{
	static constexpr const TCHAR* CookMountLogPrefix = TEXT("[ModularTest.Cook]");

	// IsTestCompanionPlugin alone is not enough here: it also matches ExplicitlyLoaded MTF-dependent plugins with no
	// VNI to cook. Requiring CanContainVerse too keeps this to plugins that actually publish a VNI package.
	static bool NeedsCookTimeVniMount(const IPlugin& Plugin)
	{
		return Plugin.CanContainVerse()
			&& !Plugin.GetDescriptor().Modules.IsEmpty()
			&& IsTestCompanionPlugin(Plugin);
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

	static bool MountPluginForCook(const FString& PluginName)
	{
		// Some discovered companions have their own dependency that is simply unavailable in this process (e.g. one
		// scoped to a different editor context) - that is routine and permanent, not a problem to report every run.
		const FMTFLoadabilityInfo Loadability = ComputeLoadabilityTier(PluginName);
		if (Loadability.Tier != EMTFLoadabilityTier::MountNow)
		{
			UE_LOGF(LogModularTest, Display, "%ls Skipping '%ls' for this cook: %ls. Its VNI package will not be cooked.", CookMountLogPrefix, *PluginName, *Loadability.ReasonText);
			return false;
		}

		IPluginManager& PluginManager = IPluginManager::Get();

		TSharedPtr<IPlugin> Plugin = PluginManager.FindPlugin(PluginName);
		if (!Plugin.IsValid())
		{
			UE_LOGF(LogModularTest, Warning, "%ls Plugin '%ls' passed loadability but is no longer discoverable; its VNI package will not be cooked.", CookMountLogPrefix, *PluginName);
			return false;
		}

		// Another discovered companion may already have mounted this one as its own dependency; MountExplicitlyLoadedPlugin has no re-mount guard of its own.
		if (Plugin->IsMounted())
		{
			UE_LOGF(LogModularTest, Verbose, "%ls Plugin '%ls' is already mounted; its VNI package is already cooking into this target.", CookMountLogPrefix, *PluginName);
			return false;
		}

		// Genuinely unexpected past this point: ComputeLoadabilityTier already confirmed MountNow above.
		FString BlockingReason;
		if (!MountRequiredPlugins(PluginName, &BlockingReason, CookMountLogPrefix))
		{
			UE_LOGF(LogModularTest, Error, "%ls Cannot mount '%ls' for this cook: %ls. Its VNI package will not be cooked.", CookMountLogPrefix, *PluginName, *BlockingReason);
			return false;
		}

		if (!PluginManager.MountExplicitlyLoadedPlugin(PluginName))
		{
			UE_LOGF(LogModularTest, Error, "%ls Mounting '%ls' for this cook failed; its VNI package will not be cooked.", CookMountLogPrefix, *PluginName);
			return false;
		}

		// MountExplicitlyLoadedPlugin reports success even when a module fails to load; only the module manager knows the truth.
		FString UnloadedModule;
		if (!AreMountedModulesLoaded(PluginName, &UnloadedModule))
		{
			UE_LOGF(LogModularTest, Error, "%ls Plugin '%ls' mounted for this cook, but module '%ls' failed to load; its VNI package will not be cooked.", CookMountLogPrefix, *PluginName, *UnloadedModule);
			return false;
		}

		UE_LOGF(LogModularTest, Display, "%ls Mounted '%ls' so its VNI package cooks into this target.", CookMountLogPrefix, *PluginName);
		return true;
	}

	static bool ShouldSkipCookTimeMount()
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("FastCook")))
		{
			return true;
		}

		if (!IsRunningDLCCookCommandlet())
		{
			return false;
		}

		return FParse::Param(FCommandLine::Get(), TEXT("DlcPluginOnly")) || !FParse::Param(FCommandLine::Get(), TEXT("CookAgainstFixedBase"));
	}

	static void MountPluginsForCook()
	{
		if (!IsRunningCookCommandlet())
		{
			return;
		}

		if (ShouldSkipCookTimeMount())
		{
			UE_LOGF(LogModularTest, Display, "%ls Skipping cook-time mount; this cook does not carry companion Verse.", CookMountLogPrefix);
			return;
		}

		// The cooker only saves a Verse package that is resident under a registered mount point when it sweeps startup packages.
		const TArray<FString> PluginNames = GetCookTimeMountPluginNames();
		UE_LOGF(LogModularTest, Display, "%ls Found %d MTF companion plugin(s) to mount for this cook.", CookMountLogPrefix, PluginNames.Num());

		// Left to itself each mount starts a build scoped to that one plugin, which a cook targeting a different
		// plugin discards; holding the gate defers them all into the single build its release triggers.
		FSolarisVerseBuildHold VerseBuildHold = FSolarisVerseBuildGate::AcquireHold();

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
