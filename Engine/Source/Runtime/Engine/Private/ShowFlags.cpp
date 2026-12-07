// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ShowFlags.cpp: Show Flag Definitions.
=============================================================================*/

#include "ShowFlags.h"
#include "RenderUtils.h"
#include "HAL/IConsoleManager.h"
#include "ShowFlags/PostProcessShowFlags.h"

UE_IMPLEMENT_MODULAR_SHOW_FLAGS(FPostProcessShowFlags, , SFG_PostProcess, POST_PROCESS_SHOW_FLAGS)

void ApplyViewMode(EViewModeIndex ViewModeIndex, bool bPerspective, FEngineShowFlags& EngineShowFlags)
{
	bool bPostProcessing = true;

	switch(ViewModeIndex)
	{
		case VMI_BrushWireframe:
			bPostProcessing = false;
			break;
		case VMI_Wireframe:
			bPostProcessing = false;
			break;
		case VMI_Unlit:
			bPostProcessing = false;
			break;
		default:
		case VMI_Lit: 
			bPostProcessing = true;
			break;
		case VMI_Lit_DetailLighting:
			bPostProcessing = true;
			break;
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		case VMI_Lit_Wireframe:
			bPostProcessing = true;
			break;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		case VMI_LightingOnly:
			bPostProcessing = true;
			break;
		case VMI_LightComplexity:
			bPostProcessing = false;
			break;
		case VMI_ShaderComplexity:
		case VMI_QuadOverdraw:
		case VMI_ShaderComplexityWithQuadOverdraw:
		case VMI_PrimitiveDistanceAccuracy:
		case VMI_MeshUVDensityAccuracy:
		case VMI_MaterialTextureScaleAccuracy:
		case VMI_RequiredTextureResolution:
		case VMI_SampledTextures:
		case VMI_LODColoration:
		case VMI_HLODColoration:
		case VMI_VisualizeActorColoration:
		case VMI_StreamingTextureDeficit:
		case VMI_StreamingTextureResidency:
		case VMI_StreamingMeshLODDeficit:
		case VMI_StreamingMeshLODResidency:
			bPostProcessing = false;
			break;
		case VMI_StationaryLightOverlap:
			bPostProcessing = false;
			break;
		case VMI_LightmapDensity:
			bPostProcessing = false;
			break;
		case VMI_LitLightmapDensity:
			bPostProcessing = false;
			break;
		case VMI_VisualizeBuffer:
			bPostProcessing = true;
			break;
		case VMI_VisualizeNanite:
			bPostProcessing = true;
			break;
		case VMI_VisualizeLumen:
			bPostProcessing = true;
			break;
		case VMI_VisualizeMegaLights:
			bPostProcessing = true;
			break;
		case VMI_VisualizeSubstrate:
			bPostProcessing = true;
			break;
		case VMI_VisualizeGroom:
			bPostProcessing = true;
			break;
		case VMI_VisualizeVirtualShadowMap:
			bPostProcessing = true;
			break;
		case VMI_VisualizeGPUSkinCache:
			bPostProcessing = false;
			break;
		case VMI_LWCComplexity:
			bPostProcessing = false;
			break;
		case VMI_ReflectionOverride:
			bPostProcessing = true;
			break;
		case VMI_CollisionPawn:
		case VMI_CollisionVisibility:
			bPostProcessing = false;
			break;
		case VMI_RayTracingDebug:
			bPostProcessing = true;
			break;
		case VMI_PathTracing:
			bPostProcessing = true;
			break;
		case VMI_Zebra:
		case VMI_Clay:
		case VMI_FrontBackFace:
		case VMI_RandomColor:
			bPostProcessing = true;
			break;
	}

	// set the EngineShowFlags:

	// Assigning the new state like this ensures we always set the same variables (they depend on the view mode)
	// This is affecting the state of show flags - if the state can be changed by the user as well it should better be done in EngineShowFlagOverride

	EngineShowFlags.SetOverrideDiffuseAndSpecular(ViewModeIndex == VMI_Lit_DetailLighting);
	EngineShowFlags.SetLightingOnlyOverride(ViewModeIndex == VMI_LightingOnly);
	EngineShowFlags.SetReflectionOverride(ViewModeIndex == VMI_ReflectionOverride);
	EngineShowFlags.SetVisualizeBuffer(ViewModeIndex == VMI_VisualizeBuffer);
	EngineShowFlags.SetVisualizeNanite(ViewModeIndex == VMI_VisualizeNanite);
	EngineShowFlags.SetVisualizeLumen(ViewModeIndex == VMI_VisualizeLumen);
	EngineShowFlags.SetVisualizeMegaLights(ViewModeIndex == VMI_VisualizeMegaLights);
	EngineShowFlags.SetVisualizeSubstrate(ViewModeIndex == VMI_VisualizeSubstrate);
	EngineShowFlags.SetVisualizeGroom(ViewModeIndex == VMI_VisualizeGroom);
	EngineShowFlags.SetVisualizeVirtualShadowMap(ViewModeIndex == VMI_VisualizeVirtualShadowMap);
	EngineShowFlags.SetVisualizeVirtualTexture(ViewModeIndex == VMI_VisualizeVirtualTexture);
	EngineShowFlags.SetVisualizeLightCulling(ViewModeIndex == VMI_LightComplexity);
	EngineShowFlags.SetShaderComplexity(ViewModeIndex == VMI_ShaderComplexity || ViewModeIndex == VMI_QuadOverdraw || ViewModeIndex == VMI_ShaderComplexityWithQuadOverdraw);
	EngineShowFlags.SetQuadOverdraw(ViewModeIndex == VMI_QuadOverdraw);
	EngineShowFlags.SetShaderComplexityWithQuadOverdraw(ViewModeIndex == VMI_ShaderComplexityWithQuadOverdraw);
	EngineShowFlags.SetPrimitiveDistanceAccuracy(ViewModeIndex == VMI_PrimitiveDistanceAccuracy);
	EngineShowFlags.SetMeshUVDensityAccuracy(ViewModeIndex == VMI_MeshUVDensityAccuracy);
	EngineShowFlags.SetMaterialTextureScaleAccuracy(ViewModeIndex == VMI_MaterialTextureScaleAccuracy);
	EngineShowFlags.SetRequiredTextureResolution(ViewModeIndex == VMI_RequiredTextureResolution);
	EngineShowFlags.SetSampledTextures(ViewModeIndex == VMI_SampledTextures);
	EngineShowFlags.SetStationaryLightOverlap(ViewModeIndex == VMI_StationaryLightOverlap);
	EngineShowFlags.SetLightMapDensity(ViewModeIndex == VMI_LightmapDensity || ViewModeIndex == VMI_LitLightmapDensity);
	EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetPostProcessing(bPostProcessing);
	EngineShowFlags.SetBSPTriangles(ViewModeIndex != VMI_BrushWireframe && ViewModeIndex != VMI_LitLightmapDensity);
	EngineShowFlags.SetBrushes(ViewModeIndex == VMI_BrushWireframe);
	EngineShowFlags.SetWireframe(ViewModeIndex == VMI_Wireframe || ViewModeIndex == VMI_BrushWireframe);
	EngineShowFlags.SetCollisionPawn(ViewModeIndex == VMI_CollisionPawn);
	EngineShowFlags.SetCollisionVisibility(ViewModeIndex == VMI_CollisionVisibility);
	EngineShowFlags.SetLODColoration(ViewModeIndex == VMI_LODColoration);
	EngineShowFlags.SetHLODColoration(ViewModeIndex == VMI_HLODColoration);
	EngineShowFlags.SetStreamingTextureDeficit(ViewModeIndex == VMI_StreamingTextureDeficit);
	EngineShowFlags.SetStreamingTextureResidency(ViewModeIndex == VMI_StreamingTextureResidency);
	EngineShowFlags.SetStreamingMeshLODDeficit(ViewModeIndex == VMI_StreamingMeshLODDeficit);
	EngineShowFlags.SetStreamingMeshLODResidency(ViewModeIndex == VMI_StreamingMeshLODResidency);
	EngineShowFlags.SetRayTracingDebug(ViewModeIndex == VMI_RayTracingDebug);
	EngineShowFlags.SetPathTracing(ViewModeIndex == VMI_PathTracing);
	EngineShowFlags.SetVisualizeGPUSkinCache(ViewModeIndex == VMI_VisualizeGPUSkinCache);
	EngineShowFlags.SetVisualizeLWCComplexity(ViewModeIndex == VMI_LWCComplexity);
	EngineShowFlags.SetVisualizeShadowCasters(ViewModeIndex == VMI_ShadowCasters);
	EngineShowFlags.SetVisualizeFarShadowCasters(ViewModeIndex == VMI_FarShadowCasters);
	EngineShowFlags.SetActorColoration(ViewModeIndex == VMI_VisualizeActorColoration);
	EngineShowFlags.SetClay(ViewModeIndex == VMI_Clay);
	EngineShowFlags.SetZebra(ViewModeIndex == VMI_Zebra);
	EngineShowFlags.SetFrontBackFace(ViewModeIndex == VMI_FrontBackFace);
	EngineShowFlags.SetRandomColor(ViewModeIndex == VMI_RandomColor);
}

