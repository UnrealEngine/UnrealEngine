// Copyright Epic Games, Inc. All Rights Reserved.

#include "Render/Features/Bloom/DisplayClusterBloom.h"
#include "Render/PostProcess/DisplayClusterBloomMap.h"

#include "Render/Viewport/DisplayClusterViewport.h"
#include "Render/Viewport/DisplayClusterViewportManagerProxy.h"
#include "Render/Viewport/Configuration/DisplayClusterViewportConfiguration.h"
#include "Render/Viewport/Containers/DisplayClusterViewport_Context.h"
#include "Render/Viewport/IDisplayClusterViewportManager.h"
#include "Components/DisplayClusterCameraComponent.h"
#include "Components/DisplayClusterICVFXCameraComponent.h"
#include "DisplayClusterConfigurationTypes.h"
#include "DisplayClusterConfigurationTypes_ICVFX.h"
#include "DisplayClusterRootActor.h"
#include "Misc/DisplayClusterLog.h"

#include "IDisplayClusterShaders.h"
#include "ShaderParameters/DisplayClusterShaderParameters_Bloom.h"

#include "ActorLayerUtilities.h"
#include "Camera/CameraTypes.h"
#include "Components/SceneCaptureComponentCube.h"
#include "Engine/Scene.h"
#include "Engine/SceneCaptureCube.h"
#include "Engine/TextureRenderTargetCube.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Math/QuatRotationTranslationMatrix.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "TextureResource.h"

namespace UE::DisplayCluster::Bloom::Private
{
	// Frames this node's own map is kept after the last view that read it, so a preview that renders its viewports a few
	// at a time does not respawn the capture.
	static constexpr uint64 LocalMapIdleFramesBeforeRelease = 300;

	// How long a node set to receive the map waits for one before it logs that none has arrived.
	static constexpr double MissingMapSecondsBeforeWarning = 5.0;

	// How far, in cm, a viewport may render from the map's eye and still get this bloom.
	static constexpr double MaxEyeDistance = 1.0;

	/** A root actor's map renderer and the cluster nodes of the viewport managers rendering their own map with it. */
	struct FSharedMapRenderer
	{
		TWeakPtr<FMapRenderer, ESPMode::ThreadSafe> Renderer;
		TArray<FString> ClusterNodeIds;
	};

	/**
	 * Map renderers by root actor (game thread). The viewport managers of a root actor render its map at the same
	 * ViewPoint, so the ones rendering at once, such as a movie render's one per cluster node, share one capture a frame.
	 * Two managers of the same cluster node, such as two render layers of a movie render, can hide different actors from
	 * the scene, so each gets a renderer of its own.
	 */
	static TMap<TObjectKey<ADisplayClusterRootActor>, TArray<FSharedMapRenderer>> SharedMapRenderers;

	static TSharedRef<FMapRenderer, ESPMode::ThreadSafe> AcquireMapRenderer(const ADisplayClusterRootActor& InRootActor, const FString& InClusterNodeId)
	{
		check(IsInGameThread());

		TArray<FSharedMapRenderer>& Renderers = SharedMapRenderers.FindOrAdd(TObjectKey<ADisplayClusterRootActor>(&InRootActor));
		Renderers.RemoveAll([](const FSharedMapRenderer& Shared) { return !Shared.Renderer.IsValid(); });

		for (FSharedMapRenderer& Shared : Renderers)
		{
			if (!Shared.ClusterNodeIds.Contains(InClusterNodeId))
			{
				if (TSharedPtr<FMapRenderer, ESPMode::ThreadSafe> Renderer = Shared.Renderer.Pin())
				{
					Shared.ClusterNodeIds.Add(InClusterNodeId);
					return Renderer.ToSharedRef();
				}
			}
		}

		TSharedRef<FMapRenderer, ESPMode::ThreadSafe> Renderer = MakeShared<FMapRenderer, ESPMode::ThreadSafe>();
		FSharedMapRenderer& Shared = Renderers.AddDefaulted_GetRef();
		Shared.Renderer = Renderer;
		Shared.ClusterNodeIds.Add(InClusterNodeId);
		return Renderer;
	}

