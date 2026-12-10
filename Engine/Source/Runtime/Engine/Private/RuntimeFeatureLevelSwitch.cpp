// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The console commands that switch feature levels for RFLS.
// Call these from UI settings in a real application.

#include "RHIDefinitions.h"

#if WITH_RUNTIME_FEATURE_LEVEL_SWITCH

#include "DynamicRHI.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "MaterialShared.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "PipelineStateCache.h"
#include "PSOPrecacheMaterial.h"
#include "RenderGraphBuilder.h"
#include "Rendering/NaniteStreamingManager.h"
#include "RenderingThread.h"
#include "RenderTargetPool.h"
#include "RenderUtils.h"
#include "RHIStrings.h"
#include "SceneInterface.h"
#include "ShaderCompiler.h"
#include "Async/TaskGraphInterfaces.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogFeatureLevelSwitch, Log, All);

namespace UE::RuntimeFeatureLevelSwitch
{

static bool DefaultMaterialsHaveResidentMaps(EShaderPlatform InShaderPlatform)
{
	// A default material that doesn't have a complete resident shader map could crash on RFLS switch.
	bool bAnyChecked = false;
	for (int32 Domain = 0; Domain < MD_MAX; ++Domain)
	{
		UMaterial* DefaultMaterial = UMaterial::GetDefaultMaterial((EMaterialDomain)Domain);
		if (!DefaultMaterial)
		{
			continue;
		}
		bAnyChecked = true;
		const FMaterialResource* Resource = DefaultMaterial->GetMaterialResource(InShaderPlatform);
		if (!Resource
			|| Resource->GetGameThreadShaderMap() == nullptr
			|| !Resource->IsGameThreadShaderMapComplete()
			|| Resource->GetShaderPlatform() != InShaderPlatform)
		{
			UE_LOGF(LogFeatureLevelSwitch, Warning, "  default material '%ls' (domain %d) has no complete resident %ls shader map",
				*DefaultMaterial->GetName(), Domain, *LexToString(InShaderPlatform));
			return false;
		}
	}
	UE_CLOGF(!bAnyChecked, LogFeatureLevelSwitch, Warning, "  no default materials were resolvable to verify %ls residency", *LexToString(InShaderPlatform));
	return bAnyChecked;
}

// The console argument naming the primary platform is its feature level name.
static FString GetPrimaryFeatureLevelName()
{
	FString Name;
	GetFeatureLevelName(GMaxRHIFeatureLevel, Name);
	return Name;
}

// ES31 names the secondary platform, the booted feature level names the primary; anything else is SP_NumPlatforms.
static EShaderPlatform ParseTargetPlatform(const FString& Arg)
{
	if (Arg.Equals(TEXT("ES31"), ESearchCase::IgnoreCase) || Arg.Equals(TEXT("ES3_1"), ESearchCase::IgnoreCase))
	{
		return GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1];
	}
	if (Arg.Equals(GetPrimaryFeatureLevelName(), ESearchCase::IgnoreCase))
	{
		return GMaxRHIShaderPlatform;
	}
	return SP_NumPlatforms;
}

// The exact dp.Override value written by RFLS.
static FString GAppliedDeviceProfileOverride;

