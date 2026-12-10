// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FirstPersonSceneExtension.h"
#include "ScenePrivate.h"
#include "ScenePrimitiveDataRenderer.h"
#include "RenderUtils.h"
#include "ViewData.h"

IMPLEMENT_SCENE_EXTENSION(FFirstPersonSceneExtension);

bool FFirstPersonSceneExtension::ShouldCreateExtension(FScene& Scene)
{
	// For now, the bounds computed by this extension are only needed for First Person Self-Shadow and Lumen HWRT reflections of
	// FirstPersonWorldSpaceRepresentation primitives. Both these features require the first person gbuffer bit.
	return HasFirstPersonGBufferBit(GetFeatureLevelShaderPlatform(Scene.GetFeatureLevel()));
}

ISceneExtensionUpdater* FFirstPersonSceneExtension::CreateUpdater()
{
	return new FUpdater(*this);
}

ISceneExtensionRenderer* FFirstPersonSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	return new FFirstPersonSceneExtensionRenderer(InSceneRenderer, *this);
}

const TArray<SceneData::FPrimitiveId>& FFirstPersonSceneExtension::GetFirstPersonPrimitives() const
{
	return FirstPersonPrimitives;
}

const TArray<SceneData::FPrimitiveId>& FFirstPersonSceneExtension::GetWorldSpaceRepresentationPrimitives() const
{
	return WorldSpaceRepresentationPrimitives;
}

void FFirstPersonSceneExtension::FUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	FScenePrimitiveDataRenderer& PrimitiveData = SceneExtension.Scene.PrimitiveData;
	const auto Proxies = PrimitiveData.PrimitiveSceneProxies.GetReadView();

	// Iterate over removed primitives and remove them from the respective first person primitive lists.
	for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().OnlyDeleted()))
	{
		const FPrimitiveSceneProxy* Proxy = Proxies[ScenePrimitiveId];
		if (Proxy->IsFirstPerson())
		{
			SceneExtension.FirstPersonPrimitives.RemoveSwap(ScenePrimitiveId);
		}
		else if (Proxy->IsFirstPersonWorldSpaceRepresentation())
		{
			SceneExtension.WorldSpaceRepresentationPrimitives.RemoveSwap(ScenePrimitiveId);
		}
	}
}

void FFirstPersonSceneExtension::FUpdater::PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet)
{
	FScenePrimitiveDataRenderer& PrimitiveData = SceneExtension.Scene.PrimitiveData;
	const auto Proxies = PrimitiveData.PrimitiveSceneProxies.GetReadView();

	// Iterate over added primitives and add them to the respective first person primitive lists.
	for (SceneData::FPrimitiveId ScenePrimitiveId : PrimitiveData.GetIdView(PrimitiveData.MakeFilter().IncludeAdded()))
	{
		const FPrimitiveSceneProxy* Proxy = Proxies[ScenePrimitiveId];
		if (Proxy->IsFirstPerson())
		{
			SceneExtension.FirstPersonPrimitives.Add(ScenePrimitiveId);
		}
		else if (Proxy->IsFirstPersonWorldSpaceRepresentation())
		{
			SceneExtension.WorldSpaceRepresentationPrimitives.Add(ScenePrimitiveId);
		}
	}
}

void FFirstPersonSceneExtensionRenderer::UpdateViewData(FRDGBuilder& GraphBuilder, const FRendererViewDataManager& ViewDataManager)
{
	// Union of two bounds, taking into account that the ExistingBounds might be zero initialized.
	auto SafeBoundsUnion = [](const FBoxSphereBounds& ExistingBounds, const FBoxSphereBounds& NewBounds)
	{
		const bool bValidExistingBounds = ExistingBounds.SphereRadius != 0.0f;
		return bValidExistingBounds ? ExistingBounds + NewBounds : NewBounds;
	};

	// Ideally we'd compute this per view, but PrimitiveVisibilityMap will be false for these primitives, so we might as well compute
	// a single set of bounds for all the primitives in the scene now and assign it to each view. In practice, all of these primitives
	// are very close together and will mostly be in the frustum anyways, so it doesn't make much of a difference
	// and will most importantly still be conservative.
	const auto PrimitiveBounds = GetSceneRenderer().Scene->PrimitiveData.PrimitiveBounds.GetReadView();

	const bool bHasWorldSpaceRepresentationPrimitives = !SceneExtension.GetWorldSpaceRepresentationPrimitives().IsEmpty();
	FBoxSphereBounds WorldSpaceRepresentationBounds = FBoxSphereBounds(ForceInit);
	for (SceneData::FPrimitiveId ScenePrimitiveId : SceneExtension.GetWorldSpaceRepresentationPrimitives())
	{
		WorldSpaceRepresentationBounds = SafeBoundsUnion(WorldSpaceRepresentationBounds, PrimitiveBounds[ScenePrimitiveId].BoxSphereBounds);
	}

	TConstArrayView<FViewInfo*> PrimaryViews = ViewDataManager.GetRegisteredPrimaryViews(); // This call is valid even if !ViewDataManager.IsEnabled()
	const int32 NumViews = PrimaryViews.Num();
	ViewBoundsArray.Reset(NumViews);

	// Init bounds info on the views.
	for (int32 ViewIndex = 0; ViewIndex < NumViews; ++ViewIndex)
	{
		check(ViewIndex == PrimaryViews[ViewIndex]->SceneRendererPrimaryViewId); // We rely on SceneRendererPrimaryViewId being an index into RegisteredPrimaryViews on the ViewDataManager
		FFirstPersonViewBounds& ViewBounds = ViewBoundsArray.AddDefaulted_GetRef();
		ViewBounds.bHasFirstPersonPrimitives = false;
		ViewBounds.FirstPersonBounds = FBoxSphereBounds(ForceInit);

		ViewBounds.bHasFirstPersonWorldSpaceRepresentationPrimitives = bHasWorldSpaceRepresentationPrimitives;
		ViewBounds.WorldSpaceRepresentationBounds = WorldSpaceRepresentationBounds;
	}

	// Iterate over all first person primitives, get the bounds and then compute conservative bounds for each view.
	for (SceneData::FPrimitiveId ScenePrimitiveId : SceneExtension.GetFirstPersonPrimitives())
	{
		const FBoxSphereBounds Bounds = PrimitiveBounds[ScenePrimitiveId].BoxSphereBounds;

		for (int32 ViewIndex = 0; ViewIndex < NumViews; ++ViewIndex)
		{
			const FViewInfo& View = *PrimaryViews[ViewIndex];
			if (View.PrimitiveVisibilityMap[ScenePrimitiveId])
			{
				// Materials can lerp between first person and world space, so we compute the union of both bounds.
				const FBoxSphereBounds ConservativeBounds = Bounds.TransformBy(View.ViewMatrices.GetWorldToFirstPerson()) + Bounds;
				
				FFirstPersonViewBounds& ViewBounds = ViewBoundsArray[ViewIndex];
				ViewBounds.FirstPersonBounds = SafeBoundsUnion(ViewBounds.FirstPersonBounds, ConservativeBounds);
				ViewBounds.bHasFirstPersonPrimitives = true;
			}
		}
	}
}

FFirstPersonViewBounds FFirstPersonSceneExtensionRenderer::GetFirstPersonViewBounds(const FViewInfo& ViewInfo) const
{
	if (ViewBoundsArray.IsValidIndex(ViewInfo.SceneRendererPrimaryViewId))
	{
		return ViewBoundsArray[ViewInfo.SceneRendererPrimaryViewId];
	}
	return FFirstPersonViewBounds();
}
