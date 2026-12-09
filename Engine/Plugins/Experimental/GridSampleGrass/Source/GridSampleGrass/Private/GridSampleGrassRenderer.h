// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneViewExtension.h"
#include "UObject/WeakObjectPtr.h"

class UGridSampleGrassInteractorComponent;
class UWorld;

/** One interactor's state for a frame, in world cm on the grass plane. */
struct FGridSampleGrassInteractor
{
	FVector2f PositionCm = FVector2f::ZeroVector;
	float RadiusCm = 0.0f;
	FVector2f VelocityCmPerSec = FVector2f::ZeroVector;
};

/** Game-thread registry of active grass interactors, the view extension collects it once per frame. */
class FGridSampleGrassInteractorRegistry
{
public:
	static FGridSampleGrassInteractorRegistry& Get();

	void Add(UGridSampleGrassInteractorComponent* Component);
	void Remove(UGridSampleGrassInteractorComponent* Component);

	void Collect(const UWorld* World, TArray<FGridSampleGrassInteractor>& OutInteractors) const;

private:
	TArray<TWeakObjectPtr<UGridSampleGrassInteractorComponent>> Components;
};

class FGridSampleGrassSceneProxy;

/** Schedules the per-frame grass compute passes ahead of the base pass, and blits the debug overlays after it. */
class FGridSampleGrassViewExtension : public FSceneViewExtensionBase
{
public:
	explicit FGridSampleGrassViewExtension(const FAutoRegister& AutoRegister)
		: FSceneViewExtensionBase(AutoRegister)
	{
	}

	//~ Begin ISceneViewExtension Interface
	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override;
	virtual void PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView) override;
	// The input structs are defined in the Renderer module, which dedicated servers do not want to link; there these hooks fall back to the base class's empty defaults, and only the Renderer ever invokes them.
#if !UE_SERVER
	virtual void PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessingInputs& Inputs) override;
	virtual void PrePostProcessPassMobile_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FMobilePostProcessingInputs& Inputs) override;
#endif
	//~ End ISceneViewExtension Interface
};

/** Render-thread registry of live grass proxies plus per-scene game-thread frame data. */
class FGridSampleGrassSceneRegistry
{
public:
	static FGridSampleGrassSceneRegistry& Get();

	/** Game thread: creates the view extension on first use. */
	void EnsureViewExtension_GameThread();

	/** Module shutdown: releases the extension while the renderer still exists, instead of at static destruction. */
	void ReleaseViewExtension_GameThread();

	void Register_RenderThread(FGridSampleGrassSceneProxy* Proxy);
	void Unregister_RenderThread(FGridSampleGrassSceneProxy* Proxy);

	struct FFrameData
	{
		TArray<FGridSampleGrassInteractor> Interactors;
		float DeltaSeconds = 0.0f;
	};

	void SetFrameData_RenderThread(const void* Scene, FFrameData&& FrameData);
	void AddPassesForView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& View);
	void AddDebugOverlay_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FIntRect& ViewRect, FRDGTextureRef SceneColor);

private:

	TArray<FGridSampleGrassSceneProxy*> Proxies;
	TMap<const void*, FFrameData> SceneFrameData;
	TSharedPtr<FGridSampleGrassViewExtension, ESPMode::ThreadSafe> ViewExtension;
};
