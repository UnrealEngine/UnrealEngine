// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneViewExtension.h"

#include "Containers/ContainersFwd.h"
#include "RenderGraphFwd.h"
#include "RendererInterface.h"
#include "ScreenPass.h"

#include "HoldoutCompositeSettings.h"
#include "Passes/HoldoutCompositePassBase.h"

class FViewInfo;
struct FScreenPassRenderTarget;
struct FScreenPassTexture;
class UMaterialInterface;
class UTexture;

class FHoldoutCompositeSceneViewExtension : public FWorldSceneViewExtension
{
public:
	FHoldoutCompositeSceneViewExtension(const FAutoRegister& AutoReg, UWorld* InWorld);
	~FHoldoutCompositeSceneViewExtension();

	/* Register primitives for compositing. */
	void RegisterPrimitives_GameThread(const TArray<UPrimitiveComponent*>& InPrimitiveComponents);

	/* Unregister primitives for compositing. */
	void UnregisterPrimitives_GameThread(const TArray<UPrimitiveComponent*>& InPrimitiveComponents);

	/* Set a texture override to be used instead of the separate composited render. */
	void SetCompositeTextureOverride_GameThread(UTexture* InTextureOverride);

	/* Register render work to be enqueued on the render thread, and an optional view user flags override. */
	void RegisterActorRenderWork_GameThread(UE::HoldoutComposite::Private::FRenderWork&& InWork, TOptional<int32> InViewUserFlagsOverride = {});

	/* Reset custom actor render work. */
	void RegisterActorRenderWork_GameThread();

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
	virtual void PreRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily) override;
	virtual void PreRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView) override;
	virtual void PrePostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessingInputs& Inputs) override;
	virtual void SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& InView, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;
	virtual void PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder, FSceneViewFamily& InViewFamily) override;
	virtual void PostRenderView_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView) override;
	//~ End ISceneViewExtension Interface

protected:
	//~ Begin ISceneViewExtension Interface
	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;
	//~ End ISceneViewExtension Interface

private:
	/* Getter for the frame render work, either from the actor or default. */
	const UE::HoldoutComposite::Private::FRenderWork& GetRenderWork() const;

	/* Active check to avoid work in post-processing. */
	bool IsActiveForView(const FSceneView& InView) const;

	/* Callbacks for processing passes. */
	FScreenPassTexture InputProcessing_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs);
	FScreenPassTexture PostProcessWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation);
	FScreenPassTexture SSRInputWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs);
	FScreenPassTexture TonemapWork_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs);
	FScreenPassTexture EndOfPostProcessing_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs);

	/* Collection of primitives to render as a custom render pass and composite after post-processing. .*/
	TSet<TWeakObjectPtr<UPrimitiveComponent>> CompositePrimitives;

	/* Composite texture override use directly instead of the separate composited render. */
	TWeakObjectPtr<UTexture> CompositeTextureOverride;

	/* Custom render pass render targets for each active view .*/
	TMap<uint32, TRefCountPtr<IPooledRenderTarget>> CustomRenderTargetPerView_RenderThread;

	/* Custom actor render work. */
	TOptional<UE::HoldoutComposite::Private::FRenderWork> ActorWork_RenderThread;

	/* Composite render pass screen texture, only valid in post-processing callbacks. */
	FScreenPassTexture CompositeRenderPass_RenderThread;

	/* Composite screen texture, only valid in post-processing callbacks. */
	FScreenPassTexture CompositeTexture_RenderThread;

	/* Optional view user flags override. */
	TOptional<int32> ViewUserFlagsOverride_GameThread;
};