	/** Destroys the capture once the last cluster node using it releases it. */
	static void ReleaseMapRenderer(const TObjectKey<ADisplayClusterRootActor>& InRootActorKey, const FString& InClusterNodeId, FMapRenderer& InRenderer)
	{
		check(IsInGameThread());

		if (TArray<FSharedMapRenderer>* Renderers = SharedMapRenderers.Find(InRootActorKey))
		{
			const int32 Index = Renderers->IndexOfByPredicate([&InRenderer](const FSharedMapRenderer& Shared) { return Shared.Renderer.Pin().Get() == &InRenderer; });
			if (Index != INDEX_NONE)
			{
				TArray<FString>& ClusterNodeIds = (*Renderers)[Index].ClusterNodeIds;
				ClusterNodeIds.RemoveSingle(InClusterNodeId);
				if (!ClusterNodeIds.IsEmpty())
				{
					return;
				}

				Renderers->RemoveAt(Index);
				if (Renderers->IsEmpty())
				{
					SharedMapRenderers.Remove(InRootActorKey);
				}
			}
		}

		InRenderer.Release_GameThread();
	}

	/** Whether post-process settings keep every lighting component of the path tracer, as the map's capture does. */
	static bool IncludesAllPathTracingLightingComponents(const FPostProcessSettings& InSettings)
	{
		return InSettings.PathTracingIncludeEmissive && InSettings.PathTracingIncludeDiffuse && InSettings.PathTracingIncludeIndirectDiffuse
			&& InSettings.PathTracingIncludeSpecular && InSettings.PathTracingIncludeIndirectSpecular
			&& InSettings.PathTracingIncludeVolume && InSettings.PathTracingIncludeIndirectVolume;
	}

	/** Radical inverse of the index in the base: a low-discrepancy sequence in [0, 1). */
	static float Halton(uint32 Index, const uint32 Base)
	{
		float Result = 0.f;
		float Fraction = 1.f / static_cast<float>(Base);
		while (Index > 0)
		{
			Result += static_cast<float>(Index % Base) * Fraction;
			Index /= Base;
			Fraction /= static_cast<float>(Base);
		}
		return Result;
	}

