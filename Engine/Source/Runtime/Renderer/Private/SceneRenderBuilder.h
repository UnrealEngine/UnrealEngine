// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		Scene               = RHS.Scene;
		Processor           = RHS.Processor;
		PersistentState     = RHS.PersistentState;
		RHS.Processor       = nullptr;
		RHS.PersistentState = nullptr;
		return *this;
	}

	RENDERER_API ~FSceneRenderBuilder() override;

	//////////////////////////////////////////////////////////////////////////
	// ISceneRenderBuilder Overrides

	RENDERER_API FViewFamilyRenderInputs* CreateRenderInputs(FSceneViewFamily* ViewFamily) override;
	RENDERER_API TArray<FViewFamilyRenderInputs*, FConcurrentLinearArrayAllocator> CreateLinkedRenderInputs(
		TConstArrayView<FSceneViewFamily*> ViewFamilies,
		FHitProxyConsumer* HitProxyConsumer) override;
	RENDERER_API void AddCommand(TUniqueFunction<void()>&& Function) override;
	RENDERER_API void AddRenderer(FViewFamilyRenderInputs* Inputs, FString&& Name, FSceneRenderFunction&& Function) override;
	using ISceneRenderBuilder::AddRenderer;
	RENDERER_API bool IsCompatible(const FEngineShowFlags& EngineShowFlags) const override;
	RENDERER_API void Execute() override;
	RENDERER_API FConcurrentLinearBulkObjectAllocator& GetAllocator() override;

	//////////////////////////////////////////////////////////////////////////

	/** Executes the renderers added so far if the show flags are incompatible with them. Inputs created but not added yet stay valid. */
	RENDERER_API void FlushIfIncompatible(const FEngineShowFlags& EngineShowFlags);

	static void WaitForAsyncCleanupTask();
	static void WaitForAsyncDeleteTask();

	static const FGraphEventRef& GetAsyncCleanupTask();

private:
	void LazyInit();
	void BeginGroup(FString&& Name, ESceneRenderGroupFlags Flags) override;
	void EndGroup() override;

	TArray<FViewFamilyRenderInputs*, FConcurrentLinearArrayAllocator> CreateRenderInputs(
		TConstArrayView<FSceneViewFamily*> ViewFamilies,
		FHitProxyConsumer* HitProxyConsumer,
		bool bAllowSplitScreenDebug);

	struct FPersistentState;

	FScene* Scene;
	FSceneRenderProcessor* Processor = nullptr;
	FPersistentState* PersistentState = nullptr;
};