// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "GridSampleGrassRenderer.h"
#include "GridSampleGrassSceneProxy.h"
#include "ShaderCore.h"

#if WITH_EDITOR
#include "Editor.h"
#include "GridSampleGrassComponent.h"
#include "UObject/UObjectIterator.h"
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
	TEXT("Quality level for grid sample grass (0=lowest .. 3=highest). Scales grid resolution, ring distances, bin capacities and impostor atlas resolution, and demotes every clump ring one blade-detail step on the lower tiers. Read when a component registers and its proxy is created."),
	ECVF_Scalability | ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarGridSampleGrassDensityScale(
	TEXT("r.GridSampleGrass.DensityScale"),
	1.0f,
	TEXT("Global density multiplier for grid sample grass instances."),
	ECVF_RenderThreadSafe);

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

static TAutoConsoleVariable<int32> CVarGridSampleGrassDebug(
	TEXT("r.GridSampleGrass.Debug"),
	0,
	TEXT("Debug visualization for grid sample grass.\n")
	TEXT(" 0: off\n")
	TEXT(" 1: tint by ring content (red clump, yellow merged, blue cards), dimmed with ring index\n")
	TEXT(" 4: disable the compute frustum cull - is a disappearance culling or emission?\n")
	TEXT(" 9: seed gridmap + deformation gridmap + impostor atlas overlays at once"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarGridSampleGrassForceGridmapUpdate(
	TEXT("r.GridSampleGrass.ForceGridmapUpdate"),
	0,
	TEXT("Regenerates the gridmaps and instance buffers every frame, instead of only when the clipmap window moves.\n")
	TEXT(" 0: off, buffers are reused while the camera and deformation are quiet (default)\n")
	TEXT(" 1: seed, deformation and expansion run every frame"),
	ECVF_RenderThreadSafe);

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
		return CVarGridSampleGrassDensityScale.GetValueOnRenderThread();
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
		return CVarGridSampleGrassForceRing.GetValueOnRenderThread();
	}

	bool IsGridmapUpdateForced()
	{
		return CVarGridSampleGrassForceGridmapUpdate.GetValueOnRenderThread() != 0;
	}

	EGridSampleGrassDebugMode GetDebugMode()
	{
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
#if WITH_EDITOR
		// This module loads at PostConfigInit, so GEditor does not exist yet to subscribe to.
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FGridSampleGrassModule::BindPreviewPlatformChanged);
#endif
	}

	virtual void ShutdownModule() override
	{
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

#if WITH_EDITOR
private:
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
