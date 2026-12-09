// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/MathFwd.h"
#include "Misc/Optional.h"
#include "NiagaraSceneComponentSocketUtils.h"
#include "NiagaraSceneComponentUtils.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FColorVertexBuffer;
class USkeletalMesh;
class USkinnedAsset;
class UStaticMesh;

namespace verse
{
class entity;
class mesh_component;
class particle_system_component;

/**
 * Resolves Niagara socket sampling against the entity's mesh_component, in place of the USceneComponent
 * hierarchy the base class expects.
 */
class FNiagaraEntitySceneComponentSocketUtils final : public FNiagaraSceneComponentSocketUtils
{
public:
	explicit FNiagaraEntitySceneComponentSocketUtils(TWeakObjectPtr<UObject> InWeakOwnerComponent)
		: FNiagaraSceneComponentSocketUtils(InWeakOwnerComponent)
	{
	}

	virtual FTransform GetLocalToWorldTransform() const override;
	virtual bool AreSocketTransformsStatic() const override;
	virtual bool ConsumePoseSourceChanged() override;

protected:
	virtual UObject* ResolveAttachParentInternal() const override;
	virtual UObject* ResolveSourceInternal() const override;
	virtual bool CacheSocketNamesInternal(UObject* ResolvedObject) override;
	virtual bool GetSocketTransformsInternal(UObject* ResolvedObject, TArray<FTransform3f>& OutSocketTransforms, TOptional<TConstArrayView<int32>> SocketIndices) const override;
	virtual bool ResolveSocketHandleInternal(UObject* ResolvedObject, FName SocketName, FNiagaraSocketHandle& OutHandle) const override;
	virtual bool GetSocketHandleTransformsInternal(UObject* ResolvedObject, TConstArrayView<FNiagaraSocketHandle> SocketHandles, TArrayView<FTransform3f> OutSocketTransforms) const override;
	virtual const USkinnedAsset* GetSkinnedAssetForResolvedObject() const override;
	virtual UObject* GetAssetForResolvedObject() const override;

private:
	/**
	 * Live component space socket / bone transform from the mesh's render implementation, false if it has none (not in a scene yet,
	 * mass-only, no pose yet, unknown name). The only place that reaches the implementation.
	 */
	static bool GetLiveSocketTransform(const mesh_component* MeshComponent, FName SocketName, FTransform& OutTransform);

	/** Live pose from the mesh where it has one, the mesh's reference pose per entry otherwise. Without a live pose every entry is the reference pose. */
	void GetSocketTransformsLivePose(const mesh_component* MeshComponent, const USkeletalMesh* SkeletalMesh, TArray<FTransform3f>& OutSocketTransforms, TOptional<TConstArrayView<int32>> SocketIndices) const;

	/**
	 * Whether a skinned implementation has a live pose. The pose is only produced at the end of the frame the entity enters a scene, so
	 * reads before that are the reference pose. The root bone (the first cached name) is always known to a posed implementation.
	 */
	bool HasLivePose(const mesh_component* MeshComponent) const;

	/** Records whether this read came from the live pose, flagging a change from the previous read for ConsumePoseSourceChanged. */
	void NotePoseSource(bool bLivePose) const;

	/** Reads are const, so the pose source bookkeeping has to be mutable. */
	mutable TOptional<bool> bLastReadWasLivePose;
	mutable bool bPoseSourceChanged = false;
};

/**
 * The shim a Niagara system instance uses to reach its owner, in place of the USceneComponent one it normally gets.
 * Kept outside particle_system_component so every way of hosting the simulation can share it.
 */
class FNiagaraEntitySceneComponentUtils final : public INiagaraSceneComponentUtils
{
public:
	explicit FNiagaraEntitySceneComponentUtils(particle_system_component* OwnerComponent);

	virtual UObject* GetOwner() const override;
	virtual UClass* FindPropertyInterface(UObject* SourceObject, FName InterfaceFullPath) const override;
	virtual void ResolveStaticMesh(bool bRecurseParents, UObject*& OutComponent, UStaticMesh*& OutStaticMesh) const override;
	virtual void ResolveStaticMesh(UObject* ObjectFrom, bool bRecurseParents, UObject*& OutComponent, UStaticMesh*& OutStaticMesh) const override;
	virtual bool GetStaticMeshTransforms(UObject* Component, FTransform& OutComponentTransform, TArray<FTransform>& OutInstanceTransforms) const override;
	virtual FColorVertexBuffer* GetStaticMeshOverrideColors(UObject* Component, int32 LODIndex) const override;
	virtual void ResolveSkinnedMesh(bool bSearchChildren, bool bRecurseParents, UObject*& OutComponent, USkinnedAsset*& OutMesh) const override;
	virtual bool GetComponentToWorld(UObject* Component, FTransform& OutTransform) const override;
	virtual FPrimitiveComponentId GetPrimitiveSceneId(UObject* Component) const override;
	virtual FVector GetPhysicsLinearVelocity(UObject* Component) const override;
	virtual FNiagaraSceneComponentSocketUtils* CreateSocketUtils() const override;

private:
	mesh_component* FindMeshComponent(entity* Entity, bool bRecurseParents) const;
	/**
	 * Like FindMeshComponent, but keeps walking past a mesh_component whose asset is not a skeletal mesh: a static mesh
	 * (or a skinned asset with no entity implementation, such as Chaos cloth) on the way up must not hide a skeletal mesh above it.
	 */
	mesh_component* FindSkeletalMeshComponent(entity* Entity, bool bRecurseParents) const;

	TWeakObjectPtr<particle_system_component> WeakOwnerComponent;
};

}