	static ASceneCaptureCube* SpawnCapture(UWorld& InWorld, ULevel* InLevel)
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient;
		SpawnParameters.OverrideLevel = InLevel;
#if WITH_EDITOR
		SpawnParameters.bHideFromSceneOutliner = true;
		SpawnParameters.bCreateActorPackage = false;
#endif
		ASceneCaptureCube* Capture = InWorld.SpawnActor<ASceneCaptureCube>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParameters);
		if (!Capture)
		{
			return nullptr;
		}

		USceneCaptureComponentCube* Component = Capture->GetCaptureComponentCube();
		Component->TextureTarget = NewObject<UTextureRenderTargetCube>(Capture);
		Component->CaptureSource = SCS_SceneColorHDR;
		Component->bCaptureEveryFrame = false;
		Component->bCaptureOnMovement = false;

		// The faces follow the actor's rotation, which carries the anti-aliasing jitter.
		Component->bCaptureRotation = true;

		return Capture;
	}

	/** Adds the actors of a visibility list that are in the world: its actor references and the actors on its layers. */
	static void AddVisibilityListActors(UWorld& InWorld, const FDisplayClusterConfigurationICVFX_VisibilityList& InList, TArray<TObjectPtr<AActor>>& InOutActors)
	{
		for (const TArray<TSoftObjectPtr<AActor>>* ActorRefs : { &InList.Actors, &InList.AutoAddedActors })
		{
			for (const TSoftObjectPtr<AActor>& ActorRef : *ActorRefs)
			{
				AActor* Actor = ActorRef.Get();
				if (Actor && Actor->GetWorld() == &InWorld)
				{
					InOutActors.Add(Actor);
				}
			}
		}

		if (InList.ActorLayers.IsEmpty())
		{
			return;
		}

		for (AActor* Actor : FActorRange(&InWorld))
		{
			const bool bOnLayer = Actor && InList.ActorLayers.ContainsByPredicate([Actor](const FActorLayer& Layer)
				{
					return !Layer.Name.IsNone() && Actor->Layers.Contains(Layer.Name);
				});
			if (bOnLayer)
			{
				InOutActors.Add(Actor);
			}
		}
	}

	/**
	 * Hides from the capture what no outer viewport renders, as the outer viewports' hide list does: every nDisplay root
	 * actor (the walls show last frame's tonemapped output), the Stage Settings hide lists, light cards and chromakey cards.
	 * Refreshed every capture, so root actors and list entries added later are hidden too.
	 */
	static void UpdateHiddenActors(UWorld& InWorld, const ADisplayClusterRootActor& InRootActor, USceneCaptureComponentCube& InOutComponent)
	{
		TArray<TObjectPtr<AActor>>& HiddenActors = InOutComponent.HiddenActors;
		HiddenActors.Reset();
		for (TActorIterator<ADisplayClusterRootActor> It(&InWorld); It; ++It)
		{
			HiddenActors.Add(*It);
		}

		const UDisplayClusterConfigurationData* ConfigData = InRootActor.GetConfigData();
		if (!ConfigData)
		{
			return;
		}

		const FDisplayClusterConfigurationICVFX_StageSettings& StageSettings = ConfigData->StageSettings;
		AddVisibilityListActors(InWorld, StageSettings.HideList, HiddenActors);
		AddVisibilityListActors(InWorld, StageSettings.OuterViewportHideList, HiddenActors);
		AddVisibilityListActors(InWorld, StageSettings.Lightcard.ShowOnlyList, HiddenActors);

		TInlineComponentArray<UDisplayClusterICVFXCameraComponent*> Cameras(&InRootActor);
		for (const UDisplayClusterICVFXCameraComponent* Camera : Cameras)
		{
			if (const FDisplayClusterConfigurationICVFX_ChromakeyRenderSettings* ChromakeyRenderSettings = Camera ? Camera->GetCameraSettingsICVFX().Chromakey.GetChromakeyRenderSettings(StageSettings) : nullptr)
			{
				AddVisibilityListActors(InWorld, ChromakeyRenderSettings->ShowOnlyList, HiddenActors);
			}
		}
	}
}

UDisplayClusterCameraComponent* UE::DisplayCluster::Bloom::FindMapViewPoint(const ADisplayClusterRootActor& InRootActor, const FString& InViewPointId)
{
	return InViewPointId.IsEmpty() ? InRootActor.GetDefaultCamera() : InRootActor.GetComponentByName<UDisplayClusterCameraComponent>(InViewPointId);
}

void UE::DisplayCluster::Bloom::GetMapView(const ADisplayClusterRootActor& InRootActor, const UDisplayClusterCameraComponent& InViewPoint, FMinimalViewInfo& OutViewInfo)
{
	OutViewInfo = FMinimalViewInfo();
	if (const IDisplayClusterViewportManager* ViewportManager = InRootActor.GetViewportManager())
	{
		InViewPoint.GetDesiredView(ViewportManager->GetConfiguration(), OutViewInfo);
	}
	else
	{
		OutViewInfo.Location = InViewPoint.GetComponentLocation();
		OutViewInfo.Rotation = InViewPoint.GetComponentRotation();
	}

	// As in FDisplayClusterViewport::SetupViewPoint: nDisplay uses its own overscan.
	OutViewInfo.ClearOverscan();
}