// Set the device profile to match the feature level via dp.Override for persistence through hotfix updates.
static bool SyncDeviceProfileToPlatform(EShaderPlatform TargetPlatform)
{
	UDeviceProfileManager& DPM = UDeviceProfileManager::Get();
	IConsoleVariable* DeviceProfileOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("dp.Override"));
	if (!DeviceProfileOverrideCVar)
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "  device profile: dp.Override cvar not found; scalability NOT changed");
		return false;
	}

	if (!IsRuntimeFeatureLevelSwitchSecondaryPlatform(TargetPlatform))
	{
		// Unwind the profile if RFLS applied it.
		const FString CurrentOverride = DeviceProfileOverrideCVar->GetString();
		if (!GAppliedDeviceProfileOverride.IsEmpty() && CurrentOverride == GAppliedDeviceProfileOverride)
		{
			// Clear the dp.Override before calling RestoreDefaultDeviceProfile() so GetPlatformDeviceProfileName() returns the normal value.
			DeviceProfileOverrideCVar->Set(TEXT(""), ECVF_SetByConsole);
			DPM.RestoreDefaultDeviceProfile();
			GAppliedDeviceProfileOverride.Reset();
			UE_LOGF(LogFeatureLevelSwitch, Display, "  device profile: cleared dp.Override, restored boot profile (active '%ls')", *DPM.GetActiveDeviceProfileName());
		}
		else
		{
			UE_CLOGF(!CurrentOverride.IsEmpty(), LogFeatureLevelSwitch, Display, "  device profile: dp.Override '%ls' was not applied by the feature-level switch; leaving it untouched", *CurrentOverride);
		}
		return true;
	}

	const FString Active = DPM.GetActiveDeviceProfileName();
	if (Active.Contains(TEXT("_ES31")))
	{
		// Feels like a mobile profile. Let it ride.
		return true;
	}

	// Try to anticipate device profile selector logic for Windows.
	int32 LastUnderscore = INDEX_NONE;
	const bool bEndsInRHISuffix = Active.FindLastChar(TEXT('_'), LastUnderscore)
		&& Active.EndsWith(TEXT("RHI"), ESearchCase::CaseSensitive);
	FString TargetName = bEndsInRHISuffix
		? Active.Left(LastUnderscore) + TEXT("_ES31") + Active.RightChop(LastUnderscore)
		: Active + TEXT("_ES31");

	// A profile can exist without cvars (for example only texture LOD groups), so check for its config section.
	auto HasProfileConfig = [](const FString& ProfileName)
	{
		return GConfig->DoesSectionExist(*FString::Printf(TEXT("%s DeviceProfile"), *ProfileName), GDeviceProfilesIni);
	};

	// Like the platform selectors, fall back from the RHI-specific ES3.1 profile to the general one.
	if (bEndsInRHISuffix && !HasProfileConfig(TargetName))
	{
		TargetName = Active.Left(LastUnderscore) + TEXT("_ES31");
	}

	if (!HasProfileConfig(TargetName))
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "  device profile: ES3.1 sibling '%ls' has no config (not found?); mobile scalability NOT applied", *TargetName);
		return false;
	}

	// Fetch the device profile now that we know it exists.
	UDeviceProfile* const Profile = DPM.FindProfile(TargetName, /*bCreateProfileOnFail*/ true);
	if (!Profile)
	{
		checkNoEntry();
		UE_LOGF(LogFeatureLevelSwitch, Warning, "  device profile: ES3.1 sibling '%ls' not found; mobile scalability NOT applied", *TargetName);
		return false;
	}

	// Profile is good. Set the override and remember that it was RFLS.
	DeviceProfileOverrideCVar->Set(*TargetName, ECVF_SetByConsole);
	GAppliedDeviceProfileOverride = TargetName;
	UE_LOGF(LogFeatureLevelSwitch, Display, "  device profile: dp.Override -> '%ls' (mobile scalability)", *TargetName);
	return true;
}

static void StampRenderedFeatureLevelTelemetry(ERHIFeatureLevel::Type FeatureLevel)
{
	const EShaderPlatform ShaderPlatform = GShaderPlatformForFeatureLevel[FeatureLevel];
	FGenericCrashContext::SetEngineData(TEXT("RenderedFeatureLevel"), LexToString(FeatureLevel));
	CSV_METADATA(TEXT("RHIName"), IsRuntimeFeatureLevelSwitchSecondaryPlatform(ShaderPlatform) ? *(FString(GDynamicRHI->GetName()) + TEXT("_ES31")) : GDynamicRHI->GetName());
	CSV_METADATA(TEXT("RHIFeatureLevel"), *LexToString(FeatureLevel));
	CSV_METADATA(TEXT("ShaderPlatform"), *LexToString(ShaderPlatform));
}

static FDelegateHandle GFreeRenderTargetsAtEndOfFrameHandle;
static uint32 GFreeRenderTargetsScheduledFrame = 0;

// The pool keeps unused targets while under r.RenderTargetPoolMin. The previous feature level's scene depth stays
// referenced by the renderer's scene texture extracts until the next rendered frame replaces them.
static void FreeUnusedRenderTargetsAfterNextFrame()
{
	ENQUEUE_RENDER_COMMAND(RuntimeFeatureLevelSwitchScheduleRenderTargetFree)(
		[](FRHICommandListImmediate&)
		{
			// The switch runs after the current frame's scene render was queued, so the first render at the new level is in the next frame.
			GFreeRenderTargetsScheduledFrame = GFrameNumberRenderThread;
			if (GFreeRenderTargetsAtEndOfFrameHandle.IsValid())
			{
				return;
			}
			GFreeRenderTargetsAtEndOfFrameHandle = FCoreDelegates::OnEndFrameRT.AddLambda([]()
			{
				if (GFrameNumberRenderThread <= GFreeRenderTargetsScheduledFrame)
				{
					return;
				}
				GRenderTargetPool.FreeUnusedResources();
				FCoreDelegates::OnEndFrameRT.Remove(GFreeRenderTargetsAtEndOfFrameHandle);
				GFreeRenderTargetsAtEndOfFrameHandle.Reset();
			});
		});
}

