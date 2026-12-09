// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ParticleSystem/ParticleSystemEntitySceneComponentUtils.h"

#include "Entity.h"
#include "MeshEntityComponent.h"
#include "ParticleSystemEntityComponent.h"
#include "TransformEntityComponent.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/StaticMesh.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

#include "MeshEntityComponentImpl.h"

namespace verse
{

FTransform FNiagaraEntitySceneComponentSocketUtils::GetLocalToWorldTransform() const
{
	component* ResolvedComponent = Cast<component>(WeakResolvedObject.Get());
	ResolvedComponent = ResolvedComponent ? ResolvedComponent : Cast<component>(WeakOwnerComponent.Get());

	if (ResolvedComponent)
	{
		if (entity* Entity = ResolvedComponent->GetEntity())
		{
			if (transform_component* TransformComponent = Entity->GetComponentByType<transform_component>())
			{
				// Presentation, not a read by predicted code: Niagara can call this inside Play(), which carries <predicts>.
				return TransformComponent->GetGlobalFTransformUntracked();
			}
		}
	}

	return FTransform::Identity;
}

UObject* FNiagaraEntitySceneComponentSocketUtils::ResolveAttachParentInternal() const
{
	//-TODO: SG components tag support?
	UClass* AttachComponentClass = WeakAttachComponentClass.Get();
	component* AttachComponent = Cast<component>(WeakOwnerComponent.Get());
	if (AttachComponentClass && AttachComponent)
	{
		entity* Entity = AttachComponent->GetEntity();

		while (Entity)
		{
			if (UObject* FoundComponent = Entity->GetComponentByType(AttachComponentClass))
			{
				return FoundComponent;
			}

			// GetParent rather than GetParentNative, like the mesh lookups, so a simulation entity's boundary is respected the same way
			Entity = Entity->GetParent().IsSet() ? Entity->GetParent().GetValue().Get() : nullptr;
		}
	}
	return nullptr;
}

UObject* FNiagaraEntitySceneComponentSocketUtils::ResolveSourceInternal() const
{
	UObject* ResolvedObject = nullptr;
	//-TODO: It's not clear what we should look for in SG world?
	//UObject* ResolvedObject = SourceActor.Get();
	//if (ResolvedObject)
	//{
	//	if (entity* AsEntity = Cast<entity>(ResolvedObject))
	//	{
	//		ResolvedObject = AsActor->GetRootComponent();
	//	}
	//}
	//if (!ResolvedObject)
	{
		ResolvedObject = SourceAsset.Get();
	}
	return ResolvedObject;
}

bool FNiagaraEntitySceneComponentSocketUtils::CacheSocketNamesInternal(UObject* ResolvedObject)
{
	if (mesh_component* MeshComponent = Cast<mesh_component>(ResolvedObject))
	{
		if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
		{
			CacheSocketNamesStaticMesh(StaticMesh);
			return true;
		}
		if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(MeshComponent->GetUEAsset()))
		{
			CacheSocketNamesSkeletalMesh(SkeletalMesh);
			return true;
		}
	}
	return false;
}

