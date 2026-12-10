// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GeometryCollection/GeometryCollectionSceneExtension.h"

#if !UE_SERVER

#include "GeometryCollection/GeometryCollectionSceneProxy.h"
#include "PrimitiveSceneInfo.h"
#include "ScenePrimitiveUpdates.h"
#include "ScenePrivate.h"

IMPLEMENT_SCENE_EXTENSION(FGeometryCollectionSceneExtension);

class FGeometryCollectionSceneExtension::FUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FUpdater, FGeometryCollectionSceneExtension);

public:
	explicit FUpdater(FGeometryCollectionSceneExtension& InExtension)
		: Extension(InExtension)
	{
	}

	virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override
	{
		for (FPrimitiveSceneInfo* PrimitiveSceneInfo : ChangeSet.RemovedPrimitiveSceneInfos)
		{
			// A recreated proxy shares the component id and may already have written, so only drop the entry of the removed proxy.
			FWrittenProxy const* WrittenProxy = Extension.WrittenProxies.Find(PrimitiveSceneInfo->PrimitiveComponentId);
			if (WrittenProxy && WrittenProxy->Proxy == PrimitiveSceneInfo->Proxy)
			{
				Extension.WrittenProxies.Remove(PrimitiveSceneInfo->PrimitiveComponentId);
			}
		}

		const uint64 FrameCounter = GFrameCounterRenderThread;

		for (TMap<FPrimitiveComponentId, FWrittenProxy>::TIterator It(Extension.WrittenProxies); It; ++It)
		{
			FWrittenProxy& WrittenProxy = It.Value();
			if (WrittenProxy.UpdateFrameCounter == MAX_uint64)
			{
				// The frame of the first scene update after the write is the frame that renders the movement.
				// The write itself can come in a frame without a scene update, or before the primitive is added to the scene.
				WrittenProxy.UpdateFrameCounter = FrameCounter;
			}

			if (WrittenProxy.UpdateFrameCounter == FrameCounter)
			{
				// Every scene update of that frame keeps the previous transforms.
				continue;
			}

			FPrimitiveSceneInfo* PrimitiveSceneInfo = Extension.Scene.GetPrimitiveSceneInfo(It.Key());
			if (PrimitiveSceneInfo && PrimitiveSceneInfo->Proxy == WrittenProxy.Proxy)
			{
				WrittenProxy.Proxy->ResetPreviousTransforms_RenderThread();
				PrimitiveSceneInfo->RequestGPUSceneUpdate();
			}

			It.RemoveCurrent();
		}
	}

private:
	FGeometryCollectionSceneExtension& Extension;
};

ISceneExtensionUpdater* FGeometryCollectionSceneExtension::CreateUpdater()
{
	if (WrittenProxies.IsEmpty())
	{
		return nullptr;
	}

	return new FUpdater(*this);
}

void FGeometryCollectionSceneExtension::NotifyTransformsWritten(FNaniteGeometryCollectionSceneProxy& InProxy)
{
	// Tracks the Nanite geometry collections whose piece transforms were written recently.
	// A collection only sends piece transforms while it simulates, so nothing tells the proxy when the pieces came to rest.
	// On the first frame without a write, the extension makes the proxy drop its previous piece transforms and upload again.
	// Without that, a collection at rest keeps writing the velocity of its last simulated frame.

	FScene* RenderScene = InProxy.GetScene().GetRenderScene();
	if (!RenderScene)
	{
		return;
	}

	FGeometryCollectionSceneExtension* Extension = RenderScene->GetExtensionPtr<FGeometryCollectionSceneExtension>();
	if (!Extension)
	{
		return;
	}

	FWrittenProxy& WrittenProxy = Extension->WrittenProxies.FindOrAdd(InProxy.GetPrimitiveComponentId());
	WrittenProxy.Proxy = &InProxy;
	WrittenProxy.UpdateFrameCounter = MAX_uint64;
}

#endif // !UE_SERVER