bool UE::DisplayCluster::Bloom::FMapRenderer::RenderCapture_GameThread(ADisplayClusterRootActor& InRootActor, const FString& InViewPointId, int32 InCaptureSize, int32 InTemporalFrames, FMapCaptureFrame& OutFrame)
{
	using namespace UE::DisplayCluster::Bloom::Private;

	if (LastFrame.FrameNumber == GFrameCounter && LastFrame.CaptureResource && Capture.IsValid())
	{
		OutFrame = LastFrame;
		return true;
	}

	UWorld* World = InRootActor.GetWorld();
	UDisplayClusterCameraComponent* ViewPoint = FindMapViewPoint(InRootActor, InViewPointId);
	if (!World || !World->Scene || !ViewPoint)
	{
		return false;
	}

	FMinimalViewInfo MapView;
	GetMapView(InRootActor, *ViewPoint, MapView);
	const FVector EyeLocation = MapView.Location;

	ASceneCaptureCube* CaptureActor = Capture.Get();
	if (CaptureActor && CaptureActor->GetWorld() != World)
	{
		Release_GameThread();
		CaptureActor = nullptr;
	}

	// A new capture or another ViewPoint must not be averaged with the captures before it.
	bool bResetHistory = LastViewPointId != InViewPointId;
	LastViewPointId = InViewPointId;

	if (!CaptureActor)
	{
		CaptureActor = SpawnCapture(*World, InRootActor.GetLevel());
		if (!CaptureActor)
		{
			return false;
		}
		Capture = CaptureActor;
		bResetHistory = true;
	}

	USceneCaptureComponentCube* Component = CaptureActor->GetCaptureComponentCube();
	UpdateHiddenActors(*World, InRootActor, *Component);
	UTextureRenderTargetCube* Target = Component->TextureTarget;
	if (Target->SizeX != InCaptureSize || Target->OverrideFormat != PF_FloatRGBA)
	{
		Target->Init(InCaptureSize, PF_FloatRGBA);
	}

	// Each of the averaged frames turns the cube by its own fraction of a capture texel about each axis.
	const int32 NumFrames = FMath::Max(InTemporalFrames, 1);
	FQuat Rotation = FQuat::Identity;
	if (NumFrames > 1)
	{
		const uint32 SampleIndex = (RenderedFrames % static_cast<uint32>(NumFrames)) + 1;
		const float TexelDegrees = FMath::RadiansToDegrees(2.f / static_cast<float>(InCaptureSize));
		Rotation = FQuat(FRotator(
			(Halton(SampleIndex, 3) - 0.5f) * TexelDegrees,
			(Halton(SampleIndex, 2) - 0.5f) * TexelDegrees,
			(Halton(SampleIndex, 5) - 0.5f) * TexelDegrees));
	}
	++RenderedFrames;

	CaptureActor->SetActorLocationAndRotation(EyeLocation, Rotation);

	// Renders now rather than with a view family, so a map node needs no view.
	Component->CaptureScene();

	FTextureRenderTargetResource* CaptureResource = Target->GameThread_GetRenderTargetResource();
	if (!CaptureResource)
	{
		return false;
	}

	LastFrame.CaptureResource = CaptureResource;
	LastFrame.Rotation = Rotation;
	LastFrame.NumFrames = NumFrames;
	LastFrame.FrameNumber = GFrameCounter;
	LastFrame.bResetHistory = bResetHistory;
	OutFrame = LastFrame;
	return true;
}