void FNiagaraEntitySceneComponentSocketUtils::GetSocketTransformsLivePose(const mesh_component* MeshComponent, const USkeletalMesh* SkeletalMesh, TArray<FTransform3f>& OutSocketTransforms, TOptional<TConstArrayView<int32>> SocketIndices) const
{
	// Without a live pose (not in a scene yet, mass-only for good, or not posed yet) every entry is the reference pose, which one pass over
	// the bones builds far cheaper than walking each entry's parent chain
	const bool bLivePose = HasLivePose(MeshComponent);
	NotePoseSource(bLivePose);
	if (!bLivePose)
	{
		GetSocketTransformsSkeletalMesh(SkeletalMesh, OutSocketTransforms, SocketIndices);
		return;
	}

	// Callers reuse the buffer across frames, so an entry the implementation can not provide (a bone missing from the live pose, a null socket's NAME_None,
	// a name it does not know) falls back to the reference pose rather than keeping a stale value
	auto ReadSocketTransform = [this, MeshComponent, SkeletalMesh, &OutSocketTransforms](int32 SocketIndex)
	{
		if (!OutSocketTransforms.IsValidIndex(SocketIndex))
		{
			return;
		}

		if (!SocketNames.IsValidIndex(SocketIndex))
		{
			OutSocketTransforms[SocketIndex] = FTransform3f::Identity;
			return;
		}

		// A null socket slot is cached as NAME_None, which socket lookups can treat as the component itself
		FTransform SocketTransform;
		if (!SocketNames[SocketIndex].IsNone() && GetLiveSocketTransform(MeshComponent, SocketNames[SocketIndex], SocketTransform))
		{
			OutSocketTransforms[SocketIndex] = FTransform3f(SocketTransform);
			return;
		}

		FTransform3f RefPoseTransform;
		OutSocketTransforms[SocketIndex] = GetRefPoseSocketTransform(SkeletalMesh, SocketIndex, RefPoseTransform) ? RefPoseTransform : FTransform3f::Identity;
	};

	if (SocketIndices.IsSet())
	{
		for (int32 SocketIndex : *SocketIndices)
		{
			ReadSocketTransform(SocketIndex);
		}
	}
	else
	{
		for (int32 SocketIndex = 0; SocketIndex < SocketNames.Num(); ++SocketIndex)
		{
			ReadSocketTransform(SocketIndex);
		}
	}
}


bool FNiagaraEntitySceneComponentSocketUtils::HasLivePose(const mesh_component* MeshComponent) const
{
	FTransform ProbeTransform;
	return !SocketNames.IsEmpty() && GetLiveSocketTransform(MeshComponent, SocketNames[0], ProbeTransform);
}

void FNiagaraEntitySceneComponentSocketUtils::NotePoseSource(bool bLivePose) const
{
	if (bLastReadWasLivePose.IsSet() && bLastReadWasLivePose.GetValue() != bLivePose)
	{
		bPoseSourceChanged = true;
	}
	bLastReadWasLivePose = bLivePose;
}

bool FNiagaraEntitySceneComponentSocketUtils::ConsumePoseSourceChanged()
{
	const bool bChanged = bPoseSourceChanged;
	bPoseSourceChanged = false;
	return bChanged;
}

bool FNiagaraEntitySceneComponentSocketUtils::GetLiveSocketTransform(const mesh_component* MeshComponent, FName SocketName, FTransform& OutTransform)
{
	//-TODO: Read it through IPrimitiveComponent once it exposes GetSocketTransform, and drop the MeshEntityComponentImpl.h include.
	const FMeshEntityComponentImpl* MeshImpl = MeshComponent ? MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>() : nullptr;
	return MeshImpl && MeshImpl->GetSocketTransform(SocketName, OutTransform, /*bWorldSpace*/ false);
}

bool FNiagaraEntitySceneComponentSocketUtils::GetSocketTransformsInternal(UObject* ResolvedObject, TArray<FTransform3f>& OutSocketTransforms, TOptional<TConstArrayView<int32>> SocketIndices) const
{
	if (mesh_component* MeshComponent = Cast<mesh_component>(ResolvedObject))
	{
		if (UStaticMesh* StaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
		{
			GetSocketTransformsStaticMesh(StaticMesh, OutSocketTransforms, SocketIndices);
			return true;
		}
		if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(MeshComponent->GetUEAsset()))
		{
			GetSocketTransformsLivePose(MeshComponent, SkeletalMesh, OutSocketTransforms, SocketIndices);
			return true;
		}
	}

	return false;
}

