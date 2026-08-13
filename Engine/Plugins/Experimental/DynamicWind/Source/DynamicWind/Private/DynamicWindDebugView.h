// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneViewExtension.h"
#include "RenderGraphFwd.h"

#if UE_ENABLE_DEBUG_DRAWING

class FDynamicWindTransformProvider;

class FDynamicWindDebugViewExtension : public FSceneViewExtensionBase
{
public:
	FDynamicWindDebugViewExtension(const FAutoRegister& AutoRegister);
	virtual ~FDynamicWindDebugViewExtension();

	virtual void SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;

	FScreenPassTexture PostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const struct FPostProcessMaterialInputs& InOutInputs);

	static void Init()
	{
		Instance = FSceneViewExtensions::NewExtension<FDynamicWindDebugViewExtension>();
	}

	static void Shutdown()
	{
		Instance = nullptr;
	}

private:
	void RenderForceArrows(FRDGBuilder& GraphBuilder, const FSceneView& View, const struct FScreenPassRenderTarget& Output, const FDynamicWindTransformProvider& Provider);
	void RenderVolumeArrows(FRDGBuilder& GraphBuilder, const FSceneView& View, const struct FScreenPassRenderTarget& Output, const FDynamicWindTransformProvider& Provider);
	void RenderInstanceRings(FRDGBuilder& GraphBuilder, const FSceneView& View, const struct FScreenPassRenderTarget& Output, const FDynamicWindTransformProvider& Provider);
	void RenderFocusBoneGizmos(FRDGBuilder& GraphBuilder, const FSceneView& View, const struct FScreenPassRenderTarget& Output, FDynamicWindTransformProvider& Provider);

	inline static TSharedPtr<FDynamicWindDebugViewExtension, ESPMode::ThreadSafe> Instance;
	FDelegateHandle EnginePreExitHandle;
};

#endif
