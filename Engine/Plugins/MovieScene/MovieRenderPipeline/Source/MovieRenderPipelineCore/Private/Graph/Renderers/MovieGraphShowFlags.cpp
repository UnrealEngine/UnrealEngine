// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Graph/Renderers/MovieGraphShowFlags.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "MovieRenderPipelineCoreModule.h"
#include "MovieRenderPipelineCoreObjectVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieGraphShowFlags)

namespace UE::MovieGraph::ShowFlags::Private
{
	// Old serialized assets saved engine flags by index rather than name. We use this map for backwards compatibility.
	// This is a best effort at maintaining compatibility with the old assets. If asset was saved before the latest flag order, show flags won't be preserved.
	// In the future we should consider removing this and only reporting a warning for assets that store flags by index.
	static const TCHAR* const LegacyShowFlagNames[] =
	{
		TEXT("PostProcessing"), TEXT("Bloom"), TEXT("LocalExposure"), TEXT("Tonemapper"), TEXT("AntiAliasing"),
		TEXT("TemporalAA"), TEXT("AmbientCubemap"), TEXT("EyeAdaptation"), TEXT("VisualizeHDR"),
		TEXT("VisualizeSkyLightIlluminance"), TEXT("VisualizeLocalFogVolumes"), TEXT("VisualizeAmbientLightingVolumes"),
		TEXT("VisualizeLocalExposure"), TEXT("LensFlares"), TEXT("LensDistortion"), TEXT("GlobalIllumination"),
		TEXT("Vignette"), TEXT("Grain"), TEXT("AmbientOcclusion"), TEXT("Decals"), TEXT("CameraImperfections"),
		TEXT("OnScreenDebug"), TEXT("OverrideDiffuseAndSpecular"), TEXT("LightingOnlyOverride"), TEXT("ReflectionOverride"),
		TEXT("MaterialNormal"), TEXT("MaterialAmbientOcclusion"), TEXT("VisualizeBuffer"), TEXT("VisualizeNanite"),
		TEXT("VisualizeLumen"), TEXT("VisualizeMegaLights"), TEXT("VisualizeSubstrate"), TEXT("VisualizeGroom"),
		TEXT("VisualizeVirtualShadowMap"), TEXT("DirectLighting"), TEXT("DirectionalLights"), TEXT("PointLights"),
		TEXT("SpotLights"), TEXT("RectLights"), TEXT("ColorGrading"), TEXT("VisualizeColorGrading"), TEXT("VectorFields"),
		TEXT("DepthOfField"), TEXT("GBufferHints"), TEXT("MotionBlur"), TEXT("CompositeDebugPrimitives"),
		TEXT("CompositeEditorPrimitives"), TEXT("AuthoringOverlay"), TEXT("EditorPrimitives"),
		TEXT("OpaqueCompositeEditorPrimitives"), TEXT("TestImage"), TEXT("VisualizeDOF"), TEXT("VertexColors"),
		TEXT("PhysicalMaterialMasks"), TEXT("Refraction"), TEXT("CameraInterpolation"), TEXT("SceneColorFringe"),
		TEXT("ToneCurve"), TEXT("SeparateTranslucency"), TEXT("ScreenPercentage"), TEXT("VisualizeMotionBlur"),
		TEXT("VisualizeMotionVectors"), TEXT("VisualizeReprojection"), TEXT("VisualizeTemporalUpscaler"),
		TEXT("VisualizeTSR"), TEXT("MegaLights"), TEXT("ReflectionEnvironment"), TEXT("VisualizeOutOfBoundsPixels"),
		TEXT("Diffuse"), TEXT("Specular"), TEXT("SelectionOutline"), TEXT("ScreenSpaceReflections"), TEXT("LumenReflections"),
		TEXT("ContactShadows"), TEXT("RayTracedDistanceFieldShadows"), TEXT("CapsuleShadows"), TEXT("SubsurfaceScattering"),
		TEXT("VisualizeSSS"), TEXT("VolumetricLightmap"), TEXT("IndirectLightingCache"), TEXT("DebugAI"), TEXT("VisLog"),
		TEXT("Navigation"), TEXT("GameplayDebug"), TEXT("TexturedLightProfiles"), TEXT("LightFunctions"),
		TEXT("InstancedStaticMeshes"), TEXT("InstancedFoliage"), TEXT("HISMCOcclusionBounds"), TEXT("HISMCClusterTree"),
		TEXT("VisualizeInstanceUpdates"), TEXT("InstancedGrass"), TEXT("DynamicShadows"), TEXT("Particles"), TEXT("Niagara"),
		TEXT("HeterogeneousVolumes"), TEXT("SkeletalMeshes"), TEXT("BuilderBrush"), TEXT("Translucency"),
		TEXT("BillboardSprites"), TEXT("LOD"), TEXT("LightComplexity"), TEXT("ShaderComplexity"),
		TEXT("StationaryLightOverlap"), TEXT("LightMapDensity"), TEXT("StreamingBounds"), TEXT("Constraints"),
		TEXT("MassProperties"), TEXT("CameraFrustums"), TEXT("AudioRadius"), TEXT("ForceFeedbackRadius"), TEXT("BSPSplit"),
		TEXT("Brushes"), TEXT("Lighting"), TEXT("UnlitRichView"), TEXT("UnlitViewmode"), TEXT("DeferredLighting"),
		TEXT("Editor"), TEXT("BSPTriangles"), TEXT("LargeVertices"), TEXT("Grid"), TEXT("Snap"), TEXT("MeshEdges"),
		TEXT("Cover"), TEXT("Splines"), TEXT("Selection"), TEXT("VisualizeLevelInstanceEditing"),
		TEXT("EditingLevelInstance"), TEXT("ModeWidgets"), TEXT("Bounds"), TEXT("HitProxies"), TEXT("LightInfluences"),
		TEXT("Pivot"), TEXT("ShadowFrustums"), TEXT("Wireframe"), TEXT("Materials"), TEXT("StaticMeshes"), TEXT("Landscape"),
		TEXT("LightRadius"), TEXT("Fog"), TEXT("Volumes"), TEXT("Game"), TEXT("ActorColoration"), TEXT("BSP"),
		TEXT("Collision"), TEXT("CollisionVisibility"), TEXT("CollisionPawn"), TEXT("LightShafts"),
		TEXT("PostProcessMaterial"), TEXT("Atmosphere"), TEXT("DeferredAtmospherePass"), TEXT("Cloud"),
		TEXT("CameraAspectRatioBars"), TEXT("CameraSafeFrames"), TEXT("TextRender"), TEXT("Rendering"),
		TEXT("HighResScreenshotMask"), TEXT("HMDDistortion"), TEXT("StereoRendering"), TEXT("DistanceCulledPrimitives"),
		TEXT("VisualizeLightCulling"), TEXT("PrecomputedVisibility"), TEXT("SkyLighting"), TEXT("PreviewShadowsIndicator"),
		TEXT("PrecomputedVisibilityCells"), TEXT("VisualizeVolumetricLightmap"), TEXT("VolumeLightingSamples"),
		TEXT("Paper2DSprites"), TEXT("VisualizeDistanceFieldAO"), TEXT("VisualizeMeshDistanceFields"), TEXT("PhysicsField"),
		TEXT("VisualizeGlobalDistanceField"), TEXT("VisualizeLightingOnProbes"), TEXT("ScreenSpaceAO"),
		TEXT("DistanceFieldAO"), TEXT("LumenGlobalIllumination"), TEXT("VolumetricFog"), TEXT("VisualizeSSR"),
		TEXT("VisualizeShadingModels"), TEXT("VisualizeSenses"), TEXT("LODColoration"), TEXT("HLODColoration"),
		TEXT("StreamingTextureDeficit"), TEXT("StreamingTextureResidency"), TEXT("StreamingMeshLODDeficit"),
		TEXT("StreamingMeshLODResidency"), TEXT("QuadOverdraw"), TEXT("ShaderComplexityWithQuadOverdraw"),
		TEXT("PrimitiveDistanceAccuracy"), TEXT("MeshUVDensityAccuracy"), TEXT("MaterialTextureScaleAccuracy"),
		TEXT("OutputMaterialTextureScales"), TEXT("RequiredTextureResolution"), TEXT("SampledTextures"),
		TEXT("VisualizeVirtualTexture"), TEXT("WidgetComponents"), TEXT("Bones"), TEXT("ServerDrawDebug"),
		TEXT("MediaPlanes"), TEXT("VREditing"), TEXT("OcclusionMeshes"), TEXT("VisualizeInstanceOcclusionQueries"),
		TEXT("DisableOcclusionQueries"), TEXT("PathTracing"), TEXT("RayTracingDebug"), TEXT("VisualizeSkyAtmosphere"),
		TEXT("VisualizeLightFunctionAtlas"), TEXT("VisualizeToonProfileAtlas"), TEXT("VisualizeCalibrationColor"),
		TEXT("VisualizeCalibrationGrayscale"), TEXT("VisualizeCalibrationCustom"), TEXT("VisualizePostProcessStack"),
		TEXT("VisualizeStaticShadowSkeletalMeshes"), TEXT("VirtualTexturePrimitives"),
		TEXT("VisualizeVolumetricCloudConservativeDensity"), TEXT("VirtualShadowMapPersistentData"),
		TEXT("DebugDrawDistantVirtualSMLights"), TEXT("VirtualTextureResidency"),
		TEXT("MaterialCacheVirtualTextureAllocator"), TEXT("InputDebugVisualizer"), TEXT("LumenScreenTraces"),
		TEXT("LumenDetailTraces"), TEXT("LumenGlobalTraces"), TEXT("LumenFarFieldTraces"), TEXT("LumenSecondaryBounces"),
		TEXT("LumenShortRangeAmbientOcclusion"), TEXT("MegaLightsScreenTraces"), TEXT("MegaLightsWorldSpaceTraces"),
		TEXT("MegaLightsFarFieldTraces"), TEXT("MegaLightsHairVoxelTraces"), TEXT("NaniteMeshes"),
		TEXT("NaniteStreamingGeometry"), TEXT("VisualizeGPUSkinCache"), TEXT("VisualizeLWCComplexity"),
		TEXT("VisualizeShadowCasters"), TEXT("VisualizeFarShadowCasters"), TEXT("ShaderPrint"),
		TEXT("SceneCaptureCopySceneDepth"), TEXT("Cameras"), TEXT("Hair"), TEXT("AllowPrimitiveAlphaHoldout"),
		TEXT("AlphaInvert"), TEXT("StereoMotionVectors"), TEXT("Clay"), TEXT("Zebra"), TEXT("FrontBackFace"),
		TEXT("RandomColor"),
	};

