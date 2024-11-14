// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneViewExtension.h"
#include "RenderGraphFwd.h"
#include "RendererInterface.h"
#include "Containers/ContainersFwd.h"

#include "HoldoutCompositeSettings.h"

enum class EHoldoutCompositePassLocation;
class FViewInfo;
struct FScreenPassRenderTarget;
struct FScreenPassTexture;
struct FHoldoutCompositeSettings;
class UMaterialInterface;

class FHoldoutCompositeSceneViewExtension : public FWorldSceneViewExtension
{
public:
	FHoldoutCompositeSceneViewExtension(const FAutoRegister& AutoReg, UWorld* InWorld);
	~FHoldoutCompositeSceneViewExtension();

	/* Register primitives for compositing. */
	void RegisterPrimitives_GameThread(const TArray<UPrimitiveComponent*>& InPrimitiveComponents, bool bInHoldoutState=true);

	/* Unregister primitives for compositing. */
	void UnregisterPrimitives_GameThread(const TArray<UPrimitiveComponent*>& InPrimitiveComponents, bool bInHoldoutState=false);

	/* Override the composite settings. */
	void OverrideCompositeSettings_GameThread(const FHoldoutCompositeSettings& InSettings);

	/* Reset composite settings back to plugin settings default. */
	void ResetCompositeSettings_GameThread();

	/* Set additional post-process materials to be applied on the separate composited render. */
	void SetCompositePostProcessMaterials_GameThread(const TArray<UMaterialInterface*>& InMaterials);

	/* Remove all post-process materials to be applied on the separate composited render. */
	void ResetCompositePostProcessMaterials_GameThread();

	/* Called by the custom render pass to store its view render target for this frame. */
	template<typename T>
	void CollectCustomRenderTarget(uint32 InViewId, T InRenderTarget)
	{
		CustomRenderTargetPerView_RenderThread.Add(InViewId, InRenderTarget);
	}

	//~ Begin ISceneViewExtension Interface
	virtual int32 GetPriority() const override;
	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override;
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView) override;
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override {};
	virtual void SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& InView, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;
	virtual void PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily) override;
	virtual void PostRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView) override;
	//~ End ISceneViewExtension Interface

protected:
	//~ Begin ISceneViewExtension Interface
	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;
	//~ End ISceneViewExtension Interface

	/* Update composite settings. */
	void UpdateSettings_GameThread(const FHoldoutCompositeSettings& InSettings);

	/* Thread-safe getter for composite settings. */
	const FHoldoutCompositeSettings& GetSettings() const;

private:

	FRDGTextureRef GetCustomRenderPassTexture(FRDGBuilder& GraphBuilder, const FSceneView& InView) const;
	class FHoldoutCompositeCommonParameters BuildCommonCompositeParameters(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FScreenPassTexture& SceneColor, const FScreenPassTexture& CustomRenderPassTexture, const FScreenPassRenderTarget& Output, bool bIsSceneColorUndistorted = false);

	FScreenPassTexture PostProcessPassSSRInput_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs);
	FScreenPassTexture PostProcessCompositePass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs);

	// Collection of primitives to render as a custom render pass and composite after post-processing.
	TSet<TWeakObjectPtr<UPrimitiveComponent>> CompositePrimitives;

	// Custom render pass render targets for each active view
	TMap<uint32, TRefCountPtr<IPooledRenderTarget>> CustomRenderTargetPerView_RenderThread;

	// Composite settings and its render-thread copy
	FHoldoutCompositeSettings CompositeSettings;
	FHoldoutCompositeSettings CompositeSettings_RenderThread;

	/** Post-process material(s) to be applied on the separate composited render.*/
	TArray<TWeakObjectPtr<UMaterialInterface>> CompositeProcessMaterials;

	/** Critical section for composite post-process materials. */
	FCriticalSection MaterialsCS;
};