static const FName GNanitePoolSizeSetTag(TEXT("RuntimeFeatureLevelSwitch"));
static bool GIsNanitePoolSizeOverridden = false;

// Releases rendering memory held for the feature level being left.
static void ReleaseInactiveFeatureLevelRenderingMemory(EShaderPlatform TargetPlatform, EShaderPlatform SecondaryPlatform)
{
	// View states are allocated for one shader platform and hold its temporal history; CalcSceneView re-allocates them.
	int32 NumViewStatePlayers = 0;
	if (GEngine != nullptr)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (!World || !World->IsGameWorld())
			{
				continue;
			}
			for (ULocalPlayer* LocalPlayer : GEngine->GetGamePlayers(World))
			{
				if (LocalPlayer)
				{
					LocalPlayer->ReleaseViewStates();
					++NumViewStatePlayers;
				}
			}
		}
	}

	UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Switch: released view states for %d local player(s)", NumViewStatePlayers);

	IConsoleVariable* NanitePoolSizeCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.Streaming.StreamingPoolSize"));
	const IConsoleVariable* NanitePoolResizeCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.Streaming.Debug.StreamingPoolResize"));
	if (!NanitePoolSizeCVar)
	{
		return;
	}

	if (TargetPlatform != SecondaryPlatform)
	{
		if (GIsNanitePoolSizeOverridden)
		{
			// The next SM6 frame's streaming update grows the pool back.
			NanitePoolSizeCVar->Unset(ECVF_SetByCode, GNanitePoolSizeSetTag);
			GIsNanitePoolSizeOverridden = false;
		}
		return;
	}

	if (GIsNanitePoolSizeOverridden)
	{
		return;
	}
	if (NanitePoolResizeCVar && NanitePoolResizeCVar->GetInt() == 0)
	{
		UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Switch: Nanite streaming pool kept; r.Nanite.Streaming.Debug.StreamingPoolResize is 0");
		return;
	}

	// ES3.1 renders no Nanite, so only root pages need to stay resident.
	NanitePoolSizeCVar->Set(0, ECVF_SetByCode, GNanitePoolSizeSetTag);
	GIsNanitePoolSizeOverridden = true;

	// The pool only resizes during a Nanite streaming update, and the ES3.1 renderer never runs one.
	// Renderers begin and end their update within one frame, and the switch runs after FlushRenderingCommands, so none is in progress here.
	ENQUEUE_RENDER_COMMAND(RuntimeFeatureLevelSwitchNaniteStreamingUpdate)(
		[](FRHICommandListImmediate& RHICmdList)
		{
			const uint32 OldMaxStreamingPages = Nanite::GStreamingManager.GetMaxStreamingPages();
			FRDGBuilder GraphBuilder(RHICmdList);
			Nanite::GStreamingManager.BeginAsyncUpdate(GraphBuilder);
			Nanite::GStreamingManager.EndAsyncUpdate(GraphBuilder);
			GraphBuilder.Execute();
			UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Switch: Nanite streaming pool resized from %u to %u streaming pages (%u root pages max)",
				OldMaxStreamingPages, Nanite::GStreamingManager.GetMaxStreamingPages(), Nanite::GStreamingManager.GetMaxRootPages());
		});
}