/** Whether the renderer only draws the view mode on screen, with on-screen debug. */
static bool IsOnScreenDebugViewMode(EViewModeIndex ViewModeIndex)
{
	switch (ViewModeIndex)
	{
		case VMI_ShaderComplexity:
		case VMI_QuadOverdraw:
		case VMI_ShaderComplexityWithQuadOverdraw:
		case VMI_LWCComplexity:
		case VMI_PrimitiveDistanceAccuracy:
		case VMI_MeshUVDensityAccuracy:
		case VMI_MaterialTextureScaleAccuracy:
		case VMI_RequiredTextureResolution:
		case VMI_LODColoration:
		case VMI_HLODColoration:
		case VMI_StreamingTextureDeficit:
		case VMI_StreamingTextureResidency:
		case VMI_StreamingMeshLODDeficit:
		case VMI_StreamingMeshLODResidency:
		case VMI_ShadowCasters:
		case VMI_FarShadowCasters:
		case VMI_VisualizeVirtualShadowMap:
		case VMI_VisualizeVirtualTexture:
			return true;
		default:
			return false;
	}
}

bool DisableOnScreenDebugVisualizations(FEngineShowFlags& EngineShowFlags)
{
	bool bAnyEnabled = false;
	auto Disable = [&EngineShowFlags, &bAnyEnabled](uint32 Index)
	{
		bAnyEnabled |= EngineShowFlags.GetSingleFlag(Index);
		EngineShowFlags.SetSingleFlag(Index, false);
	};

	// Debug view modes.
	Disable(FEngineShowFlags::EShowFlag::SF_ShaderComplexity);
	Disable(FEngineShowFlags::EShowFlag::SF_QuadOverdraw);
	Disable(FEngineShowFlags::EShowFlag::SF_ShaderComplexityWithQuadOverdraw);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeLWCComplexity);
	Disable(FEngineShowFlags::EShowFlag::SF_PrimitiveDistanceAccuracy);
	Disable(FEngineShowFlags::EShowFlag::SF_MeshUVDensityAccuracy);
	Disable(FEngineShowFlags::EShowFlag::SF_MaterialTextureScaleAccuracy);
	Disable(FEngineShowFlags::EShowFlag::SF_RequiredTextureResolution);
	Disable(FEngineShowFlags::EShowFlag::SF_LODColoration);
	Disable(FEngineShowFlags::EShowFlag::SF_HLODColoration);
	Disable(FEngineShowFlags::EShowFlag::SF_StreamingTextureDeficit);
	Disable(FEngineShowFlags::EShowFlag::SF_StreamingTextureResidency);
	Disable(FEngineShowFlags::EShowFlag::SF_StreamingMeshLODDeficit);
	Disable(FEngineShowFlags::EShowFlag::SF_StreamingMeshLODResidency);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeShadowCasters);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeFarShadowCasters);

	// Other visualizations.
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeDistanceFieldAO);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeMeshDistanceFields);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeGlobalDistanceField);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeLocalExposure);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeMotionVectors);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeReprojection);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeHDR);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeColorGrading);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeDOF);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeShadingModels);
	Disable(FEngineShowFlags::EShowFlag::SF_GBufferHints);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeSkyLightIlluminance);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeSSS);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeVirtualTexture);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeToonProfileAtlas);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeLightFunctionAtlas);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeLocalFogVolumes);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeSkyAtmosphere);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeAmbientLightingVolumes);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizeVirtualShadowMap);
	Disable(FEngineShowFlags::EShowFlag::SF_VisualizePostProcessStack);

	return bAnyEnabled;
}