bool FNiagaraEntitySceneComponentSocketUtils::ResolveSocketHandleInternal(UObject* ResolvedObject, FName SocketName, FNiagaraSocketHandle& OutHandle) const
{
	mesh_component* MeshComponent = Cast<mesh_component>(ResolvedObject);
	if (MeshComponent == nullptr)
	{
		return false;
	}

	if (const USkinnedAsset* SkinnedAsset = Cast<USkinnedAsset>(MeshComponent->GetUEAsset()))
	{
		ResolveSocketHandleSkinnedAsset(SkinnedAsset, SocketName, OutHandle);
	}
	else if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset()))
	{
		ResolveSocketHandleStaticMesh(StaticMesh, SocketName, OutHandle);
	}

	// A mesh component owns the answer even when the name (or the asset) is missing.
	return true;
}

bool FNiagaraEntitySceneComponentSocketUtils::GetSocketHandleTransformsInternal(UObject* ResolvedObject, TConstArrayView<FNiagaraSocketHandle> SocketHandles, TArrayView<FTransform3f> OutSocketTransforms) const
{
	const mesh_component* MeshComponent = Cast<mesh_component>(ResolvedObject);
	const USkinnedAsset* SkinnedAsset = GetSkinnedAssetForResolvedObject();

	// Static mesh sockets come from the asset, which ResolveSocketHandleStaticMesh already baked into each handle's LocalTransform
	if (SkinnedAsset == nullptr)
	{
		return false;
	}

	// Skinned handles without a live pose are all the reference pose, which the base class computes for the whole batch
	const bool bLivePose = HasLivePose(MeshComponent);
	NotePoseSource(bLivePose);
	if (!bLivePose)
	{
		return false;
	}

	for (int32 HandleIndex = 0; HandleIndex < SocketHandles.Num(); ++HandleIndex)
	{
		const FNiagaraSocketHandle& Handle = SocketHandles[HandleIndex];
		if (Handle.SocketIndex == INDEX_NONE)
		{
			OutSocketTransforms[HandleIndex] = FTransform3f::Identity;
			continue;
		}

		// The same by-name read GetSocketTransformsLivePose does, the handle indexes the cached socket list.
		// Names are only cached for static and skeletal meshes, other skinned assets resolve handles from the asset alone.
		FTransform SocketTransform;
		if (SocketNames.IsValidIndex(Handle.SocketIndex) && GetLiveSocketTransform(MeshComponent, SocketNames[Handle.SocketIndex], SocketTransform))
		{
			OutSocketTransforms[HandleIndex] = FTransform3f(SocketTransform);
			continue;
		}

		// A bone missing from the live pose, or a name the implementation does not know: this entry alone falls back to the reference pose
		OutSocketTransforms[HandleIndex] = GetRefPoseHandleTransform(SkinnedAsset, Handle);
	}

	return true;
}

bool FNiagaraEntitySceneComponentSocketUtils::AreSocketTransformsStatic() const
{
	if (mesh_component* MeshComponent = Cast<mesh_component>(WeakResolvedObject.Get()))
	{
		// Static mesh sockets are read from the asset, never the implementation, so they only change with the asset (which recaches).
		// Anything else may animate once its implementation produces a pose, which can be after this is asked, so it is never static.
		return Cast<UStaticMesh>(MeshComponent->GetUEAsset()) != nullptr;
	}
	return FNiagaraSceneComponentSocketUtils::AreSocketTransformsStatic();
}

const USkinnedAsset* FNiagaraEntitySceneComponentSocketUtils::GetSkinnedAssetForResolvedObject() const
{
	if (mesh_component* MeshComponent = Cast<mesh_component>(WeakResolvedObject.Get()))
	{
		return Cast<USkinnedAsset>(MeshComponent->GetUEAsset());
	}
	return FNiagaraSceneComponentSocketUtils::GetSkinnedAssetForResolvedObject();
}

UObject* FNiagaraEntitySceneComponentSocketUtils::GetAssetForResolvedObject() const
{
	if (mesh_component* MeshComponent = Cast<mesh_component>(WeakResolvedObject.Get()))
	{
		return MeshComponent->GetUEAsset();
	}
	return FNiagaraSceneComponentSocketUtils::GetAssetForResolvedObject();
}

//------------------------------------------------------------------------------------------------
//------------------------------------------------------------------------------------------------