	static FName FindLegacyShowFlagName(const uint32 LegacyIndex)
	{
		if (LegacyIndex < UE_ARRAY_COUNT(LegacyShowFlagNames))
		{
			return FName(LegacyShowFlagNames[LegacyIndex]);
		}

		// Custom show flag indices depended on registration order, so the flag can't be recovered
		UE_LOGF(LogMovieRenderPipeline, Warning, "Dropping saved show flag override with index %u because it can't be mapped to a show flag name.", LegacyIndex);
		return NAME_None;
	}

	// The details panel asks about every flag each frame, so modular flag names are looked up once
	static FName GetShowFlagName(const uint32 ShowFlagIndex)
	{
		static UE::FMutex ModularShowFlagNamesMutex; // Async loading constructs nodes that look names up off the game thread
		static TArray<FName> ModularShowFlagNames;
		const uint32 ModularIndex = ShowFlagIndex - FEngineShowFlags::SF_FirstModularFlag;

		if (ShowFlagIndex >= FEngineShowFlags::SF_FirstModularFlag && ModularIndex < FEngineShowFlags::GetNumModularFlags())
		{
			UE::TUniqueLock Lock(ModularShowFlagNamesMutex);

			// Modular flags only append, so a cached name stays valid
			for (uint32 Index = (uint32)ModularShowFlagNames.Num(); Index <= ModularIndex; ++Index)
			{
				ModularShowFlagNames.Add(FName(*FEngineShowFlags::FindNameByIndex(FEngineShowFlags::SF_FirstModularFlag + Index)));
			}

			return ModularShowFlagNames[ModularIndex];
		}

		const FString CustomShowFlagName = FEngineShowFlags::FindNameByIndex(ShowFlagIndex);
		ensureMsgf(!CustomShowFlagName.IsEmpty(), TEXT("Show flag index %u has no name. Is the show flag registered?"), ShowFlagIndex);

		return FName(*CustomShowFlagName);
	}