void EngineShowFlagOverride(EShowFlagInitMode ShowFlagInitMode, EViewModeIndex ViewModeIndex, FEngineShowFlags& EngineShowFlags, bool bCanDisableTonemapper)
{
	if (!EngineShowFlags.OnScreenDebug)
	{
		// The renderer doesn't draw these without on-screen debug: render the view as lit instead, without the view mode's
		// overrides below (e.g. no lighting for shader complexity), rather than with the overrides and no view mode.
		if (IsOnScreenDebugViewMode(ViewModeIndex))
		{
			ApplyViewMode(VMI_Lit, true, EngineShowFlags);
			ViewModeIndex = VMI_Lit;
		}
		DisableOnScreenDebugVisualizations(EngineShowFlags);
	}

	if (ShowFlagInitMode == ESFIM_Game)
	{
		// Editor only features
		EngineShowFlags.SetAudioRadius(false);
	}

	{
		// When taking a high resolution screenshot
		if (GIsHighResScreenshot)
		{
			static const auto ICVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.HighResScreenshotDelay"));
			if(ICVar->GetValueOnGameThread() < 4)
			{
				// Disabled as it requires multiple frames, AA can be done by downsampling, more control and better masking
				EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTemporalAA(false);
			}

			// No editor gizmos / selection
			EngineShowFlags.SetModeWidgets(false);
			EngineShowFlags.SetSelection(false);
			EngineShowFlags.SetSelectionOutline(false);
		}
	}

	{
		static const auto ICVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.LightFunctionQuality"));
		if(ICVar->GetValueOnGameThread() <= 0)
		{
			EngineShowFlags.SetLightFunctions(false);
		}
	}

	{
		static const auto ICVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.EyeAdaptationQuality"));
		if(ICVar->GetValueOnGameThread() <= 0)
		{
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetEyeAdaptation(false);
		}
	}

	{
		static const auto ICVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.ShadowQuality"));
		if(ICVar->GetValueOnGameThread() <= 0)
		{
			EngineShowFlags.SetDynamicShadows(false);
		}
	}

	{
		static const auto ICVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.SkyLightingQuality"));
		if (ICVar->GetValueOnGameThread() <= 0)
		{
			EngineShowFlags.SetSkyLighting(false);
		}
	}

	{
		static const auto ICVar = IConsoleManager::Get().FindTConsoleVariableDataBool(TEXT("r.AlphaInvertPass"));
		if (ICVar->GetValueOnGameThread())
		{
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetAlphaInvert(true); 
		}
	}

	if (!IsRayTracingEnabled())
	{
		EngineShowFlags.SetPathTracing(false);
		EngineShowFlags.SetRayTracingDebug(false);
	}

	// Some view modes want some features off or on (no state)
	{
		if (ViewModeIndex == VMI_BrushWireframe ||
			ViewModeIndex == VMI_Wireframe)
		{
			EngineShowFlags.SetWireframe(true);
		}
		else
		{
			EngineShowFlags.SetWireframe(false);
		}

		if( ViewModeIndex == VMI_BrushWireframe ||
			ViewModeIndex == VMI_Wireframe ||
			ViewModeIndex == VMI_Unlit ||
			ViewModeIndex == VMI_LightmapDensity ||
			ViewModeIndex == VMI_LitLightmapDensity)
		{
			EngineShowFlags.SetLightFunctions(false);
		}

		if( ViewModeIndex == VMI_BrushWireframe ||
			ViewModeIndex == VMI_Wireframe ||
			ViewModeIndex == VMI_Unlit ||
			ViewModeIndex == VMI_ShaderComplexity ||
			ViewModeIndex == VMI_QuadOverdraw ||
			ViewModeIndex == VMI_ShaderComplexityWithQuadOverdraw ||
			ViewModeIndex == VMI_PrimitiveDistanceAccuracy ||
			ViewModeIndex == VMI_MeshUVDensityAccuracy ||
			ViewModeIndex == VMI_MaterialTextureScaleAccuracy ||
			ViewModeIndex == VMI_RequiredTextureResolution ||
			ViewModeIndex == VMI_SampledTextures ||
			ViewModeIndex == VMI_LightmapDensity ||
			ViewModeIndex == VMI_LitLightmapDensity)
		{
			EngineShowFlags.SetDynamicShadows(false);
		}

		if( ViewModeIndex == VMI_BrushWireframe)
		{
			EngineShowFlags.SetBrushes(true);
		}

		if( ViewModeIndex == VMI_Unlit ||
			ViewModeIndex == VMI_Wireframe ||
			ViewModeIndex == VMI_BrushWireframe ||
			ViewModeIndex == VMI_CollisionPawn ||
			ViewModeIndex == VMI_CollisionVisibility ||
			ViewModeIndex == VMI_StationaryLightOverlap ||
			ViewModeIndex == VMI_ShaderComplexity ||
			ViewModeIndex == VMI_QuadOverdraw ||
			ViewModeIndex == VMI_ShaderComplexityWithQuadOverdraw ||
			ViewModeIndex == VMI_PrimitiveDistanceAccuracy ||
			ViewModeIndex == VMI_MeshUVDensityAccuracy ||
			ViewModeIndex == VMI_MaterialTextureScaleAccuracy ||
			ViewModeIndex == VMI_RequiredTextureResolution ||
			ViewModeIndex == VMI_SampledTextures ||
			ViewModeIndex == VMI_LODColoration ||
			ViewModeIndex == VMI_HLODColoration ||
			ViewModeIndex == VMI_VisualizeActorColoration ||
			ViewModeIndex == VMI_VisualizeGPUSkinCache ||
			ViewModeIndex == VMI_LWCComplexity ||
			ViewModeIndex == VMI_LightmapDensity ||
			ViewModeIndex == VMI_ShadowCasters ||
			ViewModeIndex == VMI_FarShadowCasters ||
			ViewModeIndex == VMI_StreamingTextureDeficit ||
			ViewModeIndex == VMI_StreamingTextureResidency ||
			ViewModeIndex == VMI_StreamingMeshLODDeficit ||
			ViewModeIndex == VMI_StreamingMeshLODResidency)
		{
			EngineShowFlags.SetLighting(false);
			EngineShowFlags.SetAtmosphere(false);
			EngineShowFlags.SetFog(false);
		}

		if (ViewModeIndex == VMI_Clay ||
			ViewModeIndex == VMI_Zebra ||
			ViewModeIndex == VMI_FrontBackFace ||
			ViewModeIndex == VMI_RandomColor)
		{
			EngineShowFlags.SetLighting(false);
			EngineShowFlags.SetCapsuleShadows(false);
			EngineShowFlags.SetContactShadows(false);
			EngineShowFlags.SetDynamicShadows(false);

			EngineShowFlags.SetAtmosphere(false);
			EngineShowFlags.SetFog(false);
		}

		if (ViewModeIndex == VMI_ShadowCasters || ViewModeIndex == VMI_FarShadowCasters)
		{
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTemporalAA(false);
			EngineShowFlags.SetEditor(false);
		}

		if( ViewModeIndex == VMI_Lit ||
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
			ViewModeIndex == VMI_Lit_Wireframe ||
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
			ViewModeIndex == VMI_LightingOnly ||
			ViewModeIndex == VMI_LitLightmapDensity ||
			ViewModeIndex == VMI_VisualizeVirtualShadowMap )
		{
			EngineShowFlags.SetLighting(true);
		}

		if( ViewModeIndex == VMI_LightingOnly ||
			ViewModeIndex == VMI_BrushWireframe ||
			ViewModeIndex == VMI_StationaryLightOverlap)
		{
			EngineShowFlags.SetMaterials(false);
		}

		if( ViewModeIndex == VMI_LightComplexity )
		{
			EngineShowFlags.Translucency = 0;
			EngineShowFlags.SetFog(false);
			EngineShowFlags.SetAtmosphere(false);
		}

		if (ViewModeIndex == VMI_PrimitiveDistanceAccuracy ||
			ViewModeIndex == VMI_MeshUVDensityAccuracy ||
			ViewModeIndex == VMI_MaterialTextureScaleAccuracy || 
			ViewModeIndex == VMI_RequiredTextureResolution ||
			ViewModeIndex == VMI_SampledTextures)
		{
			EngineShowFlags.SetDecals(false); // Decals require the use of FDebugPSInLean.
			EngineShowFlags.SetParticles(false); // FX are fully streamed.
			EngineShowFlags.SetFog(false);
		}

		if (ViewModeIndex == VMI_LODColoration ||
			ViewModeIndex == VMI_HLODColoration ||
			ViewModeIndex == VMI_VisualizeGPUSkinCache ||
			ViewModeIndex == VMI_StreamingTextureDeficit ||
			ViewModeIndex == VMI_StreamingTextureResidency ||
			ViewModeIndex == VMI_StreamingMeshLODDeficit ||
			ViewModeIndex == VMI_StreamingMeshLODResidency)
		{
			EngineShowFlags.SetDecals(false); // Decals require the use of FDebugPSInLean.
		}

		if (IsRayTracingEnabled() && ViewModeIndex == VMI_RayTracingDebug)
		{
			EngineShowFlags.SetVisualizeHDR(false);
			EngineShowFlags.SetVisualizeLocalExposure(false);
			EngineShowFlags.SetVisualizeMotionBlur(false);
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetDepthOfField(false);
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetPostProcessMaterial(false);

			if (bCanDisableTonemapper)
			{
				EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTonemapper(false);
			}
		}

		if (ViewModeIndex == VMI_VisualizeNanite)
		{
			// TODO: NANITE_VIEW_MODES: Only disable these in fullscreen mode
			/*EngineShowFlags.SetVisualizeHDR(false);
			EngineShowFlags.SetVisualizeMotionBlur(false);
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetDepthOfField(false);
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetPostProcessMaterial(false);
			EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTemporalAA(false);

			if (bCanDisableTonemapper)
			{
				EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTonemapper(false);
			}*/
		}
		
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		if (ViewModeIndex == VMI_Lit_Wireframe)
		{
			EngineShowFlags.SetMeshEdges(true);
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	// Disable AA in full screen GBuffer visualization or calibration material visualization
	if (bCanDisableTonemapper && EngineShowFlags.VisualizeBuffer)
	{
		EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTonemapper(false);
	}
	
	if (EngineShowFlags.MeshEdges)
	{
		// TAA-induced jittering causes a mismatch between the sampled positions for wireframe and lit-view pixels, resulting in z-fighting and flickering.
		// Enabling jittering on the wireframe means also enabling TAA, which doesn't need it (MSAA) and causes ghosting artifacts.
		EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTemporalAA(false);
	}


	if (EngineShowFlags.Bones)
	{
		// Disabling some post processing effects when debug rendering bones as they do not work properly together
		EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTemporalAA(false);
		EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetMotionBlur(false);
		EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetBloom(false);
	}

	if (EngineShowFlags.VisualizeColorGrading)
	{
		EngineShowFlags.SetAuthoringOverlay(false);
		EngineShowFlags.SetCompositeDebugPrimitives(false);
		EngineShowFlags.SetAudioRadius(false);
		EngineShowFlags.SetEditor(false);
		EngineShowFlags.SetGrid(false);
		EngineShowFlags.SetSplines(false);
		EngineShowFlags.SetSelection(false);
		EngineShowFlags.SetLightRadius(false);
	}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	{
		static const auto ICVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.LimitRenderingFeatures"));
		if (ICVar)
		{
			 int32 Value = ICVar->GetValueOnGameThread();

#define DISABLE_ENGINE_SHOWFLAG(Name) if(Value-- >  0) EngineShowFlags.Set##Name(false);
#define DISABLE_MODULAR_SHOWFLAG(Type, Name) if(Value-- >  0) EngineShowFlags.AsMutable<Type>().Set##Name(false);
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, AntiAliasing)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, EyeAdaptation)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, SeparateTranslucency)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, DepthOfField)
			 DISABLE_ENGINE_SHOWFLAG(AmbientOcclusion)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, CameraImperfections)
			 DISABLE_ENGINE_SHOWFLAG(Decals)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, LensFlares)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, Bloom)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, ColorGrading)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, Tonemapper)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, Refraction)
			 DISABLE_ENGINE_SHOWFLAG(ReflectionEnvironment)
			 DISABLE_ENGINE_SHOWFLAG(AmbientCubemap)
			 DISABLE_MODULAR_SHOWFLAG(FPostProcessShowFlags, MotionBlur)
			 DISABLE_ENGINE_SHOWFLAG(DirectLighting)
			 DISABLE_ENGINE_SHOWFLAG(Lighting)
			 DISABLE_ENGINE_SHOWFLAG(Translucency)
			 DISABLE_ENGINE_SHOWFLAG(TextRender)
			 DISABLE_ENGINE_SHOWFLAG(Particles)
			 DISABLE_ENGINE_SHOWFLAG(SkeletalMeshes)
			 DISABLE_ENGINE_SHOWFLAG(StaticMeshes)
			 DISABLE_ENGINE_SHOWFLAG(NaniteMeshes)
			 DISABLE_ENGINE_SHOWFLAG(BSP)
			 DISABLE_ENGINE_SHOWFLAG(Paper2DSprites)