static void SwitchFeatureLevel(const TArray<FString>& Args, UWorld* InWorld)
{
	if (!AllowRuntimeFeatureLevelSwitch())
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.Switch: unavailable - r.AllowRuntimeFeatureLevelSwitch was not enabled at boot");
		return;
	}
	if (GDynamicRHI == nullptr)
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.Switch: unavailable - no RHI in this process (running with -nullrhi?)");
		return;
	}
	const EShaderPlatform SecondaryPlatform = GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1];
	if (!CanRuntimeFeatureLevelSwitchBetween(GMaxRHIShaderPlatform, SecondaryPlatform))
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.Switch: unavailable - %ls cannot host a switch to %ls", *LexToString(GMaxRHIShaderPlatform), *LexToString(SecondaryPlatform));
		return;
	}

	EShaderPlatform TargetPlatform = SP_NumPlatforms;
	if (Args.Num() == 1)
	{
		TargetPlatform = ParseTargetPlatform(Args[0]);
	}
	if (TargetPlatform == SP_NumPlatforms)
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.Switch: usage: r.FeatureLevel.Switch <ES31|%ls>", *GetPrimaryFeatureLevelName());
		return;
	}
	const ERHIFeatureLevel::Type TargetFeatureLevel = (TargetPlatform == SecondaryPlatform) ? ERHIFeatureLevel::ES3_1 : GMaxRHIFeatureLevel;

	if (TargetPlatform == SecondaryPlatform)
	{
		// Clear GRuntimeFeatureLevelOverride if it doesn't make sense.
		auto ClearStrandedPendingOverride = [SecondaryPlatform]()
		{
			if (GRuntimeFeatureLevelOverride != ERHIFeatureLevel::ES3_1)
			{
				return;
			}
			if (GEngine != nullptr)
			{
				for (const FWorldContext& Context : GEngine->GetWorldContexts())
				{
					const UWorld* ContextWorld = Context.World();
					if (ContextWorld && ContextWorld->Scene && ContextWorld->IsGameWorld()
						&& ContextWorld->Scene->GetShaderPlatform() == SecondaryPlatform)
					{
						// Feature level override is working. Don't clear.
						return;
					}
				}
			}
			UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.Switch: clearing the pending boot feature-level override - the gate failure above means the level cannot be established");
			GRuntimeFeatureLevelOverride = ERHIFeatureLevel::Num;
		};

		if (GGlobalShaderMap[SecondaryPlatform] == nullptr)
		{
			UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.Switch: aborted - no ES3.1 global shader map is resident (was the ES3.1 shader format cooked?)");
			ClearStrandedPendingOverride();
			return;
		}
		if (!DefaultMaterialsHaveResidentMaps(SecondaryPlatform))
		{
			UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.Switch: aborted - a default material has no complete resident ES3.1 shader map (see warning above); default materials are the fallback for all materials and must be valid");
			ClearStrandedPendingOverride();
			return;
		}
	}

	const double StartTime = FPlatformTime::Seconds();
	int32 NumWorldsSwitched = 0;

	// Drain work to ensure it's safe to write GRuntimeFeatureLevelOverride.
	FlushRenderingCommands();

	// Used by LoadMap to initialize at the correct feature level.
	GRuntimeFeatureLevelOverride = TargetFeatureLevel;

	// Collection tasks dispatched before the switch may still hold the inactive platform's shaders; later ones only collect the target.
	WaitForPendingMaterialPSOCollectionTasks();

	StampRenderedFeatureLevelTelemetry(TargetFeatureLevel);

	// Preload the shader code for the target feature level.
	FGraphEventArray ShaderPreloadCompletionEvents;
	const double ShaderPreloadStart = FPlatformTime::Seconds();
	for (TObjectIterator<UMaterialInterface> It; It; ++It)
	{
		// Texture sampling data depends on the active feature level.
		It->RefreshRuntimeFeatureLevelSwitchTextureSamplingInfo();
		It->PreloadRuntimeFeatureLevelSwitchShaderCode(TargetPlatform, ShaderPreloadCompletionEvents);
	}

	// Only the current feature level's uniform expressions stay cached, so refresh the new target before rebuilding draw commands.
	UMaterialInterface::RecacheAllMaterialUniformExpressions(false);
	ENQUEUE_RENDER_COMMAND(UpdateRuntimeFeatureLevelSwitchUniformExpressions)(
		[](FRHICommandListImmediate& RHICmdList)
		{
			FMaterialRenderProxy::UpdateDeferredCachedUniformExpressions(RHICmdList);
		});

	// Wait for rendering to be done before recreating scenes.
	// This does not block the preloads above, which are performed on tasks.
	FlushRenderingCommands();

	const double WorldSwitchStart = FPlatformTime::Seconds();
	if (GEngine != nullptr)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (World && World->Scene && World->Scene->GetShaderPlatform() != TargetPlatform)
			{
				UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Switch: world '%ls' %ls -> %ls",
					*World->GetName(), *LexToString(World->Scene->GetShaderPlatform()), *LexToString(TargetPlatform));
				World->ShaderPlatformChanged(TargetPlatform, /*bShowSlowProgressDialog*/ false);
				++NumWorldsSwitched;
			}
		}
	}

	if (NumWorldsSwitched > 0)
	{
		UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Switch: switched %d world(s) to %ls (feature level %d) in %.2fms (%.2fms since command start)",
			NumWorldsSwitched, *LexToString(TargetPlatform), (int32)TargetFeatureLevel, (FPlatformTime::Seconds() - WorldSwitchStart) * 1000.0, (FPlatformTime::Seconds() - StartTime) * 1000.0);
	}
	else
	{
		UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Switch: all worlds already at %ls", *LexToString(TargetPlatform));
	}

	if (NumWorldsSwitched > 0)
	{
		ReleaseInactiveFeatureLevelRenderingMemory(TargetPlatform, SecondaryPlatform);
	}

	// Release the shaders and preloaded shader code for the feature level no longer being targeted.
	{
		const EShaderPlatform InactivePlatform = (TargetPlatform == SecondaryPlatform) ? GMaxRHIShaderPlatform : SecondaryPlatform;

		// Wait for shader code updates to complete.
		FlushRenderingCommands();

		const double TrimStart = FPlatformTime::Seconds();
		int64 ReleasedBytes = 0;
		for (TObjectIterator<UMaterialInterface> It; It; ++It)
		{
			// Keep default material shader code in case we need to render them as fallbacks.
			const UMaterial* Material = Cast<UMaterial>(*It);
			if (Material && Material->IsDefaultMaterial())
			{
				continue;
			}
			// UI renders at both feature levels: the maximum outside the game viewport, the scene's inside it.
			if (It->IsUIMaterial())
			{
				continue;
			}
			ReleasedBytes += It->ReleaseRuntimeFeatureLevelSwitchShaderCode(InactivePlatform);
		}
		UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Switch: released ~%.1f MB of preloaded shader code for inactive %ls in %.2fms",
			ReleasedBytes / (1024.0 * 1024.0), *LexToString(InactivePlatform), (FPlatformTime::Seconds() - TrimStart) * 1000.0);
	}

	// Precache global shaders for the targeted feature level.
	PrecacheComputePipelineStatesForGlobalShaders(TargetFeatureLevel, nullptr);

	// Finish the shader preloads. If you try to draw without doing this, you may cache missing draws.
	if (ShaderPreloadCompletionEvents.Num() > 0)
	{
		FTaskGraphInterface::Get().WaitUntilTasksComplete(ShaderPreloadCompletionEvents);
	}
	UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Switch: target-platform shader code preload (%d reads) completed %.2fms after kick",
		ShaderPreloadCompletionEvents.Num(), (FPlatformTime::Seconds() - ShaderPreloadStart) * 1000.0);

	if (NumWorldsSwitched > 0)
	{
		FreeUnusedRenderTargetsAfterNextFrame();

		// The RHI keeps reusing the transient heaps the previous feature level grew; drop the free ones so the new one sizes its own.
		// A console command because the transient allocator lives in RHICore, which this module doesn't link.
		if (IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(TEXT("RHI.TransientAllocator.ReleaseFreeHeaps")))
		{
			if (IConsoleCommand* Command = ConsoleObject->AsCommand())
			{
				Command->Execute(TArray<FString>(), nullptr, *GLog);
			}
		}
	}
}

