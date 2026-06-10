// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneViewExtension.h"
#include "Containers/SortedMap.h"
#include "Containers/SortedSet.h"

class UGaussianSplatComponent;
class FGaussianSplatRenderProxy;
struct FScreenPassRenderTarget;

class FGaussianSplatViewExtension : public FWorldSceneViewExtension
{
public:
	FGaussianSplatViewExtension(const FAutoRegister& AutoRegister, UWorld* InWorld);
	~FGaussianSplatViewExtension();

	virtual void SetupViewFamily(FSceneViewFamily& InViewFamily) override;
	virtual void SubscribeToPostProcessingPass(EPostProcessingPass PassId, const FSceneView& View, FAfterPassCallbackDelegateArray& InOutPassCallbacks, bool bIsPassEnabled) override;

	void RegisterComponent(const UGaussianSplatComponent* InComponent);
	void UnregisterComponent(const UGaussianSplatComponent* InComponent);

protected:
	virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override;

	FScreenPassTexture PostProcessPass_RenderThread(FRDGBuilder& GraphBuilder, const FSceneView& View, const FPostProcessMaterialInputs& InOutInputs);
	void Render(FRDGBuilder& GraphBuilder, const FSceneView& View, const FScreenPassRenderTarget& Output, FRDGTexture* SceneDepthTexture, FRDGTexture* SceneVelocityTexture);

private:
	TArray<const UGaussianSplatComponent*> RegisteredComponents;
	TSortedSet<uint32> Components_GameThread;
	TSortedMap<uint32, TUniquePtr<FGaussianSplatRenderProxy>> RenderProxy_RenderThread;
};