// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneRenderBuilderInterface.h"
#include "Templates/PimplPtr.h"

class FSceneRenderProcessor;
class FSceneRenderer;
class FScene;

class FSceneRenderBuilder final : public ISceneRenderBuilder
{
public:
	RENDERER_API FSceneRenderBuilder(FSceneInterface* InScene);
	FSceneRenderBuilder(const FSceneRenderBuilder&) = delete;
	FSceneRenderBuilder& operator=(const FSceneRenderBuilder&) = delete;

	FSceneRenderBuilder(FSceneRenderBuilder&& RHS)
	{
		*this = MoveTemp(RHS);
	}

	FSceneRenderBuilder& operator=(FSceneRenderBuilder&& RHS)
	{
		// Scene stays persistent while the processor instance moves.
		Scene         = RHS.Scene;
		Processor     = RHS.Processor;
		RHS.Processor = nullptr;
		return *this;
	}

	RENDERER_API ~FSceneRenderBuilder() override;

	//////////////////////////////////////////////////////////////////////////
	// ISceneRenderBuilder Overrides

	RENDERER_API FSceneRenderer* CreateSceneRenderer(const FSceneViewFamily* ViewFamily) override;
	RENDERER_API TArray<FSceneRenderer*, FConcurrentLinearArrayAllocator> CreateLinkedSceneRenderers(
		TConstArrayView<const FSceneViewFamily*> ViewFamilies,
		FHitProxyConsumer* HitProxyConsumer) override;
	RENDERER_API void AddCommand(TUniqueFunction<void()>&& Function) override;
	RENDERER_API void AddRenderer(FSceneRenderer* Renderer, FString&& Name, FSceneRenderFunction&& Function) override;
	using ISceneRenderBuilder::AddRenderer;
	RENDERER_API void Execute() override;
	RENDERER_API FConcurrentLinearBulkObjectAllocator& GetAllocator() override;

	//////////////////////////////////////////////////////////////////////////

	static void WaitForAsyncDeleteTask();

private:
	void LazyInit();
	void BeginGroup(FString&& Name, ESceneRenderGroupFlags Flags) override;
	void EndGroup() override;

	FScene* Scene;
	FSceneRenderProcessor* Processor = nullptr;
};