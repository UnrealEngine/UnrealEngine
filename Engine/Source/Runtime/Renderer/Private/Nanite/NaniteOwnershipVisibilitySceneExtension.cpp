// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NaniteOwnershipVisibilitySceneExtension.h"
#include "ShowFlags/EditorShowFlags.h"
#include "ScenePrivate.h"
#include "RenderUtils.h"
#include "ViewData.h"
#include "PrimitiveSceneInfo.h"
#include "RenderGraphUtils.h"


BEGIN_SHADER_PARAMETER_STRUCT(FNaniteOwnershipVisibilityParameters, RENDERER_API)
	SHADER_PARAMETER(uint32, PrimitivesPerView)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, HiddenPrimitives)
END_SHADER_PARAMETER_STRUCT()

DECLARE_SCENE_UB_STRUCT(FNaniteOwnershipVisibilityParameters, NaniteOwnershipVisibility, RENDERER_API)

namespace Nanite
{

static void GetDefaultOwnershipVisibilityParameters(FNaniteOwnershipVisibilityParameters& OutParameters, FRDGBuilder& GraphBuilder)
{
	OutParameters.PrimitivesPerView = 0;
	OutParameters.HiddenPrimitives = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, 4u));
}

static bool IsPrimitiveOwnershipVisibilityRelevant(const FPrimitiveSceneProxy* SceneProxy)
{
	return SceneProxy->IsNaniteMesh() && (SceneProxy->IsOwnerNoSee() || SceneProxy->IsOnlyOwnerSee());
}

IMPLEMENT_SCENE_EXTENSION(FOwnershipVisibilitySceneExtension);

bool FOwnershipVisibilitySceneExtension::ShouldCreateExtension(FScene& Scene)
{
	return DoesRuntimeSupportNanite(GetFeatureLevelShaderPlatform(Scene.GetFeatureLevel()), true, true);
}

ISceneExtensionUpdater* FOwnershipVisibilitySceneExtension::CreateUpdater()
{
	return new FUpdater(*this);
}

ISceneExtensionRenderer* FOwnershipVisibilitySceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	return new FRenderer(InSceneRenderer, *this);
}

const TArray<SceneData::FPrimitiveId>& FOwnershipVisibilitySceneExtension::GetPrimitivesWithOwnership() const
{
	return NanitePrimitivesWithOwnership;
}

int32 FOwnershipVisibilitySceneExtension::GetMaxPersistentPrimitiveIndex() const
{
	return Scene.GetMaxPersistentPrimitiveIndex();
}

void FOwnershipVisibilitySceneExtension::FUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.RemovedPrimitiveSceneInfos)
	{
		if (IsPrimitiveOwnershipVisibilityRelevant(PrimitiveSceneInfo->Proxy))
		{
			SceneExtension.NanitePrimitivesWithOwnership.RemoveSwap(PrimitiveSceneInfo->GetSceneDataId());
		}
	}
}

void FOwnershipVisibilitySceneExtension::FUpdater::PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet)
{
	for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.AddedPrimitiveSceneInfos)
	{
		if (IsPrimitiveOwnershipVisibilityRelevant(PrimitiveSceneInfo->Proxy))
		{
			SceneExtension.NanitePrimitivesWithOwnership.Add(PrimitiveSceneInfo->GetSceneDataId());
		}
	}
}

void FOwnershipVisibilitySceneExtension::FRenderer::UpdateViewData(FRDGBuilder& GraphBuilder, const FRendererViewDataManager& ViewDataManager)
{
	TConstArrayView<FViewInfo*> PrimaryViews = ViewDataManager.GetRegisteredPrimaryViews();
	const int32 NumViews = PrimaryViews.Num();
	TConstArrayView<SceneData::FPrimitiveId> OwnedPrimitiveIds = SceneExtension.GetPrimitivesWithOwnership();
	const int32 NumOwnedPrimitives = OwnedPrimitiveIds.Num();

	if (NumOwnedPrimitives == 0)
	{
		OwnershipHiddenPrimitivesBitArrayBuffer = nullptr;
	}
	else
	{
		const int32 NumPrimitivesPerView = SceneExtension.GetMaxPersistentPrimitiveIndex();
		TBitArray<SceneRenderingBitArrayAllocator> BitArray(false, (uint32)NumPrimitivesPerView * (uint32)NumViews);

		for (SceneData::FPrimitiveId ScenePrimitiveId : OwnedPrimitiveIds)
		{
			const FPrimitiveSceneProxy* SceneProxy = Scene.GetPrimitiveSceneInfo(ScenePrimitiveId)->Proxy;
			const bool bIsOwnerNoSee = SceneProxy->IsOwnerNoSee();
			const bool bIsOnlyOwnerSee = SceneProxy->IsOnlyOwnerSee();

			for (int32 ViewIndex = 0; ViewIndex < NumViews; ++ViewIndex)
			{
				check(ViewIndex == PrimaryViews[ViewIndex]->SceneRendererPrimaryViewId); // We rely on SceneRendererPrimaryViewId being an index into RegisteredPrimaryViews on the ViewDataManager
				
				const bool bIsEditorView = PrimaryViews[ViewIndex]->Family->EngineShowFlags.As<FEditorShowFlags>().Editor;
				const bool bIsOwnedByView = SceneProxy->IsOwnedBy(PrimaryViews[ViewIndex]->ViewActor);
				const bool bIsHidden = !bIsEditorView && ((bIsOwnedByView && bIsOwnerNoSee) || (!bIsOwnedByView && bIsOnlyOwnerSee));

				BitArray[ViewIndex * NumPrimitivesPerView + ScenePrimitiveId.Index] = bIsHidden;
			}
		}

		OwnershipHiddenPrimitivesBitArrayBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("Nanite.OwnershipHiddenPrimitivesBuffer"), TConstArrayView<uint32>(BitArray.GetData(), FBitSet::CalculateNumWords(BitArray.Num())));
	}
}

void FOwnershipVisibilitySceneExtension::FRenderer::UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms)
{
	FNaniteOwnershipVisibilityParameters Parameters;
	if (OwnershipHiddenPrimitivesBitArrayBuffer)
	{
		Parameters.PrimitivesPerView = SceneExtension.GetMaxPersistentPrimitiveIndex();
		Parameters.HiddenPrimitives = GraphBuilder.CreateSRV(OwnershipHiddenPrimitivesBitArrayBuffer);
	}
	else
	{
		Parameters.PrimitivesPerView = 0;
		Parameters.HiddenPrimitives = GraphBuilder.CreateSRV(GSystemTextures.GetDefaultStructuredBuffer(GraphBuilder, 4u));
	}
	SceneUniforms.Set(SceneUB::NaniteOwnershipVisibility, Parameters);
}

} // namespace Nanite

IMPLEMENT_SCENE_UB_STRUCT(FNaniteOwnershipVisibilityParameters, NaniteOwnershipVisibility, Nanite::GetDefaultOwnershipVisibilityParameters);