static void FeatureLevelStatus(const TArray<FString>& Args, UWorld* InWorld)
{
	const IConsoleVariable* AllowSwitchCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AllowRuntimeFeatureLevelSwitch"));
	UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.Status: switch %ls (compiled in; cvar %ls, dedicated server %ls)",
		AllowRuntimeFeatureLevelSwitch() ? TEXT("ENABLED") : TEXT("DISABLED"),
		(AllowSwitchCVar && AllowSwitchCVar->GetInt() != 0) ? TEXT("on") : TEXT("off"),
		IsRunningDedicatedServer() ? TEXT("yes") : TEXT("no"));
	const EShaderPlatform SecondaryPlatform = GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1];
	UE_LOGF(LogFeatureLevelSwitch, Display, "  primary platform: %ls, ES3_1 maps to: %ls",
		*LexToString(GMaxRHIShaderPlatform), *LexToString(SecondaryPlatform));
	UE_LOGF(LogFeatureLevelSwitch, Display, "  ES3.1 global shader map resident: %ls", (SecondaryPlatform != SP_NumPlatforms && GGlobalShaderMap[SecondaryPlatform]) ? TEXT("yes") : TEXT("no"));
	UE_LOGF(LogFeatureLevelSwitch, Display, "  newly-loaded-map override platform: %ls",
		GRuntimeFeatureLevelOverride == ERHIFeatureLevel::Num ? TEXT("none (launch default)") : *LexToString(GShaderPlatformForFeatureLevel[GRuntimeFeatureLevelOverride]));

	if (SecondaryPlatform != SP_NumPlatforms)
	{
		for (int32 Domain = 0; Domain < MD_MAX; ++Domain)
		{
			if (UMaterial* DefaultMaterial = UMaterial::GetDefaultMaterial((EMaterialDomain)Domain))
			{
				const FMaterialResource* Resource = DefaultMaterial->GetMaterialResource(SecondaryPlatform);
				UE_LOGF(LogFeatureLevelSwitch, Display, "  default material '%ls' (domain %d): ES3.1 resource %ls, map %ls",
					*DefaultMaterial->GetName(), Domain,
					Resource ? TEXT("present") : TEXT("MISSING"),
					(Resource && Resource->GetGameThreadShaderMap()) ? TEXT("resident") : TEXT("MISSING"));
			}
		}
	}

	// Nothing more to print PreInit.
	if (GEngine == nullptr)
	{
		return;
	}

	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		UWorld* World = Context.World();
		if (World && World->Scene)
		{
			const ERHIFeatureLevel::Type WorldFeatureLevel = World->GetFeatureLevel();
			UE_LOGF(LogFeatureLevelSwitch, Display, "  world '%ls': platform %ls, feature level %d (%ls renderer)",
				*World->GetName(), *LexToString(World->Scene->GetShaderPlatform()), (int32)WorldFeatureLevel,
				WorldFeatureLevel >= ERHIFeatureLevel::SM5 ? TEXT("deferred") : TEXT("mobile"));
		}
	}

	// Optional argument to print a filtered list of material info for debugging.
	if (Args.Num() >= 1)
	{
		const FString& NameFilter = Args[0];
		IConsoleVariable* MatQLCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MaterialQualityLevel"));
		UE_LOGF(LogFeatureLevelSwitch, Display, "  active r.MaterialQualityLevel = %d", MatQLCVar ? MatQLCVar->GetInt() : -1);
		const uint32 GlobalFLMask = UMaterialInterface::GetFeatureLevelsToCompileForAllMaterials();
		UE_LOGF(LogFeatureLevelSwitch, Display, "  GetFeatureLevelsToCompileForAllMaterials() = 0x%x (ES3_1 bit %ls)",
			GlobalFLMask, (GlobalFLMask & (1u << (uint32)ERHIFeatureLevel::ES3_1)) ? TEXT("SET") : TEXT("CLEAR"));
		int32 NumMatched = 0;
		for (TObjectIterator<UMaterialInterface> It; It; ++It)
		{
			if (!It->GetName().Contains(NameFilter, ESearchCase::IgnoreCase))
			{
				continue;
			}
			++NumMatched;
			// Attempt to detect quality level mismatches.
			auto DumpResource = [&It](const FMaterialResource* Resource, const TCHAR* Label)
			{
				// Note: IsRenderingThreadShaderMapComplete is atomic and may not be valid for this game thread logic.
				// gt=yes/rt=no may indicate completeness hasn't propagated if you believe the values though.
				UE_LOGF(LogFeatureLevelSwitch, Display, "  material '%ls' [%ls]: resource %ls, map %ls, complete gt=%ls rt=%ls, resPlatform %ls",
					*It->GetName(), Label,
					Resource ? TEXT("present") : TEXT("MISSING"),
					(Resource && Resource->GetGameThreadShaderMap()) ? TEXT("resident") : TEXT("MISSING"),
					(Resource && Resource->IsGameThreadShaderMapComplete()) ? TEXT("yes") : TEXT("no"),
					(Resource && Resource->IsRenderingThreadShaderMapComplete()) ? TEXT("yes") : TEXT("no"),
					Resource ? *LexToString(Resource->GetShaderPlatform()) : TEXT("-"));
			};
			DumpResource(It->GetMaterialResource(GMaxRHIShaderPlatform), TEXT("primary active-QL"));
			DumpResource(It->GetMaterialResource(GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1]), TEXT("ES3.1 active-QL"));
			for (int32 QL = 0; QL < (int32)EMaterialQualityLevel::Num; ++QL)
			{
				const FMaterialResource* Resource = It->GetMaterialResource(GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1], (EMaterialQualityLevel::Type)QL);
				UE_LOGF(LogFeatureLevelSwitch, Display, "  material '%ls' [ES3.1 QL%d]: resource %ls, map %ls, complete %ls",
					*It->GetName(), QL,
					Resource ? TEXT("present") : TEXT("MISSING"),
					(Resource && Resource->GetGameThreadShaderMap()) ? TEXT("resident") : TEXT("MISSING"),
					(Resource && Resource->IsGameThreadShaderMapComplete()) ? TEXT("yes") : TEXT("no"));
			}
		}
		UE_LOGF(LogFeatureLevelSwitch, Display, "  r.FeatureLevel.Status: matched %d material(s) for '%ls'", NumMatched, *NameFilter);
	}
}