	static int32 FindShowFlagIndex(const FName Name)
	{
		TStringBuilder<128> NameString;
		Name.ToString(NameString);

		return FEngineShowFlags::FindIndexByName(*NameString);
	}
}

UMovieGraphShowFlags::UMovieGraphShowFlags()
	: ShowFlags(ESFIM_Game)
{
	// Using ESFIM_Game as a base, update the show flags based on the serialized state
	CopyOverridesToShowFlags(ShowFlags);
}

FEngineShowFlags UMovieGraphShowFlags::GetShowFlags() const
{
	// A copy is necessary because we keep ShowFlags around as the default (including values set by the renderer as
	// default), and sparse overrides are stored on top of it. The sparse overrides need to be applied to a copy of the
	// default.

	FEngineShowFlags Copy(ShowFlags);
	CopyOverridesToShowFlags(Copy);

	return Copy;
}

bool UMovieGraphShowFlags::IsShowFlagEnabled(const uint32 ShowFlagIndex) const
{
	const FName ShowFlagName = UE::MovieGraph::ShowFlags::Private::GetShowFlagName(ShowFlagIndex);

	if (OverriddenShowFlagNames.Contains(ShowFlagName))
	{
		if (const bool* EnableState = ShowFlagEnableStateByName.Find(ShowFlagName))
		{
			return *EnableState;
		}
	}

	return ShowFlags.GetSingleFlag(ShowFlagIndex);
}

