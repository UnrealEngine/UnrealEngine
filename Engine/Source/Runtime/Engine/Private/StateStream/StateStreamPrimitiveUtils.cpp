// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateStream/StateStreamPrimitiveUtils.h"

#include "Streaming/SimpleStreamableAssetManager.h"

namespace UE::StateStream::Primitive
{
	FPrimitiveProxyRelease Private::MakeProxyRelease(UPrimitiveComponent& ScenePrimitive)
	{
		FPrimitiveSceneInfoData& SceneData = ScenePrimitive.GetSceneData();
		FPrimitiveSceneProxy* SceneProxy = ScenePrimitive.GetSceneProxy();
		if (SceneProxy)
		{
			// The component's streaming handle is written on the game thread only: the scene's remove command finds the proxy's cleared with it.
			FSimpleStreamableAssetManager::Unregister(ScenePrimitive.GetPrimitiveComponentInterface(), SceneProxy);
			ScenePrimitive.ReleaseSceneProxy();
			SceneData.ReleaseHitProxies();
		}
		return FPrimitiveProxyRelease{ MoveTemp(SceneData.GetStateStreamHandle()), SceneProxy, &SceneData.AttachmentCounter };
	}

	FPrimitiveProxyRelease Private::MakeProxyRelease(FPrimitiveSceneDesc& SceneDesc)
	{
		FPrimitiveSceneInfoData& SceneData = SceneDesc.GetSceneData();
		FPrimitiveSceneProxy* SceneProxy = SceneDesc.GetSceneProxy();
		if (SceneProxy)
		{
			FSimpleStreamableAssetManager::Unregister(SceneDesc.GetPrimitiveComponentInterface(), SceneProxy);
			SceneDesc.ReleaseSceneProxy();
			SceneData.ReleaseHitProxies();
		}
		return FPrimitiveProxyRelease{ MoveTemp(SceneData.GetStateStreamHandle()), SceneProxy, &SceneData.AttachmentCounter };
	}

	FPrimitiveProxyRelease Private::MakeProxyRelease(FPrimitiveSceneInfoData& SceneData)
	{
		FPrimitiveSceneProxy* SceneProxy = SceneData.SceneProxy;
		if (SceneProxy)
		{
			SceneData.SceneProxy = nullptr;
			SceneData.ReleaseHitProxies();
		}
		return FPrimitiveProxyRelease{ MoveTemp(SceneData.GetStateStreamHandle()), SceneProxy, &SceneData.AttachmentCounter };
	}

	void Private::ReleaseProxyData(TArrayView<FPrimitiveProxyRelease> ProxyReleases)
	{
		// The scene the proxies were added to, which may no longer be their world's (PIE purges the editor world's scene), and the one
		// primitive stream every entity is on
		FSceneInterface* PrimitiveScene = nullptr;
		IStateStream* PrimitiveStream = nullptr;
		for (const FPrimitiveProxyRelease& ProxyRelease : ProxyReleases)
		{
			if (ProxyRelease.SceneProxy)
			{
				FSceneInterface* ProxyScene = &ProxyRelease.SceneProxy->GetScene();
				ensureMsgf(!PrimitiveScene || ProxyScene == PrimitiveScene, TEXT("A batch of primitive releases spans two scenes: batch them per scene"));
				PrimitiveScene = ProxyScene;
			}
			if (!PrimitiveStream)
			{
				PrimitiveStream = ProxyRelease.EntityHandle.GetStateStream();
			}
		}
		FStreamWriteScope WriteScope(PrimitiveStream);

		if (PrimitiveScene)
		{
			PrimitiveScene->BatchRemovePrimitives(ProxyReleases);
		}

		for (FPrimitiveProxyRelease& ProxyRelease : ProxyReleases)
		{
			ProxyRelease.EntityHandle.ReleaseEntityData();
		}
	}
}
