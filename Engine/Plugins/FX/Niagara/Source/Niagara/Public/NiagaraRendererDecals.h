// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraRenderer.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class UWorld;
struct FNiagaraRendererLayout;

namespace NiagaraRendererDecalsLocal
{
	class FDecalPrimitive;
	struct FCpuParticleBuffer;
}

/**
 * Draws the decals of an emitter as the instances of a decal primitive (FDecalSceneProxy), written on the GPU each
 * update by FNiagaraDecalInstancesCS. CPU emitters with a per-particle sort order use one primitive per sort order.
 */
class FNiagaraRendererDecals : public FNiagaraRenderer
{
public:
	NIAGARA_API explicit FNiagaraRendererDecals(ERHIFeatureLevel::Type FeatureLevel, const UNiagaraRendererProperties *InProps, const FNiagaraEmitterInstance* Emitter);
	NIAGARA_API ~FNiagaraRendererDecals();

	/** Removes the decal primitives from the scene. */
	NIAGARA_API void ReleaseAllDecals() const;

	//FNiagaraRenderer interface
	NIAGARA_API virtual void DestroyRenderState_Concurrent() override;
	NIAGARA_API virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View, const FNiagaraSceneProxy *SceneProxy)const override;
	NIAGARA_API virtual FNiagaraDynamicDataBase *GenerateDynamicData(const FNiagaraSceneProxy* Proxy, const UNiagaraRendererProperties* InProperties, const FNiagaraEmitterInstance* Emitter) const override;
	//FNiagaraRenderer interface END

	/** Number of decal primitives in the scene, for tests. */
	NIAGARA_API int32 GetNumDecalPrimitives() const;

	/** Total instance capacity of the decal primitives, for tests. */
	NIAGARA_API int32 GetDecalPrimitiveCapacity() const;

	/** Number of times a decal primitive was added to the scene, for tests. */
	int32 GetNumDecalPrimitiveAdds() const { return NumPrimitiveAdds; }

private:
	mutable TWeakObjectPtr<UWorld> WeakWorld;
	/** One per sort order. */
	mutable TArray<TUniquePtr<NiagaraRendererDecalsLocal::FDecalPrimitive>> DecalPrimitives;
	mutable int32 NumPrimitiveAdds = 0;
	/** CPU particle data of the decal primitives, contents owned by the render thread. */
	const TSharedRef<NiagaraRendererDecalsLocal::FCpuParticleBuffer> CpuParticleBuffer;

	FNiagaraRendererLayout const* RendererLayout = nullptr;

	/** Int registers read by the writer of GPU simulations. */
	int32 ParticleVisibleOffset = INDEX_NONE;
	int32 ParticleRendererVisTagOffset = INDEX_NONE;
};