void UMovieGraphShowFlags::SetShowFlagEnabled(const uint32 ShowFlagIndex, const bool bIsShowFlagEnabled)
{
	if (!IsShowFlagOverridden(ShowFlagIndex))
	{
		UE_LOGF(LogMovieRenderPipeline, Warning, "SetShowFlagEnabled() call for '%ls' ignored because the flag has not been marked as overridden.", *ShowFlags.FindNameByIndex(ShowFlagIndex));
		return;
	}

#if WITH_EDITOR
	Modify();
#endif // WITH_EDITOR

	ShowFlagEnableStateByName.Add(UE::MovieGraph::ShowFlags::Private::GetShowFlagName(ShowFlagIndex), bIsShowFlagEnabled);
}

bool UMovieGraphShowFlags::IsShowFlagOverridden(const uint32 ShowFlagIndex) const
{
	return OverriddenShowFlagNames.Contains(UE::MovieGraph::ShowFlags::Private::GetShowFlagName(ShowFlagIndex));
}

void UMovieGraphShowFlags::SetShowFlagOverridden(const uint32 ShowFlagIndex, const bool bIsOverridden)
{
#if WITH_EDITOR
	Modify();
#endif // WITH_EDITOR

	const FName ShowFlagName = UE::MovieGraph::ShowFlags::Private::GetShowFlagName(ShowFlagIndex);

	if (bIsOverridden)
	{
		OverriddenShowFlagNames.Add(ShowFlagName);

		// If the flag has not been marked as overridden in the past, then set the enable state to the default from
		// ShowFlags. Otherwise, marking the flag as overridden will pick up the previously-set enable state.
		if (!ShowFlagEnableStateByName.Contains(ShowFlagName))
		{
			ShowFlagEnableStateByName.Add(ShowFlagName, ShowFlags.GetSingleFlag(ShowFlagIndex));
		}
	}
	else
	{
		OverriddenShowFlagNames.Remove(ShowFlagName);

		// State from ShowFlagEnableState isn't removed; this is retained to restore the previously-set state if the
		// user re-enables the override
	}
}

TSet<uint32> UMovieGraphShowFlags::GetOverriddenShowFlags() const
{
	TSet<uint32> OverriddenShowFlags;

	for (const FName ShowFlagName : OverriddenShowFlagNames)
	{
		const int32 ShowFlagIndex = UE::MovieGraph::ShowFlags::Private::FindShowFlagIndex(ShowFlagName);

		if (ShowFlagIndex != INDEX_NONE)
		{
			OverriddenShowFlags.Add((uint32)ShowFlagIndex);
		}
	}

	return OverriddenShowFlags;
}

bool UMovieGraphShowFlags::IsShowFlagSetToDefaultValue(const uint32 ShowFlagIndex) const
{
	const bool* ShowFlagEnableValue = ShowFlagEnableStateByName.Find(UE::MovieGraph::ShowFlags::Private::GetShowFlagName(ShowFlagIndex));
	
	return !ShowFlagEnableValue ||
		(ShowFlagEnableValue && (ShowFlags.GetSingleFlag(ShowFlagIndex) == *ShowFlagEnableValue)); 
}

void UMovieGraphShowFlags::RevertShowFlagToDefaultValue(const uint32 ShowFlagIndex)
{
#if WITH_EDITOR
	Modify();
#endif // WITH_EDITOR
	
	ShowFlagEnableStateByName.Remove(UE::MovieGraph::ShowFlags::Private::GetShowFlagName(ShowFlagIndex));
}

void UMovieGraphShowFlags::ApplyDefaultShowFlagValue(const uint32 ShowFlagIndex, const bool bShowFlagState)
{
	// If there's no current override on this flag, then the default can be set
	if (!IsShowFlagOverridden(ShowFlagIndex))
	{
		ShowFlags.SetSingleFlag(ShowFlagIndex, bShowFlagState);
	}
}