FRDGTexture* UE::DisplayCluster::Bloom::FMapRenderer::AddToHistory_RenderThread(FRDGBuilder& GraphBuilder, const FMapCaptureFrame& InFrame, int32 InMapSize, int32& OutNumFrames)
{
	OutNumFrames = 0;
	FRHITexture* CaptureTexture = InFrame.CaptureResource ? InFrame.CaptureResource->GetTextureRHI().GetReference() : nullptr;
	if (!CaptureTexture)
	{
		return nullptr;
	}

	const int32 NumSlices = 6 * InFrame.NumFrames;
	const bool bHistoryFits = History.IsValid() && History->GetDesc().ArraySize == NumSlices && History->GetDesc().Extent.X == InMapSize;

	// A later user of the same frame's capture reads the history as it is.
	if (bHistoryFits && InFrame.FrameNumber == HistoryFrameNumber)
	{
		OutNumFrames = static_cast<int32>(FMath::Min(HistoryFrames, static_cast<uint32>(InFrame.NumFrames)));
		return GraphBuilder.RegisterExternalTexture(History);
	}
	HistoryFrameNumber = InFrame.FrameNumber;

	FRDGTextureRef CaptureCube = RegisterExternalTexture(GraphBuilder, CaptureTexture, TEXT("nDisplay.Bloom.MapCapture"));

	FRDGTextureRef HistoryTexture = nullptr;
	if (bHistoryFits)
	{
		HistoryTexture = GraphBuilder.RegisterExternalTexture(History);
		if (InFrame.bResetHistory)
		{
			HistoryFrames = 0;
		}
	}
	else
	{
		HistoryTexture = GraphBuilder.CreateTexture(
			FRDGTextureDesc::Create2DArray(FIntPoint(InMapSize, InMapSize), PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV, NumSlices),
			TEXT("nDisplay.Bloom.MapHistory"));
		HistoryFrames = 0;
	}

	// The capture's faces follow its rotation, so a world direction is looked up through the inverse.
	const FMatrix44f WorldToCapture(FQuatRotationMatrix(InFrame.Rotation.Inverse()));
	const int32 Slot = static_cast<int32>(HistoryFrames % static_cast<uint32>(InFrame.NumFrames));
	IDisplayClusterShaders::Get().AddBloomMapHistoryPass(GraphBuilder, CaptureCube, WorldToCapture, HistoryTexture, Slot);
	++HistoryFrames;

	GraphBuilder.QueueTextureExtraction(HistoryTexture, &History);

	OutNumFrames = static_cast<int32>(FMath::Min(HistoryFrames, static_cast<uint32>(InFrame.NumFrames)));
	return HistoryTexture;
}

void UE::DisplayCluster::Bloom::FMapRenderer::Release_GameThread()
{
	if (ASceneCaptureCube* CaptureActor = Capture.Get())
	{
		CaptureActor->Destroy();
	}
	Capture.Reset();
	LastFrame = FMapCaptureFrame();
}

void UE::DisplayCluster::Bloom::SetReceivedMap_RenderThread(IDisplayClusterViewportManagerProxy& InViewportManagerProxy, const TRefCountPtr<IPooledRenderTarget>& InMap)
{
	check(IsInRenderingThread());
	static_cast<FDisplayClusterViewportManagerProxy&>(InViewportManagerProxy).Bloom->SetMap_RenderThread(InMap);
}

FDisplayClusterBloom::FDisplayClusterBloom(const TSharedRef<FDisplayClusterViewportConfiguration, ESPMode::ThreadSafe>& InConfiguration)
	: Configuration(InConfiguration)
{ }

FDisplayClusterBloom::~FDisplayClusterBloom() = default;

