// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LevelCommandSceneExtension.h"
#include "ScenePrivate.h"
#include "ScenePrimitiveDataRenderer.h"
#include "Shadows/LightPrimitivePairSceneExtension.h"
#include "VirtualShadowMaps/VirtualShadowMapCacheManager.h"

IMPLEMENT_SCENE_EXTENSION(FLevelCommandSceneExtension);

ISceneExtensionUpdater* FLevelCommandSceneExtension::CreateUpdater()
{
	return new FLevelCommandSceneExtensionUpdater(*this);
}

void FLevelCommandSceneExtension::AddLevelCommand(FName LevelName, EOp Op)
{
	LevelCommands.Add(FLevelCommand{ LevelName, Op });
}

void FLevelCommandSceneExtension::OnPreSceneUpdate()
{
	ProcessLevelCommands(EOp::Remove);
}

void FLevelCommandSceneExtension::OnPostSceneUpdate()
{
	RegisterPending();
	ProcessLevelCommands(EOp::Add);
}

void FLevelCommandSceneExtension::RegisterPending()
{
	auto Filter = Scene.PrimitiveData.MakeFilter().IncludeAdded();
	for (SceneData::FPrimitiveId ScenePrimitiveId : Scene.PrimitiveData.GetIdView(Filter))
	{
		const FPrimitiveSceneInfo* SceneInfo = Scene.GetPrimitiveSceneInfo(ScenePrimitiveId);
		if (SceneInfo != nullptr && SceneInfo->Proxy->ShouldNotifyOnWorldAddRemove())
		{
			LevelPrimitives.FindOrAdd(SceneInfo->Proxy->GetLevelName()).Add(ScenePrimitiveId);
		}
	}
}

void FLevelCommandSceneExtension::ProcessLevelCommands(EOp OpToProcess)
{
	// TODO: Explicit invalidation of various cached systems does not scale & is very error prone.
	// In the future this should be changed to use the data manager & a tracked visibility state & any and all down stream systems
	// (GPU scene, VSM, Occlusion culling) monitor changes to this.
	FVirtualShadowMapArrayCacheManager* VirtualShadowMapArrayCacheManager = Scene.GetExtensionPtr<FVirtualShadowMapArrayCacheManager>();

	UE::Shadow::FLightPrimitivePairSceneExtension& LightPrimitivePairs = Scene.GetExtension<UE::Shadow::FLightPrimitivePairSceneExtension>();

	auto PrimitiveFlagsCompactRW = Scene.PrimitiveData.PrimitiveFlagsCompact.GetWriteView();
	auto OcclusionFlagsRW = Scene.PrimitiveData.OcclusionFlags.GetWriteView();
	auto PrimitiveSceneProxies = Scene.PrimitiveData.PrimitiveSceneProxies.GetReadView();
	auto GPUSceneDirtyRW = Scene.PrimitiveData.GPUSceneDirty.GetWriteView();

	for (const FLevelCommand& Command : LevelCommands)
	{
		if (Command.Op == OpToProcess)
		{
			if (const TSet<SceneData::FPrimitiveId>* Primitives = LevelPrimitives.Find(Command.Name))
			{
				for (SceneData::FPrimitiveId Id : *Primitives)
				{
					// The Remove pass runs before this update's removals are unregistered (updater PreSceneUpdate); skip them here.
					// Not applied in the Add pass: a freed ID can be recycled by an add in the same update, setting both the deleted and added bits.
					if (OpToProcess == EOp::Remove && Scene.PrimitiveData.DirtyState.IsDeleted(Id))
					{
						continue;
					}

					FPrimitiveSceneInfo* PrimitiveSceneInfo = Scene.GetPrimitiveSceneInfo(Id);
					if (PrimitiveSceneInfo != nullptr)
					{
						// TODO: replace with scene data force hidden flag and proper tracking downstream
						check(PrimitiveSceneInfo->Proxy->bShouldNotifyOnWorldAddRemove);
						PrimitiveSceneInfo->Proxy->SetForceHidden(OpToProcess != EOp::Add);

						// Force hidden flag has changed, update it's dependent flags.
						UpdatePrimitiveOcclusionFlags(Scene, Id, PrimitiveSceneProxies, OcclusionFlagsRW);
						PrimitiveFlagsCompactRW[Id] = FPrimitiveFlagsCompact(PrimitiveSceneInfo->Proxy);

						// Note: this works because the explicitly queued invalidations are not filtered by primitive flags (otherwise the bIsForceHidden would kill it).
						if (VirtualShadowMapArrayCacheManager)
						{
							VirtualShadowMapArrayCacheManager->RequestInvalidation(Id);
						}

						LightPrimitivePairs.InvalidatePrimitive(*PrimitiveSceneInfo);

						GPUSceneDirtyRW.MarkDirty(Id);
					}
				}
			}
		}
	}
}

void FLevelCommandSceneExtensionUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	FScene& Scene = Extension->Scene;
	for (SceneData::FPrimitiveId Id : Scene.PrimitiveData.GetIdView(Scene.PrimitiveData.MakeFilter().OnlyDeleted()))
	{
		const FPrimitiveSceneInfo* SceneInfo = Scene.GetPrimitiveSceneInfo(Id);
		if (SceneInfo != nullptr && SceneInfo->Proxy->ShouldNotifyOnWorldAddRemove())
		{
			const FName LevelName = SceneInfo->Proxy->GetLevelName();
			if (TSet<SceneData::FPrimitiveId>* Primitives = Extension->LevelPrimitives.Find(LevelName))
			{
				Primitives->Remove(Id);
				if (Primitives->IsEmpty())
				{
					Extension->LevelPrimitives.Remove(LevelName);
				}
			}
		}
	}
}

void FLevelCommandSceneExtensionUpdater::PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet)
{
	// Both Remove and Add passes have run by now (FScene::Update processes Add just before this broadcast).
	Extension->LevelCommands.Reset();
}