static FAutoConsoleCommandWithWorldAndArgs GFeatureLevelSwitchCmd(
	TEXT("r.FeatureLevel.Switch"),
	TEXT("Switch the rendering feature level of all worlds at runtime without restarting. Usage: r.FeatureLevel.Switch <ES31|SM6>.\n")
	TEXT("Requires r.AllowRuntimeFeatureLevelSwitch=1 at boot and a client cooked with both shader formats.\n")
	TEXT("Does not change scalability/device profile itself - compose with r.FeatureLevel.DeviceProfile (or set sg.* manually) so scalability matches the target path, e.g. so shadows don't flicker through the mobile renderer.\n")
	TEXT("Note: ES3.1 data stays resident after switching back to the primary (by design)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SwitchFeatureLevel));

// Switch the device profile for RFLS. Goes hand-in-hand with changing the feature level via r.FeatureLevel.Switch.
// Uses dp.Override, which persists across hotfixes.
static void SwitchDeviceProfile(const TArray<FString>& Args, UWorld* InWorld)
{
	if (!AllowRuntimeFeatureLevelSwitch())
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.DeviceProfile: unavailable - r.AllowRuntimeFeatureLevelSwitch was not enabled at boot");
		return;
	}
	if (Args.Num() != 1)
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.DeviceProfile usage: r.FeatureLevel.DeviceProfile <ES31|%ls|restore|ProfileName>", *GetPrimaryFeatureLevelName());
		return;
	}

	UDeviceProfileManager& DPM = UDeviceProfileManager::Get();

	const EShaderPlatform SecondaryPlatform = GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1];
	const EShaderPlatform ParsedPlatform = ParseTargetPlatform(Args[0]);
	if (Args[0].Equals(TEXT("restore"), ESearchCase::IgnoreCase) || ParsedPlatform == GMaxRHIShaderPlatform)
	{
		if (!SyncDeviceProfileToPlatform(GMaxRHIShaderPlatform))
		{
			UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.DeviceProfile: %ls restore did not apply scalability (see warning above)", *GetPrimaryFeatureLevelName());
		}
		return;
	}
	if (ParsedPlatform != SP_NumPlatforms && ParsedPlatform == SecondaryPlatform)
	{
		if (!SyncDeviceProfileToPlatform(SecondaryPlatform))
		{
			UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.DeviceProfile: ES31 sync did not apply scalability (see warning above)");
		}
		return;
	}

	FString TargetName = Args[0];

	// FindProfile with bCreateProfileOnFail=false is inadequate because the target config may not be loaded.
	// Calling GatherDeviceProfileCVars first resolves this. The presence of CVars ensures that the profile exists.
	if (UDeviceProfileManager::GatherDeviceProfileCVars(UDeviceProfileManager::FGatherCVarsContext(&TargetName, UDeviceProfileManager::EDeviceProfileMode::DPM_CacheValues)).Num() == 0)
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.DeviceProfile: device profile '%ls' has no config (not found / misspelled?)", *TargetName);
		return;
	}

	// Fetch the device profile now that we know it exists.
	UDeviceProfile* const Profile = DPM.FindProfile(TargetName, /*bCreateProfileOnFail*/ true);
	if (!Profile)
	{
		checkNoEntry();
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.DeviceProfile: device profile '%ls' not found", *TargetName);
		return;
	}

	IConsoleVariable* DeviceProfileOverrideCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("dp.Override"));
	if (!DeviceProfileOverrideCVar)
	{
		UE_LOGF(LogFeatureLevelSwitch, Warning, "r.FeatureLevel.DeviceProfile: dp.Override cvar not found; device profile NOT changed");
		return;
	}

	const double StartTime = FPlatformTime::Seconds();
	DeviceProfileOverrideCVar->Set(*TargetName, ECVF_SetByConsole);
	GAppliedDeviceProfileOverride = TargetName;
	UE_LOGF(LogFeatureLevelSwitch, Display, "r.FeatureLevel.DeviceProfile: dp.Override -> '%ls' in %.2fms (read-only delta cvars stay at boot values)",
		*TargetName, (FPlatformTime::Seconds() - StartTime) * 1000.0);
}