void UMovieGraphShowFlags::Merge(const IMovieGraphTraversableObject* InSourceObject)
{
	const UMovieGraphShowFlags* InSourceFlags = Cast<UMovieGraphShowFlags>(InSourceObject);
	checkf(InSourceFlags, TEXT("UMovieGraphShowFlags cannot merge with null or an object of another type."));

	for (const FName ShowFlagName : InSourceFlags->OverriddenShowFlagNames)
	{
		// The graph is iterated in reverse, from Outputs to Inputs. If this property is already overridden (on a
		// object upstream, aka this object), then don't merge in the downstream (InSourceObject) override.
		if (OverriddenShowFlagNames.Contains(ShowFlagName))
		{
			continue;
		}

		const int32 ShowFlagIndex = UE::MovieGraph::ShowFlags::Private::FindShowFlagIndex(ShowFlagName);

		if (ShowFlagIndex != INDEX_NONE)
		{
			SetShowFlagOverridden((uint32)ShowFlagIndex, true /*bIsOverridden*/);
			SetShowFlagEnabled((uint32)ShowFlagIndex, InSourceFlags->IsShowFlagEnabled((uint32)ShowFlagIndex));
			continue;
		}

		// Keep the override of a flag whose module hasn't registered it yet
		OverriddenShowFlagNames.Add(ShowFlagName);

		if (const bool* EnableState = InSourceFlags->ShowFlagEnableStateByName.Find(ShowFlagName))
		{
			ShowFlagEnableStateByName.Add(ShowFlagName, *EnableState);
		}
		else
		{
			// The source reverted the flag to its default, so drop a state this object kept from an earlier override
			ShowFlagEnableStateByName.Remove(ShowFlagName);
		}
	}
}

TArray<TPair<FString, FString>> UMovieGraphShowFlags::GetMergedProperties() const
{
	TArray<TPair<FString, FString>> MergedProperties;

	for (const uint32 ShowFlagIndex : GetOverriddenShowFlags())
	{
		MergedProperties.Add({ FEngineShowFlags::FindNameByIndex(ShowFlagIndex), LexToString(IsShowFlagEnabled(ShowFlagIndex)) });
	}

	// Sort by show flag name (helps w/ keeping order consistent in the UI)
	MergedProperties.Sort([](const TPair<FString, FString>& Pair1, const TPair<FString, FString>& Pair2)
		{
			return Pair1.Key < Pair2.Key;
		});

	return MergedProperties;
}

void UMovieGraphShowFlags::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar.UsingCustomVersion(FMovieRenderPipelineCoreObjectVersion::GUID);

	if (!Ar.IsLoading() || Ar.CustomVer(FMovieRenderPipelineCoreObjectVersion::GUID) >= FMovieRenderPipelineCoreObjectVersion::ShowFlagsSavedByName)
	{
		return;
	}

	using namespace UE::MovieGraph::ShowFlags::Private;

	for (const uint32 LegacyIndex : OverriddenShowFlags_DEPRECATED)
	{
		const FName Name = FindLegacyShowFlagName(LegacyIndex);
		if (!Name.IsNone())
		{
			OverriddenShowFlagNames.Add(Name);
		}
	}

	for (const TPair<uint32, bool>& LegacyEnableState : ShowFlagEnableState_DEPRECATED)
	{
		const FName Name = FindLegacyShowFlagName(LegacyEnableState.Key);
		if (!Name.IsNone())
		{
			ShowFlagEnableStateByName.Add(Name, LegacyEnableState.Value);
		}
	}

	OverriddenShowFlags_DEPRECATED.Empty();
	ShowFlagEnableState_DEPRECATED.Empty();
}

void UMovieGraphShowFlags::CopyOverridesToShowFlags(FEngineShowFlags& InEngineShowFlags) const
{
	for (const FName ShowFlagName : OverriddenShowFlagNames)
	{
		const int32 ShowFlagIndex = UE::MovieGraph::ShowFlags::Private::FindShowFlagIndex(ShowFlagName);

		// ShowFlagEnableStateByName should always have an entry if there's an override, but check just in case
		const bool* EnableState = ShowFlagEnableStateByName.Find(ShowFlagName);

		if (ShowFlagIndex != INDEX_NONE && EnableState)
		{
			InEngineShowFlags.SetSingleFlag((uint32)ShowFlagIndex, *EnableState);
		}
	}
}
