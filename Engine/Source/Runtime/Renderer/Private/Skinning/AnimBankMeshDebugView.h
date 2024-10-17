// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneViewExtension.h"
#include "RenderGraphFwd.h"
#include "MeshPassProcessor.h"

#if UE_ENABLE_DEBUG_DRAWING

struct FAnimBankMeshPrimitive
{
	FPersistentPrimitiveIndex Index;
	uint32 BoneCount = 0;
	uint32 InstanceCount = 0;
};

class FAnimBankMeshDebugViewExtension : public FSceneViewExtensionBase
{
public:
	FAnimBankMeshDebugViewExtension(const FAutoRegister& AutoRegister);

	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override
	{
	}

	/**
	 * Called on game thread when creating the view.
	 */
	virtual void SetupView(FSceneViewFamily& InViewFamily, FSceneView& InView)  override
	{
	}

	/**
	 * Called on game thread when view family is about to be rendered.
	 */
	virtual void BeginRenderViewFamily(FSceneViewFamily& InViewFamily) override
	{
	}

	virtual void PostRenderBasePassDeferred_RenderThread(FRDGBuilder& GraphBuilder, FSceneView& InView, const FRenderTargetBindingSlots& RenderTargets, TRDGUniformBufferRef < FSceneTextureUniformParameters > SceneTextures) override
	{
	}

	virtual void SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;

	FScreenPassTexture PostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const struct FPostProcessMaterialInputs& InOutInputs);

	void RenderSkeletons(class FRDGBuilder& GraphBuilder, const class FSceneView& View, const struct FScreenPassRenderTarget& Output);

private:
	inline static TSharedPtr<FAnimBankMeshDebugViewExtension, ESPMode::ThreadSafe> Instance;

	struct FStaticConstructor
	{
		FStaticConstructor()
		{
			FCoreDelegates::OnPostEngineInit.AddLambda([]()
			{ 
				Instance = FSceneViewExtensions::NewExtension<FAnimBankMeshDebugViewExtension>();
			});
			FCoreDelegates::OnEnginePreExit.AddLambda([]()
			{ 
				Instance = nullptr;
			});
		}
	};

	static inline FStaticConstructor StaticConstructor;
};

#endif
