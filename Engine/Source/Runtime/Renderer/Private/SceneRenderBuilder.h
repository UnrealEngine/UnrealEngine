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
	FSceneRenderBuilder(FScene* InScene)
		: Scene(InScene)
	{}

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

	~FSceneRenderBuilder() override;

	//////////////////////////////////////////////////////////////////////////
	// ISceneRenderBuilder Overrides

	void AddCommand(TUniqueFunction<void()>&& Function) override;
	void AddRenderer(FSceneRenderer* Renderer, FString&& Name, FSceneRenderFunction&& Function) override;
	using ISceneRenderBuilder::AddRenderer;
	void Execute() override;
	FConcurrentLinearBulkObjectAllocator& GetAllocator() override;

	//////////////////////////////////////////////////////////////////////////

private:
	void LazyInit();
	void BeginGroup(FString&& Name, ESceneRenderGroupFlags Flags) override;
	void EndGroup() override;

	FScene* Scene;
	FSceneRenderProcessor* Processor = nullptr;
};