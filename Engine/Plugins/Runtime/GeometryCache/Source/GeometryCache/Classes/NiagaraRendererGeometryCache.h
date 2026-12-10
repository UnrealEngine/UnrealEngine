// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*========================================================================================
NiagaraRendererGeometryCache.h: Renderer for geometry cache components.
=========================================================================================*/
#pragma once

#include "NiagaraCore.h"
#include "NiagaraRenderer.h"
#include "UObject/ObjectKey.h"

class UGeometryCacheComponent;
class USceneComponent;

class UNiagaraGeometryCacheRendererProperties;
class FNiagaraDataSet;

namespace UE::GeometryCache::Private
{
	struct FComponentPoolEntry
	{
		TWeakObjectPtr<UGeometryCacheComponent> Component;
		float LastActiveTime = 0.0f;
		float LastElapsedTime = 0.0f;
		int32 LastAssignedToParticleID = -1;
	};

	/** Identifies a pool parked across a render state recreate; both fields outlive the renderer. */
	struct FPoolKey
	{
		FNiagaraSystemInstanceID SystemInstanceID = 0;
		TObjectKey<const UNiagaraRendererProperties> Properties;

		bool operator==(const FPoolKey& Other) const
		{
			return SystemInstanceID == Other.SystemInstanceID && Properties == Other.Properties;
		}

		friend uint32 GetTypeHash(const FPoolKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.SystemInstanceID), GetTypeHash(Key.Properties));
		}
	};
}

/**
* NiagaraRendererGeometryCache renders a geometry cache asset
*/
class FNiagaraRendererGeometryCache : public FNiagaraRenderer
{
public:

	FNiagaraRendererGeometryCache(ERHIFeatureLevel::Type FeatureLevel, const UNiagaraRendererProperties *InProps, const FNiagaraEmitterInstance* Emitter);
	virtual ~FNiagaraRendererGeometryCache();

	//FNiagaraRenderer interface
	virtual void Initialize(const UNiagaraRendererProperties* InProps, const FNiagaraEmitterInstance* Emitter, const FNiagaraSystemInstanceController& InController) override;
	virtual void DestroyRenderState_Concurrent() override;
	virtual void PostSystemTick_GameThread(const UNiagaraRendererProperties* InProperties, const FNiagaraEmitterInstance* Emitter) override;
	virtual void OnSystemComplete_GameThread(const UNiagaraRendererProperties* InProperties, const FNiagaraEmitterInstance* Emitter) override;
	//FNiagaraRenderer interface END

private:
	using FComponentPoolEntry = UE::GeometryCache::Private::FComponentPoolEntry;

	UGeometryCacheComponent* CreateOrGetPooledComponent(
		const UNiagaraGeometryCacheRendererProperties* Properties,
		USceneComponent* AttachComponent,
		const FNiagaraEmitterInstance* Emitter,
		TOptional<int32> DefaultCacheIndex,
		uint32 ParticleIndex,
		int32 ParticleID,
		int32& InOutPoolIndex
	);

	void ResetComponentPool(bool bResetOwner);

	// if the niagara component is not attached to an actor, we need to spawn and keep track of a temporary actor
	TWeakObjectPtr<AActor> SpawnedOwner;

	// all of the spawned components
	TArray<FComponentPoolEntry> ComponentPool;

	// Used to remap materials into the compact list so we can use MIDs
	TArray<TArray<int32>> MaterialRemapTable;

	// the component owning the render state we belong to, used to tell a recreate from a real teardown
	TWeakObjectPtr<const USceneComponent> WeakAttachComponent;

	UE::GeometryCache::Private::FPoolKey PoolKey;
};