static FAutoConsoleCommandWithWorldAndArgs GDeviceProfileCmd(
	TEXT("r.FeatureLevel.DeviceProfile"),
	TEXT("Apply the ES3.1 device profile as a runtime override, or restore the boot profile. Usage: r.FeatureLevel.DeviceProfile <ES31|SM6|restore|ProfileName>.\n")
	TEXT("Requires r.AllowRuntimeFeatureLevelSwitch=1. Separate from r.FeatureLevel.Switch for now; any read-only cvars in the profile delta stay at their boot values."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SwitchDeviceProfile));

static FAutoConsoleCommandWithWorldAndArgs GFeatureLevelStatusCmd(
	TEXT("r.FeatureLevel.Status"),
	TEXT("Print runtime feature-level switch status: per-world feature levels, secondary-platform residency, and default-material state.\n")
	TEXT("Optional arg: a material name substring (e.g. r.FeatureLevel.Status M_ExampleAlbedo) dumps that material's per-feature-level resource/shader-map state to diagnose default-material fallbacks."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&FeatureLevelStatus));

} // namespace UE::RuntimeFeatureLevelSwitch

ENGINE_API void StampRuntimeFeatureLevelSwitchBootTelemetry()
{
	// Apply telemetry if we have a feature level override at the end of FEngineLoop::Init().
	if (GRuntimeFeatureLevelOverride != ERHIFeatureLevel::Num && GDynamicRHI != nullptr)
	{
		UE::RuntimeFeatureLevelSwitch::StampRenderedFeatureLevelTelemetry(GRuntimeFeatureLevelOverride);
	}
}