#undef DISABLE_MODULAR_SHOWFLAG
#undef DISABLE_ENGINE_SHOWFLAG
		}
	}
#endif

	EngineShowFlags.ApplyForcedFlags();
}

void EngineShowFlagOrthographicOverride(bool bIsPerspective, FEngineShowFlags& EngineShowFlags)
{
	if (!bIsPerspective)
	{
		/**
		 * Orthographic feature support has been improved so all features are now enabled by default.
		 * If you wish to disable a specific feature, add the showflag disable call here.
		 * e.g.	EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetMotionBlur(false);
		 */
	}
}

EViewModeIndex FindViewMode(const FEngineShowFlags& EngineShowFlags)
{
	if (EngineShowFlags.VisualizeBuffer)
	{
		return VMI_VisualizeBuffer;
	}
	else if (EngineShowFlags.VisualizeNanite)
	{
		return VMI_VisualizeNanite;
	}
	else if (EngineShowFlags.VisualizeLumen)
	{
		return VMI_VisualizeLumen;
	}
	else if (EngineShowFlags.VisualizeMegaLights)
	{
		return VMI_VisualizeMegaLights;
	}
	else if (EngineShowFlags.VisualizeSubstrate)
	{
		return VMI_VisualizeSubstrate;
	}
	else if (EngineShowFlags.VisualizeGroom)
	{
		return VMI_VisualizeGroom;
	}
	else if (EngineShowFlags.VisualizeVirtualShadowMap)
	{
		return VMI_VisualizeVirtualShadowMap;
	}
	else if (EngineShowFlags.StationaryLightOverlap)
	{
		return VMI_StationaryLightOverlap;
	}
	// Test QuadComplexity before ShaderComplexity because QuadComplexity also use ShaderComplexity
	else if (EngineShowFlags.QuadOverdraw)
	{
		return VMI_QuadOverdraw;
	}
	else if (EngineShowFlags.ShaderComplexityWithQuadOverdraw)
	{
		return VMI_ShaderComplexityWithQuadOverdraw;
	}
	else if (EngineShowFlags.PrimitiveDistanceAccuracy)
	{
		return VMI_PrimitiveDistanceAccuracy;
	}
	else if (EngineShowFlags.MeshUVDensityAccuracy)
	{
		return VMI_MeshUVDensityAccuracy;
	}
	else if (EngineShowFlags.MaterialTextureScaleAccuracy)
	{
		return VMI_MaterialTextureScaleAccuracy;
	}
	else if (EngineShowFlags.RequiredTextureResolution)
	{
		return VMI_RequiredTextureResolution;
	}
	else if (EngineShowFlags.SampledTextures)
	{
		return VMI_SampledTextures;
	}
	else if (EngineShowFlags.VisualizeVirtualTexture)
	{
		return VMI_VisualizeVirtualTexture;
	}
	else if (EngineShowFlags.ShaderComplexity)
	{
		return VMI_ShaderComplexity;
	}
	else if (EngineShowFlags.VisualizeLightCulling)
	{
		return VMI_LightComplexity;
	}
	else if (EngineShowFlags.LightMapDensity)
	{
		if (EngineShowFlags.Lighting)
		{
			return VMI_LitLightmapDensity;
		}
		else
		{
			return VMI_LightmapDensity;
		}
	}
	else if (EngineShowFlags.OverrideDiffuseAndSpecular)
	{
		return VMI_Lit_DetailLighting;
	}
	else if (EngineShowFlags.LightingOnlyOverride)
	{
		return VMI_LightingOnly;
	}
	else if (EngineShowFlags.ReflectionOverride)
	{
		return VMI_ReflectionOverride;
	}
	else if (EngineShowFlags.Wireframe)
	{
		if (EngineShowFlags.Brushes)
		{
			return VMI_BrushWireframe;
		}
		else
		{
			return VMI_Wireframe;
		}
	}
	else if (!EngineShowFlags.Materials && EngineShowFlags.Lighting)
	{
		return VMI_LightingOnly;
	}
	else if (EngineShowFlags.CollisionPawn)
	{
		return VMI_CollisionPawn;
	}
	else if (EngineShowFlags.CollisionVisibility)
	{
		return VMI_CollisionVisibility;
	}
	else if (EngineShowFlags.LODColoration)
	{
		return VMI_LODColoration;
	}
	else if (EngineShowFlags.HLODColoration)
	{
		return VMI_HLODColoration;
	}
	else if (EngineShowFlags.StreamingTextureDeficit)
	{
		return VMI_StreamingTextureDeficit;
	}
	else if (EngineShowFlags.StreamingTextureResidency)
	{
		return VMI_StreamingTextureResidency;
	}
	else if (EngineShowFlags.StreamingMeshLODDeficit)
	{
		return VMI_StreamingMeshLODDeficit;
	}
	else if (EngineShowFlags.StreamingMeshLODResidency)
	{
		return VMI_StreamingMeshLODResidency;
	}
	else if (EngineShowFlags.PathTracing)
	{
		return VMI_PathTracing;
	}
	else if (EngineShowFlags.RayTracingDebug)
	{
		return VMI_RayTracingDebug;
	}
	else if (EngineShowFlags.VisualizeGPUSkinCache)
	{
		return VMI_VisualizeGPUSkinCache;
	}
	else if (EngineShowFlags.VisualizeLWCComplexity)
	{
		return VMI_LWCComplexity;
	}
	else if (EngineShowFlags.VisualizeShadowCasters)
	{
		return VMI_ShadowCasters;
	}
	else if (EngineShowFlags.VisualizeFarShadowCasters)
	{
		return VMI_FarShadowCasters;
	}
	else if (EngineShowFlags.Clay)
	{
		return VMI_Clay;
	}
	else if (EngineShowFlags.Zebra)
	{
		return VMI_Zebra;
	}
	else if (EngineShowFlags.FrontBackFace)
	{
		return VMI_FrontBackFace;
	}
	else if (EngineShowFlags.RandomColor)
	{
		return VMI_RandomColor;
	}

	return EngineShowFlags.Lighting ? VMI_Lit : VMI_Unlit;
}