FNiagaraEntitySceneComponentUtils::FNiagaraEntitySceneComponentUtils(particle_system_component* OwnerComponent)
	: WeakOwnerComponent(OwnerComponent)
{
}

UObject* FNiagaraEntitySceneComponentUtils::GetOwner() const
{
	return WeakOwnerComponent.Get();
}

UClass* FNiagaraEntitySceneComponentUtils::FindPropertyInterface(UObject* SourceObject, FName InterfaceFullPath) const
{
	UVerseClass* SourceClass = SourceObject ? Cast<UVerseClass>(SourceObject->GetClass()) : nullptr;
	if (SourceClass && SourceClass->Interfaces.Num() > 0)
	{
		FNameBuilder InterfaceFullPathString;
		InterfaceFullPath.ToString(InterfaceFullPathString);
		for (const FImplementedInterface& Interface : SourceClass->Interfaces)
		{
			UVerseClass* InterfaceClass = Cast<UVerseClass>(Interface.Class);
			if (InterfaceClass == nullptr)
			{
				continue;
			}

			FString Path = Verse::Names::Private::UnmangleCasedName(InterfaceClass->MangledPackageVersePath);
			Path.AppendChar('/');
			Path.Append(InterfaceClass->PackageRelativeVersePath);
			if (InterfaceFullPathString.ToString() == Path)
			{
				return InterfaceClass;
			}
		}
	}

	return nullptr;
}

void FNiagaraEntitySceneComponentUtils::ResolveStaticMesh(bool bRecurseParents, UObject*& OutComponent, UStaticMesh*& OutStaticMesh) const
{
	particle_system_component* OwnerComponent = WeakOwnerComponent.Get();
	entity* Entity = OwnerComponent ? OwnerComponent->GetEntity() : nullptr;
	if (Entity)
	{
		if (mesh_component* MeshComponent = FindMeshComponent(Entity, bRecurseParents))
		{
			OutComponent = MeshComponent;
			OutStaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
		}
	}
}

void FNiagaraEntitySceneComponentUtils::ResolveStaticMesh(UObject* ObjectFrom, bool bRecurseParents, UObject*& OutComponent, UStaticMesh*& OutStaticMesh) const
{
	if (entity* Entity = Cast<entity>(ObjectFrom))
	{
		if (mesh_component* MeshComponent = FindMeshComponent(Entity, bRecurseParents))
		{
			OutComponent = MeshComponent;
			OutStaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
		}
	}
	else if (mesh_component* MeshComponent = Cast<mesh_component>(ObjectFrom))
	{
		OutComponent = MeshComponent;
		OutStaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
	}
	else
	{
		OutComponent = nullptr;
		OutStaticMesh = Cast<UStaticMesh>(ObjectFrom);
	}
}

bool FNiagaraEntitySceneComponentUtils::GetStaticMeshTransforms(UObject* Component, FTransform& OutComponentTransform, TArray<FTransform>& OutInstanceTransforms) const
{
	mesh_component* MeshComponent = Cast<mesh_component>(Component);
	if (!MeshComponent)
	{
		return false;
	}

	entity* Entity = MeshComponent->GetEntity();
	transform_component* TransformComponent = Entity ? Entity->GetComponentByType<transform_component>() : nullptr;
	if (!TransformComponent)
	{
		return false;
	}

	// Presentation, not a read by predicted code: a system that samples the mesh calls this as it initializes inside Play(), which carries <predicts>.
	OutComponentTransform = TransformComponent->GetGlobalFTransformUntracked();
	OutInstanceTransforms.Empty();

	return true;
}

FColorVertexBuffer* FNiagaraEntitySceneComponentUtils::GetStaticMeshOverrideColors(UObject* Component, int32 LODIndex) const
{
	return nullptr;
}