void FDisplayClusterBloom::UpdateContext(const FDisplayClusterViewport& InViewport, FDisplayClusterViewport_Context& InOutContext)
{
	InOutContext.BloomLensProjectionM00 = 0.f;

	const FDisplayClusterConfigurationICVFX_StageSettings* StageSettings = Configuration->GetStageSettings();
	if (!StageSettings || !StageSettings->BloomSettings.bEnabled || !Configuration->GetRenderFeatures().bEnableBloom)
	{
		return;
	}

	// The inner frustum and the other ICVFX viewports keep the engine's bloom.
	if (EnumHasAnyFlags(InViewport.GetRenderSettingsICVFX().RuntimeFlags, EDisplayClusterViewportRuntimeICVFXFlags::InternalResource))
	{
		return;
	}

	// A viewport of another ViewPoint would read the map from the wrong place.
	const ADisplayClusterRootActor* RootActor = Configuration->GetRootActor(EDisplayClusterRootActorType::Scene);
	const UDisplayClusterCameraComponent* MapViewPoint = RootActor ? UE::DisplayCluster::Bloom::FindMapViewPoint(*RootActor, StageSettings->BloomSettings.ViewPoint) : nullptr;
	if (!MapViewPoint || InViewport.GetViewPointCameraComponent(EDisplayClusterRootActorType::Scene) != MapViewPoint)
	{
		return;
	}

	// The map and its blurs are made on the first GPU only. A movie render does not use the viewports' GPUs.
	if (InOutContext.GPUIndex > 0 && !Configuration->IsMoviePipelineRendering())
	{
		if (!bOtherGPULogged)
		{
			bOtherGPULogged = true;
			UE_LOGF(LogDisplayClusterViewport, Warning, "Seamless bloom is on, but viewport '%ls' renders on GPU %d, so it keeps the engine's bloom. Seamless bloom runs on the first GPU only.", *InViewport.GetId(), InOutContext.GPUIndex);
		}
		return;
	}

	// Every viewport of the ViewPoint is sized against the ViewPoint's own frame, whatever its projection policy does to
	// its view. One that renders from elsewhere, such as one with a camera projection or following a camera, would see
	// the map's glow from the wrong place. A stereo eye's small offset is kept.
	if (MapViewFrame != GFrameCounter)
	{
		MapViewFrame = GFrameCounter;
		FMinimalViewInfo MapView;
		UE::DisplayCluster::Bloom::GetMapView(*RootActor, *MapViewPoint, MapView);
		MapEyeLocation = MapView.Location;
		MapLensProjectionM00 = static_cast<float>(MapView.CalculateProjectionMatrix().M[0][0]);
	}
	const double EyeDistance = FVector::Dist(InOutContext.ViewData.RenderCameraLocation, MapEyeLocation);
	if (EyeDistance > UE::DisplayCluster::Bloom::Private::MaxEyeDistance)
	{
		if (!bOtherEyeLogged)
		{
			bOtherEyeLogged = true;
			UE_LOGF(LogDisplayClusterViewport, Warning, "Seamless bloom is on, but viewport '%ls' renders from %.1f cm away from its ViewPoint's eye, where the bloom map is made, so it keeps the engine's bloom.", *InViewport.GetId(), EyeDistance);
		}
		return;
	}

	InOutContext.BloomLensProjectionM00 = FMath::Max(MapLensProjectionM00, 0.f);
}

void FDisplayClusterBloom::SetupSceneView(const FDisplayClusterViewport& InViewport, const FDisplayClusterViewport_Context& InContext, FSceneView& InOutView)
{
	FFinalPostProcessSettings& Settings = InOutView.FinalPostProcessSettings;
	if (!IsEnabled(InContext))
	{
		return;
	}

	// Only the Gaussian bloom is replaced; a view with convolution bloom keeps the engine's.
	if (Settings.BloomMethod != EBloomMethod::BM_SOG)
	{
		if (!bConvolutionBloomLogged && Settings.BloomMethod == EBloomMethod::BM_FFT && Settings.BloomIntensity > 0.f)
		{
			bConvolutionBloomLogged = true;
			UE_LOGF(LogDisplayClusterViewport, Warning, "Seamless bloom is on, but viewport '%ls' uses the Convolution bloom method, so it keeps the engine's bloom. Set Bloom Method to Standard in its post-process settings to use seamless bloom.", *InViewport.GetId());
		}
		return;
	}

	// Without bloom there is nothing to hand over, and no map to render.
	if (Settings.BloomIntensity <= 0.f)
	{
		return;
	}

	// The map's capture keeps every lighting component, so a path-traced view that leaves one out keeps the engine's bloom.
	if (InOutView.Family && InOutView.Family->EngineShowFlags.PathTracing && !UE::DisplayCluster::Bloom::Private::IncludesAllPathTracingLightingComponents(Settings))
	{
		return;
	}

	const bool bRendersLocalMap = ShouldRenderLocalMap();
	const bool bMapQueued = bRendersLocalMap && UpdateLocalMap();

	// Until a map arrives the view keeps the engine's bloom, so a render node whose map node is missing still has bloom.
	// This node's own map is queued ahead of the views that read it, so they get it from the first frame, which a movie
	// render writes to disk.
	if (!bMapQueued && !bHasMap.load(std::memory_order_relaxed) && Settings.BloomGaussianIntensity > 0.f)
	{
		if (!bRendersLocalMap)
		{
			LogMissingMap();
		}
		return;
	}

	// The engine's Gaussian bloom runs only while BloomGaussianIntensity is above zero. Its scale moves into the stage
	// tints, which only the Gaussian bloom reads.
	const float GaussianIntensity = Settings.BloomGaussianIntensity;
	Settings.Bloom1Tint *= GaussianIntensity;
	Settings.Bloom2Tint *= GaussianIntensity;
	Settings.Bloom3Tint *= GaussianIntensity;
	Settings.Bloom4Tint *= GaussianIntensity;
	Settings.Bloom5Tint *= GaussianIntensity;
	Settings.Bloom6Tint *= GaussianIntensity;
	Settings.BloomGaussianIntensity = 0.f;
}

