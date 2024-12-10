// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShadowScene.h"
#include "ScenePrivate.h"
#include "Algo/ForEach.h"
#include "VirtualShadowMaps/VirtualShadowMapCacheManager.h"

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
#include "DynamicPrimitiveDrawing.h"
#include "LightSceneProxy.h"
#endif

TAutoConsoleVariable<int32> CVarDebugDrawLightActiveStateTracking(
	TEXT("r.Shadow.Scene.DebugDrawLightActiveStateTracking"),
	0,
	TEXT("."),
	ECVF_RenderThreadSafe
);

TAutoConsoleVariable<int32> CVarShadowSceneLightActiveFrameCount(
	TEXT("r.Shadow.Scene.LightActiveFrameCount"),
	10,
	TEXT("Number of frames before a light that has been moving (updated or transform changed) goes to inactive state.\n")
	TEXT("  This determines the number of frames that the MobilityFactor goes to zero over, and thus a higher number spreads invalidations out over a longer time."),
	ECVF_RenderThreadSafe
);

static TAutoConsoleVariable<bool> CVarVirtualShadowMapFirstPersonClipmap(
	TEXT( "r.FirstPerson.Shadow.Virtual.Clipmap" ),
	true,
	TEXT( "Enable/Disable support for first-person clipmap for the world-space representation." ),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

static bool IsFirstPersonVirtualShadowMapEnabled(EShaderPlatform ShaderPlatform)
{
	const bool bCVarEnabled = CVarVirtualShadowMapFirstPersonClipmap.GetValueOnRenderThread() != 0;
	const bool bGBufferBitSupported = HasFirstPersonGBufferBit(ShaderPlatform);
	return bCVarEnabled && bGBufferBitSupported;
}

DECLARE_DWORD_COUNTER_STAT(TEXT("Active Light Count"), STAT_ActiveLightCount, STATGROUP_ShadowRendering);


FShadowScene::FShadowScene(FScene & InScene)
	: Scene(InScene)
{
	Scene.OnPostLightSceneInfoUpdate.AddLambda([this](FRDGBuilder& GraphBuilder, const FLightSceneChangeSet& LightSceneChangeSet) { PostLightsUpdate(GraphBuilder, LightSceneChangeSet); });
}

void FShadowScene::PostLightsUpdate(FRDGBuilder& GraphBuilder, const FLightSceneChangeSet& LightSceneChangeSet)
{
	// don't spawn async work for no good reason.
	constexpr int32 kMinWorkSizeForAsync = 64;

	int32 WorkSize = LightSceneChangeSet.SceneLightInfoUpdates->NumCommands();

	// Don't sync, or kick off a new job if there is no work to do.
	if (WorkSize > 0)
	{
		// Need to wait in case the update is performed several times in a row for some reason.
		SceneChangeUpdateTask.Wait();
		SceneChangeUpdateTask = GraphBuilder.AddSetupTask([this, LightSceneChangeSet]
		{
			// Collect a bit mask of all removed lights so we can prune the cache entries in one sweep
			TBitArray<> RemovedLightMask;
			RemovedLightMask.SetNum(Lights.GetMaxIndex(), false);

			// Oust all removed Ids.
			for (int32 Id : LightSceneChangeSet.RemovedLightIds)
			{
				check(Lights.IsValidIndex(Id));
				ActiveLights[Id] = false;
				Lights.RemoveAt(Id);
				RemovedLightMask[Id] = true;
			}

			// scan the 
			if (auto CacheManager = Scene.GetVirtualShadowMapCache())
			{
				CacheManager->ProcessRemovedLights(RemovedLightMask);
			}
	
			// Track active lights (those that are or were moving, and thus need updating)
			ActiveLights.SetNum(FMath::Max(Lights.GetMaxIndex(), Lights.Num() + LightSceneChangeSet.AddedLightIds.Num()), false);

			auto UpdateLight = [&](int32 Id)
			{
				FLightData& Light = GetOrAddLight(Id);
				// Mark as not rendered
				Light.FirstActiveFrameNumber = INDEX_NONE;
				// Only movable lights can become "active" (i.e., having moved recently and thus needing active update)
				if (Scene.Lights[Id].bIsMovable)
				{
					ActiveLights[Id] = true;
					Light.MobilityFactor = 1.0f;
				}
				else
				{
					ActiveLights[Id] = false;
					Light.MobilityFactor = 0.0f;
					// Go straight to not active
				}
			};

			Algo::ForEach(LightSceneChangeSet.AddedLightIds, UpdateLight);
			for (const auto& Item : LightSceneChangeSet.SceneLightInfoUpdates->GetRangeView<FUpdateLightTransformParameters>())
			{ 
				UpdateLight(Item.SceneInfo->Id);
			}

		}, WorkSize > kMinWorkSizeForAsync);
	}
}

void FShadowScene::PostSceneUpdate(const FScenePreUpdateChangeSet &ScenePreUpdateChangeSet, const FScenePostUpdateChangeSet &ScenePostUpdateChangeSet)
{
	// Note: if moving this to an async task, also make sure to properly sync/depend any use of `AlwaysInvalidatingPrimitives` (which is exposed in GetAlwaysInvalidatingPrimitives)
	for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ScenePreUpdateChangeSet.RemovedPrimitiveSceneInfos)
	{
		if (PrimitiveSceneInfo->Proxy->GetShadowCacheInvalidationBehavior() == EShadowCacheInvalidationBehavior::Always)
		{
			AlwaysInvalidatingPrimitives.RemoveSwap(PrimitiveSceneInfo);
		}
		if (bEnableVirtualShadowMapFirstPersonClipmap && PrimitiveSceneInfo->Proxy->IsFirstPersonWorldSpaceRepresentation())
		{
			FirstPersonWorldSpacePrimitives.RemoveSwap(PrimitiveSceneInfo);
		}
	}
	for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ScenePostUpdateChangeSet.AddedPrimitiveSceneInfos)
	{
		if (PrimitiveSceneInfo->Proxy->GetShadowCacheInvalidationBehavior() == EShadowCacheInvalidationBehavior::Always)
		{
			AlwaysInvalidatingPrimitives.Add(PrimitiveSceneInfo);
		}
		if (bEnableVirtualShadowMapFirstPersonClipmap && PrimitiveSceneInfo->Proxy->IsFirstPersonWorldSpaceRepresentation())
		{
			FirstPersonWorldSpacePrimitives.Add(PrimitiveSceneInfo);
		}
	}

	const bool bNewEnabled = IsFirstPersonVirtualShadowMapEnabled(Scene.GetShaderPlatform());
	// When toggled we must find all primitives marked for this path
	if (bNewEnabled && !bEnableVirtualShadowMapFirstPersonClipmap)
	{
		for (FPrimitiveSceneInfo* PrimitiveSceneInfo : Scene.Primitives)
		{
			if (PrimitiveSceneInfo->Proxy->IsFirstPersonWorldSpaceRepresentation())
			{
				FirstPersonWorldSpacePrimitives.Add(PrimitiveSceneInfo);
			}
		}
	}
	bEnableVirtualShadowMapFirstPersonClipmap = bNewEnabled;

	if (!bEnableVirtualShadowMapFirstPersonClipmap)
	{
		FirstPersonWorldSpacePrimitives.Empty();
	}
}