void FNiagaraEntitySceneComponentUtils::ResolveSkinnedMesh(bool bSearchChildren, bool bRecurseParents, UObject*& OutComponent, USkinnedAsset*& OutMesh) const
{
	// OptionalComponentClass and ComponentTags are deliberately not applied: no entity satisfies a
	// USkinnedMeshComponent subclass test, and Scene Graph components carry no tags yet.
	// Only skeletal meshes are resolved: they are the only skinned assets with an entity implementation (and so a pose) and a socket
	// list, so any other skinned asset would be stuck on its reference pose.
	particle_system_component* OwnerComponent = WeakOwnerComponent.Get();
	entity* Entity = OwnerComponent ? OwnerComponent->GetEntity() : nullptr;
	if (Entity == nullptr)
	{
		return;
	}

	mesh_component* FoundMeshComponent = nullptr;
	if (bSearchChildren)
	{
		// Stands in for the attach component's GetChildComponent loop, so it stays one level deep the way that does.
		// Iterated in place as this runs every tick from ResetRequired, and GetEntities() builds an array.
		FForEachEntityHelper::ForEachEntity(TNotNull<entity*>(Entity), [&FoundMeshComponent](TNotNull<entity*> ChildEntity)
		{
			mesh_component* MeshComponent = ChildEntity->GetComponentByType<mesh_component>();
			if (IsValid(MeshComponent) && Cast<USkeletalMesh>(MeshComponent->GetUEAsset()))
			{
				FoundMeshComponent = MeshComponent;
				return false;
			}
			return true;
		});
	}
	else
	{
		FoundMeshComponent = FindSkeletalMeshComponent(Entity, bRecurseParents);
	}

	if (FoundMeshComponent)
	{
		OutComponent = FoundMeshComponent;
		OutMesh = Cast<USkeletalMesh>(FoundMeshComponent->GetUEAsset());
	}
}

bool FNiagaraEntitySceneComponentUtils::GetComponentToWorld(UObject* Component, FTransform& OutTransform) const
{
	component* EntityComponent = Cast<component>(Component);
	entity* Entity = EntityComponent ? EntityComponent->GetEntity() : nullptr;
	transform_component* TransformComponent = Entity ? Entity->GetComponentByType<transform_component>() : nullptr;
	if (TransformComponent == nullptr)
	{
		return false;
	}

	// Presentation, not a read by predicted code: a system that samples the skeletal mesh calls this as it initializes inside Play(), which carries <predicts>.
	OutTransform = TransformComponent->GetGlobalFTransformUntracked();
	return true;
}

FPrimitiveComponentId FNiagaraEntitySceneComponentUtils::GetPrimitiveSceneId(UObject* Component) const
{
	return FPrimitiveComponentId();
}

FVector FNiagaraEntitySceneComponentUtils::GetPhysicsLinearVelocity(UObject* Component) const
{
	return FVector::ZeroVector;
}

FNiagaraSceneComponentSocketUtils* FNiagaraEntitySceneComponentUtils::CreateSocketUtils() const
{
	return new FNiagaraEntitySceneComponentSocketUtils(WeakOwnerComponent);
}

mesh_component* FNiagaraEntitySceneComponentUtils::FindMeshComponent(entity* Entity, bool bRecurseParents) const
{
	while (Entity)
	{
		if (mesh_component* MeshComponent = Entity->GetComponentByType<mesh_component>())
		{
			return MeshComponent;
		}

		Entity = bRecurseParents && Entity->GetParent().IsSet() ? Entity->GetParent().GetValue().Get() : nullptr;
	}

	return nullptr;
}

mesh_component* FNiagaraEntitySceneComponentUtils::FindSkeletalMeshComponent(entity* Entity, bool bRecurseParents) const
{
	// IsValid skips a mesh component flagged as garbage but still attached until GC, so owner checks see it as gone rather than re-finding it
	while (Entity)
	{
		mesh_component* MeshComponent = Entity->GetComponentByType<mesh_component>();
		if (IsValid(MeshComponent) && Cast<USkeletalMesh>(MeshComponent->GetUEAsset()))
		{
			return MeshComponent;
		}

		Entity = bRecurseParents && Entity->GetParent().IsSet() ? Entity->GetParent().GetValue().Get() : nullptr;
	}

	return nullptr;
}

}