bool FDisplayClusterBloom::IsEnabled(const FDisplayClusterViewport_Context& InContext)
{
	return InContext.BloomLensProjectionM00 > 0.f;
}

bool FDisplayClusterBloom::ShouldAddPass(const FDisplayClusterViewport_Context& InContext, const FSceneView& InView)
{
	// SetupSceneView zeroes the Gaussian intensity of a view it hands over; a view it leaves alone keeps the engine's bloom.
	const FFinalPostProcessSettings& Settings = InView.FinalPostProcessSettings;
	return IsEnabled(InContext) && Settings.BloomMethod == EBloomMethod::BM_SOG && Settings.BloomIntensity > 0.f && Settings.BloomGaussianIntensity <= 0.f;
}

FScreenPassTexture FDisplayClusterBloom::AddPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& Inputs, const FDisplayClusterViewport_Context& InContext)
{
	if (!ShouldAddPass(InContext, View) || !Map_RenderThread.IsValid())
	{
		return Inputs.ReturnUntouchedSceneColorForPostProcessing(GraphBuilder);
	}

	FDisplayClusterShaderParameters_Bloom Parameters;
	Parameters.State = &State_RenderThread;
	Parameters.MapCube = Map_RenderThread->GetRHI();
	Parameters.LensProjectionM00 = InContext.BloomLensProjectionM00;

	return IDisplayClusterShaders::Get().AddBloomPass_RenderThread(GraphBuilder, View, Inputs, Parameters);
}

void FDisplayClusterBloom::SetMap_RenderThread(const TRefCountPtr<IPooledRenderTarget>& InMap)
{
	check(IsInRenderingThread());
	Map_RenderThread = InMap;
	bHasMap.store(InMap.IsValid(), std::memory_order_relaxed);
}

void FDisplayClusterBloom::FinalizeNewFrame()
{
	using namespace UE::DisplayCluster::Bloom::Private;

	if (LocalMapRenderer.IsValid() && (!ShouldRenderLocalMap() || GFrameCounter > LastLocalMapFrame + LocalMapIdleFramesBeforeRelease))
	{
		ReleaseLocalMap();
	}
}

void FDisplayClusterBloom::Release()
{
	ReleaseLocalMap();

	ENQUEUE_RENDER_COMMAND(DisplayClusterBloomRelease)([This = AsShared()](FRHICommandListImmediate&)
		{
			This->SetMap_RenderThread(nullptr);
			This->State_RenderThread = FDisplayClusterShadersBloomState();
		});
}