void FShadowScene::UpdateForRenderedFrame(FRDGBuilder& GraphBuilder)
{
	SceneChangeUpdateTask.Wait();

	const int32 ActiveFrameCount = FMath::Max(1, CVarShadowSceneLightActiveFrameCount.GetValueOnRenderThread());
	
	// 1. FScene::FrameNumber is incremented before a call to render is being dispatched to the RT.
	int32 SceneFrameNumber = Scene.GetFrameNumberRenderThread();
	// Iterate the previously active lights and update
	for (TConstSetBitIterator<> BitIt(ActiveLights); BitIt; ++BitIt)
	{
		int32 Id = BitIt.GetIndex();
		// No need to process if we already decided it is active (i.e., it was moved again this frame)
		FLightData& Light = Lights[Id];
		
		// If it was not rendered before, we record the current scene frame number
		if (Light.FirstActiveFrameNumber == INDEX_NONE)
		{
			Light.FirstActiveFrameNumber = SceneFrameNumber;
			Light.MobilityFactor = 1.0f;
		}
		else if(SceneFrameNumber - Light.FirstActiveFrameNumber  < ActiveFrameCount)
		{
			// If it was updated before, but not this frame, check how many rendered frames have elapsed and transition to the inactive state
			Light.MobilityFactor = 1.0f - FMath::Clamp(float(SceneFrameNumber - Light.FirstActiveFrameNumber) / float(ActiveFrameCount), 0.0f, 1.0f);
		}
		else
		{
			// It's not been updated for more than K frames transition to non-active state
			ActiveLights[Id] = false;
			Light.MobilityFactor = 0.0f;
		}
	}

	SET_DWORD_STAT(STAT_ActiveLightCount, ActiveLights.CountSetBits());
}



float FShadowScene::GetLightMobilityFactor(int32 LightId) const 
{ 
	SceneChangeUpdateTask.Wait();

	if (IsActive(LightId))
	{
		return Lights[LightId].MobilityFactor;
	}
	return 0.0f;
}


void FShadowScene::DebugRender(TArrayView<FViewInfo> Views)
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

	if (CVarDebugDrawLightActiveStateTracking.GetValueOnRenderThread() != 0)
	{
		SceneChangeUpdateTask.Wait();

		for (FViewInfo& View : Views)
		{
			FViewElementPDI DebugPDI(&View, nullptr, &View.DynamicPrimitiveCollector);

			for (TConstSetBitIterator<> BitIt(ActiveLights); BitIt; ++BitIt)
			{
				int32 Id = BitIt.GetIndex();
				FLightSceneInfoCompact& LightSceneInfoCompact = Scene.Lights[Id];
				FLightSceneProxy* Proxy = LightSceneInfoCompact.LightSceneInfo->Proxy;
				FLinearColor Color = FMath::Lerp(FLinearColor(FColor::Yellow), FLinearColor(FColor::Blue), Scene.ShadowScene->GetLightMobilityFactor(Id));
				switch (LightSceneInfoCompact.LightType)
				{
				case LightType_Directional:
					DrawWireSphereAutoSides(&DebugPDI, Proxy->GetLightToWorld().GetOrigin(), Color, FMath::Min(100.0f, Proxy->GetRadius()), SDPG_World);
					DrawWireSphereAutoSides(&DebugPDI, Proxy->GetLightToWorld().GetOrigin(), Color, FMath::Min(200.0f, Proxy->GetRadius()), SDPG_World);
					break;
				case LightType_Spot:
				{
					FTransform TransformNoScale = FTransform(Proxy->GetLightToWorld());
					TransformNoScale.RemoveScaling();

					DrawWireSphereCappedCone(&DebugPDI, TransformNoScale, Proxy->GetRadius(), FMath::RadiansToDegrees(Proxy->GetOuterConeAngle()), 16, 4, 8, Color, SDPG_World);
				}
				break;
				default:
				{
					DrawWireSphereAutoSides(&DebugPDI, Proxy->GetPosition(), Color, Proxy->GetRadius(), SDPG_World);
				}
				break;
				};
			}
		}
	}

#endif
}

void FShadowScene::WaitForSceneLightsUpdateTask()
{
	SceneChangeUpdateTask.Wait();
}