const TCHAR* GetViewModeName(EViewModeIndex ViewModeIndex)
{
	switch (ViewModeIndex)
	{
		case VMI_Unknown:					return TEXT("Unknown");
		case VMI_BrushWireframe:			return TEXT("BrushWireframe");
		case VMI_Wireframe:					return TEXT("Wireframe");
		case VMI_Unlit:						return TEXT("Unlit");
		case VMI_Lit:						return TEXT("Lit");
		case VMI_Lit_DetailLighting:		return TEXT("Lit_DetailLighting");
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		case VMI_Lit_Wireframe:				return TEXT("Lit_Wireframe");
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		case VMI_LightingOnly:				return TEXT("LightingOnly");
		case VMI_LightComplexity:			return TEXT("LightComplexity");
		case VMI_ShaderComplexity:			return TEXT("ShaderComplexity");
		case VMI_QuadOverdraw:				return TEXT("QuadOverdraw");
		case VMI_ShaderComplexityWithQuadOverdraw: return TEXT("ShaderComplexityWithQuadOverdraw");
		case VMI_PrimitiveDistanceAccuracy:	return TEXT("PrimitiveDistanceAccuracy");
		case VMI_MeshUVDensityAccuracy:		return TEXT("MeshUVDensityAccuracy");
		case VMI_MaterialTextureScaleAccuracy: return TEXT("MaterialTextureScaleAccuracy");
		case VMI_RequiredTextureResolution: return TEXT("RequiredTextureResolution");
		case VMI_SampledTextures:			return TEXT("SampledTextures");
		case VMI_StationaryLightOverlap:	return TEXT("StationaryLightOverlap");
		case VMI_LightmapDensity:			return TEXT("LightmapDensity");
		case VMI_LitLightmapDensity:		return TEXT("LitLightmapDensity");
		case VMI_ReflectionOverride:		return TEXT("ReflectionOverride");
		case VMI_VisualizeBuffer:			return TEXT("VisualizeBuffer");
		case VMI_VisualizeNanite:			return TEXT("VisualizeNanite");
		case VMI_VisualizeLumen:			return TEXT("VisualizeLumen");
		case VMI_VisualizeMegaLights:		return TEXT("VisualizeMegaLights");
		case VMI_VisualizeSubstrate:		return TEXT("VisualizeSubstrate");
		case VMI_VisualizeGroom:			return TEXT("VisualizeGroom");
		case VMI_VisualizeVirtualShadowMap:	return TEXT("VisualizeVirtualShadowMap");
		case VMI_VisualizeVirtualTexture:	return TEXT("VisualizeVirtualTexture");
		case VMI_RayTracingDebug:			return TEXT("RayTracingDebug");
		case VMI_PathTracing:				return TEXT("PathTracing");
		case VMI_CollisionPawn:				return TEXT("CollisionPawn");
		case VMI_CollisionVisibility:		return TEXT("CollisionVis");
		case VMI_LODColoration:				return TEXT("LODColoration");
		case VMI_HLODColoration:			return TEXT("HLODColoration");
		case VMI_VisualizeGPUSkinCache:		return TEXT("VisualizeGPUSkinCache");
		case VMI_LWCComplexity:				return TEXT("LWCComplexity");
		case VMI_ShadowCasters:				return TEXT("ShadowCasters");
		case VMI_FarShadowCasters:			return TEXT("FarShadowCasters");
		case VMI_Clay:						return TEXT("Clay");
		case VMI_Zebra:						return TEXT("Zebra");
		case VMI_FrontBackFace:				return TEXT("FrontBackFace");
		case VMI_RandomColor:				return TEXT("RandomColor");
		case VMI_StreamingTextureDeficit:	return TEXT("StreamingTextureDeficit");
		case VMI_StreamingTextureResidency:	return TEXT("StreamingTextureResidency");
		case VMI_StreamingMeshLODDeficit:	return TEXT("StreamingMeshLODDeficit");
		case VMI_StreamingMeshLODResidency:	return TEXT("StreamingMeshLODResidency");
	}
	return TEXT("");
}