void FDisplayClusterBloom::LogMissingMap()
{
	using namespace UE::DisplayCluster::Bloom::Private;

	if (bMissingMapLogged)
	{
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (MissingMapSinceSeconds < 0.0)
	{
		MissingMapSinceSeconds = Now;
	}
	else if (Now - MissingMapSinceSeconds >= MissingMapSecondsBeforeWarning)
	{
		bMissingMapLogged = true;
		UE_LOGF(LogDisplayClusterViewport, Warning, "Seamless bloom is on, but cluster node '%ls' is set to receive the bloom map and has received none for %g seconds, so its outer viewports keep the engine's bloom. Check that its map node runs and that their media match.",
			*Configuration->GetClusterNodeId(), MissingMapSecondsBeforeWarning);
	}
}

bool FDisplayClusterBloom::ShouldRenderLocalMap() const
{
	const FDisplayClusterConfigurationICVFX_StageSettings* StageSettings = Configuration->GetStageSettings();
	if (!StageSettings || !StageSettings->BloomSettings.bEnabled)
	{
		return false;
	}

	// A cluster node with a map input waits for the map node's; the editor preview and other nodes make their own.
	return !Configuration->IsClusterRendering() || StageSettings->BloomSettings.GetMapMediaSource(Configuration->GetClusterNodeId()) == nullptr;
}

bool FDisplayClusterBloom::UpdateLocalMap()
{
	using namespace UE::DisplayCluster::Bloom;

	if (LastLocalMapFrame == GFrameCounter)
	{
		return bLocalMapQueued;
	}
	LastLocalMapFrame = GFrameCounter;
	bLocalMapQueued = false;

	ADisplayClusterRootActor* RootActor = Configuration->GetRootActor(EDisplayClusterRootActorType::Scene);
	const FDisplayClusterConfigurationICVFX_StageSettings* StageSettings = Configuration->GetStageSettings();
	if (!RootActor || !StageSettings)
	{
		return false;
	}

	const TObjectKey<ADisplayClusterRootActor> RootActorKey(RootActor);
	if (LocalMapRenderer.IsValid() && LocalMapRootActor != RootActorKey)
	{
		Private::ReleaseMapRenderer(LocalMapRootActor, LocalMapClusterNodeId, *LocalMapRenderer);
		LocalMapRenderer.Reset();
	}

	if (!LocalMapRenderer.IsValid())
	{
		LocalMapClusterNodeId = Configuration->GetClusterNodeId();
		LocalMapRenderer = Private::AcquireMapRenderer(*RootActor, LocalMapClusterNodeId);
		LocalMapRootActor = RootActorKey;
	}

	const FDisplayClusterConfiguration_BloomSettings& BloomSettings = StageSettings->BloomSettings;
	FMapCaptureFrame Frame;
	if (!LocalMapRenderer->RenderCapture_GameThread(*RootActor, BloomSettings.ViewPoint, BloomSettings.GetCaptureSize(), BloomSettings.GetTemporalFrames(), Frame))
	{
		return false;
	}

	// The capture renders before this frame's views, so they read this frame's map.
	ENQUEUE_RENDER_COMMAND(DisplayClusterBloomLocalMap)(
		[This = AsShared(), Renderer = LocalMapRenderer.ToSharedRef(), Frame, MapSize = BloomSettings.GetMapSize()](FRHICommandListImmediate& RHICmdList)
		{
			FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("nDisplay.Bloom.LocalMap"));

			int32 NumFrames = 0;
			FRDGTextureRef History = Renderer->AddToHistory_RenderThread(GraphBuilder, Frame, MapSize, NumFrames);
			if (History)
			{
				FRDGTextureRef Map = GraphBuilder.CreateTexture(
					FRDGTextureDesc::CreateCube(MapSize, PF_FloatRGBA, FClearValueBinding::Black, TexCreate_ShaderResource | TexCreate_UAV),
					TEXT("nDisplay.Bloom.LocalMap"));
				IDisplayClusterShaders::Get().AddBloomMapAveragePass(GraphBuilder, History, NumFrames, Map);

				TRefCountPtr<IPooledRenderTarget> PooledMap;
				GraphBuilder.QueueTextureExtraction(Map, &PooledMap);
				GraphBuilder.Execute();

				This->SetMap_RenderThread(PooledMap);
			}
			else
			{
				GraphBuilder.Execute();
			}
		});

	bLocalMapQueued = true;
	return true;
}

void FDisplayClusterBloom::ReleaseLocalMap()
{
	if (!LocalMapRenderer.IsValid())
	{
		return;
	}

	UE::DisplayCluster::Bloom::Private::ReleaseMapRenderer(LocalMapRootActor, LocalMapClusterNodeId, *LocalMapRenderer);
	LocalMapRenderer.Reset();
	LocalMapClusterNodeId.Reset();
	LastLocalMapFrame = TNumericLimits<uint64>::Max();
	bLocalMapQueued = false;

	ENQUEUE_RENDER_COMMAND(DisplayClusterBloomReleaseLocalMap)([This = AsShared()](FRHICommandListImmediate&)
		{
			This->SetMap_RenderThread(nullptr);
		});
}
