// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectIterator.h"
#include "GridSampleGrassComponent.h"
#include "GridSampleGrassRenderer.h"
#include "GridSampleGrassSceneProxy.h"
#include "ShaderCore.h"

#if WITH_EDITOR
#include "Editor.h"
#endif

static TAutoConsoleVariable<int32> CVarGridSampleGrass(
	TEXT("r.GridSampleGrass"),
	0,
	TEXT("Enables the grid sample grass rendering technique.\n")
	TEXT(" 0: off (default)\n")
	TEXT(" 1: on"),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassQuality(
	TEXT("r.GridSampleGrass.Quality"),
	3,
	TEXT("Quality level for grid sample grass (0=lowest .. 3=highest). Scales grid resolution, ring distances, bin capacities and impostor atlas resolution, and demotes every clump ring one blade-detail step on the lower tiers. Applied live: grass components re-register when it changes."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGridSampleGrassDensityScale(
	TEXT("r.GridSampleGrass.DensityScale"),
	1.0f,
	TEXT("Global density multiplier for grid sample grass instances, 0..1. Values above 1 are clamped: bin capacities are sized for full density, so the scale can only thin."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassDeformation(
	TEXT("r.GridSampleGrass.Deformation"),
	1,
	TEXT("Grass deformation from interactors."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGridSampleGrassDeformationScale(
	TEXT("r.GridSampleGrass.DeformationScale"),
	1.0f,
	TEXT("Multiplier on how far deformation bends the grass (bend reach and height loss). 0 keeps deformed grass upright, 1 = as authored."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGridSampleGrassDeformationRecoverySeconds(
	TEXT("r.GridSampleGrass.DeformationRecoverySeconds"),
	-1.0f,
	TEXT("Overrides how long deformed grass takes to stand back up, in seconds.\n")
	TEXT(" <= 0: use the component's authored RecoverySeconds (default)\n")
	TEXT(" > 0: global override, applied live"),
	ECVF_Scalability | ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<int32> CVarGridSampleGrassForceRing(
	TEXT("r.GridSampleGrass.ForceRing"),
	-1,
	TEXT("Debug: collapse every instance into ONE ring at all distances, instead of picking by distance.\n")
	TEXT(" -1: off, rings picked by distance (default)\n")
	TEXT("  0..3: the INDEX of the ring to use everywhere. What you get is whatever content you authored\n")
	TEXT("        there - Clump at its Clump Lod step, MergedClump or ImpostorCards - so to see merged\n")
	TEXT("        geometry at all distances, pass the index of your MergedClump ring. The ring layout,\n")
	TEXT("        with each ring's Clump Lod, blade count and triangle budget, is logged when a proxy is\n")
	TEXT("        created, at Verbose verbosity on LogGridSampleGrass.\n"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassForceType(
	TEXT("r.GridSampleGrass.ForceType"),
	-1,
	TEXT("Debug: grow ONE grass type everywhere, instead of picking per cell by weight.\n")
	TEXT(" -1: off, types picked by the seed layer (default)\n")
	TEXT("  0..7: the INDEX into Grass Types to use everywhere, clamped to the last type. Placement,\n")
	TEXT("        density and rings are unchanged; only the type choice is overridden, so use it to\n")
	TEXT("        isolate one type while tuning its shape or color.\n"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassDebug(
	TEXT("r.GridSampleGrass.Debug"),
	0,
	TEXT("Debug visualization for grid sample grass.\n")
	TEXT(" 0: off\n")
	TEXT(" 1: tint by ring content (red clump, yellow merged, blue cards), dimmed with ring index\n")
	TEXT(" 2: disable the compute frustum cull - is a disappearance culling or emission?\n")
	TEXT(" 3: seed gridmap + deformation gridmap + impostor atlas overlays at once"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassForceGridmapUpdate(
	TEXT("r.GridSampleGrass.ForceGridmapUpdate"),
	0,
	TEXT("Regenerates the gridmaps and instance buffers every frame, instead of only when the clipmap window moves.\n")
	TEXT(" 0: off, buffers are reused while the camera and deformation are quiet (default)\n")
	TEXT(" 1: seed, deformation and expansion run every frame"),
	ECVF_RenderThreadSafe);
#endif

namespace GridSampleGrassCVars
{
	bool IsEnabled()
	{
		return CVarGridSampleGrass.GetValueOnRenderThread() != 0;
	}

	int32 GetQualityAnyThread()
	{
		return CVarGridSampleGrassQuality.GetValueOnAnyThread();
	}

	float GetDensityScale()
	{
		return FMath::Min(CVarGridSampleGrassDensityScale.GetValueOnRenderThread(), 1.0f);
	}

	bool IsDeformationEnabled()
	{
		return CVarGridSampleGrassDeformation.GetValueOnRenderThread() != 0;
	}

	float GetDeformationScale()
	{
		return CVarGridSampleGrassDeformationScale.GetValueOnRenderThread();
	}

	float GetDeformationRecoverySecondsOverride()
	{
		return CVarGridSampleGrassDeformationRecoverySeconds.GetValueOnRenderThread();
	}

	int32 GetForceRing()
	{
#if !UE_BUILD_SHIPPING
		// AnyThread: the proxy constructor also sizes bins from this on the game thread.
		return CVarGridSampleGrassForceRing.GetValueOnAnyThread();
#else
		return -1;
#endif
	}

	int32 GetForceType()
	{
#if !UE_BUILD_SHIPPING
		return CVarGridSampleGrassForceType.GetValueOnAnyThread();
#else
		return -1;
#endif
	}

	bool IsGridmapUpdateForced()
	{
#if !UE_BUILD_SHIPPING
		return CVarGridSampleGrassForceGridmapUpdate.GetValueOnRenderThread() != 0;
#else
		return false;
#endif
	}

	EGridSampleGrassDebugMode GetDebugMode()
	{
#if !UE_BUILD_SHIPPING
		switch (CVarGridSampleGrassDebug.GetValueOnRenderThread())
		{
		case (int32)EGridSampleGrassDebugMode::LodTint:
			return EGridSampleGrassDebugMode::LodTint;
		case (int32)EGridSampleGrassDebugMode::DisableCull:
			return EGridSampleGrassDebugMode::DisableCull;
		case (int32)EGridSampleGrassDebugMode::AllOverlays:
			return EGridSampleGrassDebugMode::AllOverlays;
		default:
			return EGridSampleGrassDebugMode::Off;
		}
#else
		return EGridSampleGrassDebugMode::Off;
#endif
	}
}

class FGridSampleGrassModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("GridSampleGrass"));
		checkf(Plugin.IsValid(), TEXT("GridSampleGrass plugin descriptor not found; every shader in this module needs the /Plugin/GridSampleGrass mapping."));
		if (Plugin.IsValid())
		{
			AddShaderSourceDirectoryMapping(TEXT("/Plugin/GridSampleGrass"), FPaths::Combine(Plugin->GetBaseDir(), TEXT("Shaders")));
		}
		AppliedQuality = CVarGridSampleGrassQuality.GetValueOnAnyThread();
		CVarGridSampleGrassQuality.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate::CreateRaw(this, &FGridSampleGrassModule::OnQualityChanged));
#if !UE_BUILD_SHIPPING
		AppliedForceRing = CVarGridSampleGrassForceRing.GetValueOnAnyThread();
		CVarGridSampleGrassForceRing.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate::CreateRaw(this, &FGridSampleGrassModule::OnForceRingChanged));
#endif
#if WITH_EDITOR
		// This module loads at PostConfigInit, so GEditor does not exist yet to subscribe to.
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FGridSampleGrassModule::BindPreviewPlatformChanged);
#endif
	}

	virtual void ShutdownModule() override
	{
		CVarGridSampleGrassQuality.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate());
#if !UE_BUILD_SHIPPING
		CVarGridSampleGrassForceRing.AsVariable()->SetOnChangedCallback(FConsoleVariableDelegate());
#endif
#if WITH_EDITOR
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
		if (GEditor)
		{
			GEditor->OnPreviewShaderPlatformChanged().Remove(PreviewPlatformChangedHandle);
		}
#endif
		// Drop the view extension here, not in static destruction after the renderer is gone.
		FGridSampleGrassSceneRegistry::Get().ReleaseViewExtension_GameThread();
	}

private:
	/** Quality is baked into each proxy at creation, so a tier change must recreate them by re-registering. */
	void OnQualityChanged(IConsoleVariable* Variable)
	{
		const int32 NewQuality = Variable->GetInt();
		// Scalability re-applies every tier variable even when unchanged; only a real change is worth a rebuild.
		if (NewQuality == AppliedQuality)
		{
			return;
		}
		AppliedQuality = NewQuality;
		for (UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
		{
			if (Component->IsRegistered())
			{
				Component->ReregisterComponent();
			}
		}
	}

	int32 AppliedQuality = 3;

#if !UE_BUILD_SHIPPING
	/** A forced ring funnels the whole field into one ring's bins, so capacities must be re-derived. */
	void OnForceRingChanged(IConsoleVariable* Variable)
	{
		const int32 NewForceRing = Variable->GetInt();
		if (NewForceRing == AppliedForceRing)
		{
			return;
		}
		AppliedForceRing = NewForceRing;
		for (UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
		{
			if (Component->IsRegistered())
			{
				Component->ReregisterComponent();
			}
		}
	}

	int32 AppliedForceRing = -1;
#endif

#if WITH_EDITOR
	void BindPreviewPlatformChanged()
	{
		if (GEditor)
		{
			PreviewPlatformChangedHandle = GEditor->OnPreviewShaderPlatformChanged().AddRaw(this, &FGridSampleGrassModule::OnPreviewPlatformChanged);
		}
	}

	void OnPreviewPlatformChanged(EShaderPlatform)
	{
		for (UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
		{
			if (Component->IsRegistered())
			{
				Component->ReregisterComponent();
			}
		}
	}

	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle PreviewPlatformChangedHandle;
#endif
};

IMPLEMENT_MODULE(FGridSampleGrassModule, GridSampleGrass)