// Check for RFLS ES3.1 and not just native ES3.1.
static bool IsDistinctSecondaryPlatformForExitTrim(EShaderPlatform SecondaryPlatform)
{
	return IsRuntimeFeatureLevelSwitchSecondaryPlatform(SecondaryPlatform) && SecondaryPlatform != GMaxRHIShaderPlatform;
}

// Release material shader code early to satisfy shader library group leak detection.
// Note: Must call this function while the rendering thread is still running before ShutdownGlobalShaderMap / FShaderCodeLibrary::Shutdown.
ENGINE_API void TrimRuntimeFeatureLevelSwitchMaterialResidencyForExit()
{
	// Nothing to do if RFLS is disallowed.
	if (!AllowRuntimeFeatureLevelSwitch())
	{
		return;
	}

	// Nothing to do if RFLS is impossible.
	const EShaderPlatform SecondaryPlatform = GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1];
	if (!IsDistinctSecondaryPlatformForExitTrim(SecondaryPlatform))
	{
		return;
	}

	const double StartTime = FPlatformTime::Seconds();

	WaitForPendingMaterialPSOCollectionTasks();
	PipelineStateCache::WaitForAllTasks();
	FlushRenderingCommands();

	const double TrimStart = FPlatformTime::Seconds();
	int64 ReleasedBytes = 0;
	int32 NumMaterials = 0;
	for (TObjectIterator<UMaterialInterface> It; It; ++It)
	{
		++NumMaterials;
		ReleasedBytes += It->ReleaseRuntimeFeatureLevelSwitchShaderCode(SecondaryPlatform);
	}

	FlushRenderingCommands();

	UE_LOGF(LogFeatureLevelSwitch, Display, "FLSwitch: exit trim released ~%.1f MB of ES3.1 material preloads across %d materials in %.2fms (%.2fms incl. drain)",
		ReleasedBytes / (1024.0 * 1024.0), NumMaterials, (FPlatformTime::Seconds() - TrimStart) * 1000.0, (FPlatformTime::Seconds() - StartTime) * 1000.0);
}

// Release the secondary global shader map.
// Note: Must call this function after the rendering thread has stopped, but before FShaderCodeLibrary::Shutdown.
ENGINE_API void ReleaseRuntimeFeatureLevelSwitchGlobalMapForExit()
{
	if (!AllowRuntimeFeatureLevelSwitch())
	{
		return;
	}
	const EShaderPlatform SecondaryPlatform = GShaderPlatformForFeatureLevel[ERHIFeatureLevel::ES3_1];
	if (!IsDistinctSecondaryPlatformForExitTrim(SecondaryPlatform))
	{
		return;
	}
	if (GGlobalShaderMap[SecondaryPlatform] != nullptr)
	{
		GGlobalShaderMap[SecondaryPlatform]->ReleaseAllSections();
		delete GGlobalShaderMap[SecondaryPlatform];
		GGlobalShaderMap[SecondaryPlatform] = nullptr;
		UE_LOGF(LogFeatureLevelSwitch, Display, "FLSwitch: exit released the ES3.1 secondary global shader map");
	}
}

#else // WITH_RUNTIME_FEATURE_LEVEL_SWITCH

ENGINE_API void TrimRuntimeFeatureLevelSwitchMaterialResidencyForExit() {}
ENGINE_API void ReleaseRuntimeFeatureLevelSwitchGlobalMapForExit() {}

#endif // WITH_RUNTIME_FEATURE_LEVEL_SWITCH
