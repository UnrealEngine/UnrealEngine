// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraSceneComponentSocketUtils.h"
#include "NiagaraComponent.h"
#include "NiagaraSystemInstance.h"

#include "Components/SceneComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"

class FNiagaraActorSceneComponentSocketUtils final : public FNiagaraSceneComponentSocketUtils
{
public:
	explicit FNiagaraActorSceneComponentSocketUtils(TWeakObjectPtr<UObject> InWeakOwnerComponent)
		: FNiagaraSceneComponentSocketUtils(InWeakOwnerComponent)
	{
	}

	virtual FTransform GetLocalToWorldTransform() const override
	{
		USceneComponent* SceneComponent = Cast<USceneComponent>(WeakResolvedObject.Get());
		if (SceneComponent == nullptr)
		{
			SceneComponent = Cast<USceneComponent>(WeakOwnerComponent.Get());
		}
		return SceneComponent ? SceneComponent->GetComponentToWorld() : FTransform::Identity;
	}

	virtual bool AreSocketTransformsStatic() const override
	{
		if (Cast<USceneComponent>(WeakResolvedObject.Get()))
		{
			return false;
		}
		return FNiagaraSceneComponentSocketUtils::AreSocketTransformsStatic();
	}

protected:
	virtual UObject* ResolveAttachParentInternal() const override
	{
		USceneComponent* AttachComponent = Cast<USceneComponent>(WeakOwnerComponent.Get());
		if (AttachComponent && AttachComponent->IsA<UNiagaraComponent>())
		{
			AttachComponent = AttachComponent->GetAttachParent();
		}

		// Look for the first viable component that satisfies the class and tag
		UClass* AttachComponentClass = WeakAttachComponentClass.Get();
		if (AttachComponentClass || !AttachComponentTag.IsNone())
		{
			while (AttachComponent)
			{
				if ((!AttachComponentClass || AttachComponent->IsA(AttachComponentClass)) &&
					(AttachComponentTag.IsNone() || AttachComponent->ComponentHasTag(AttachComponentTag)))
				{
					break;
				}
				AttachComponent = AttachComponent->GetAttachParent();
			}
		}

		return AttachComponent;
	}

	virtual UObject* ResolveSourceInternal() const override
	{
		UObject* ResolvedObject = SourceActor.Get();
		if (ResolvedObject)
		{
			if (AActor* AsActor = Cast<AActor>(ResolvedObject))
			{
				ResolvedObject = AsActor->GetRootComponent();
			}
		}
		if (!ResolvedObject)
		{
			ResolvedObject = SourceAsset.Get();
		}
		return ResolvedObject;
	}

	virtual bool CacheSocketNamesInternal(UObject* ResolvedObject) override
	{
		if (USceneComponent* SceneComponent = Cast<USceneComponent>(ResolvedObject))
		{
			SocketNames = SceneComponent->GetAllSocketNames();
			return true;
		}
		return false;
	}

	virtual bool GetSocketTransformsInternal(UObject* ResolvedObject, TArray<FTransform3f>&OutSocketTransforms, TOptional<TConstArrayView<int32>> SocketIndices) const override
	{
		if (USceneComponent* SceneComponent = Cast<USceneComponent>(ResolvedObject))
		{
			const bool bIndirect = SocketIndices.IsSet();
			const int32 NumIndices = bIndirect ? SocketIndices.GetValue().Num() : SocketNames.Num();
			for (int iIndex = 0; iIndex < NumIndices; ++iIndex)
			{
				const int32 iSocketIndex = bIndirect ? SocketIndices.GetValue()[iIndex] : iIndex;
				if (!OutSocketTransforms.IsValidIndex(iSocketIndex))
				{
					continue;
				}

				// Callers reuse the buffer across frames, so reset rather than left holding a stale value
				if (SocketNames.IsValidIndex(iSocketIndex))
				{
					const FTransform SocketTransform = SceneComponent->GetSocketTransform(SocketNames[iSocketIndex], ERelativeTransformSpace::RTS_Component);
					OutSocketTransforms[iSocketIndex] = FTransform3f(SocketTransform);
				}
				else
				{
					OutSocketTransforms[iSocketIndex] = FTransform3f::Identity;
				}
			}

			return true;
		}
		return false;
	}

	// Skinned handles evaluate from BoneIndex / LocalTransform, SocketIndex only marks the name as found. The cached list can disagree with the
	// live lookup (socket overrides, a mesh change not yet recached), so a found name missing from it gets past-the-end rather than INDEX_NONE.
	int32 FoundSocketIndex(FName FoundName) const
	{
		const int32 Index = SocketNames.IndexOfByKey(FoundName);
		return Index != INDEX_NONE ? Index : SocketNames.Num();
	}

	// Whether GetBoneTransform has a pose to read BoneIndex from, rather than certainly returning identity. Only rejects the cases that can
	// never produce a pose; followers are otherwise left to GetBoneTransform, which also reconstructs bones missing from the leader.
	static bool IsBoneInPose(const USkinnedMeshComponent* SkinnedComponent, const USkinnedMeshComponent* PoseComponent, int32 BoneIndex)
	{
		const int32 NumPoseTransforms = PoseComponent->GetNumComponentSpaceTransforms();

		// Without a leader GetBoneTransform only bounds checks the component's own transforms, so registration does not matter here
		if (PoseComponent == SkinnedComponent)
		{
			return BoneIndex >= 0 && BoneIndex < NumPoseTransforms;
		}

		// Make sure that the PoseComponent is registered, as if it's a LeaderComponent setup that's required for AreBoneTransformsValid()
		return NumPoseTransforms > 0 && PoseComponent->IsRegistered() && SkinnedComponent->GetLeaderBoneMap().IsValidIndex(BoneIndex);
	}

	virtual bool ResolveSocketHandleInternal(UObject* ResolvedObject, FName SocketName, FNiagaraSocketHandle& OutHandle) const override
	{
		if (const USkinnedMeshComponent* SkinnedComponent = Cast<USkinnedMeshComponent>(ResolvedObject))
		{
			// GetSocketInfoByName only knows sockets, bones have to be looked up separately
			FTransform SocketLocalTransform;
			int32 BoneIndex = INDEX_NONE;
			if (const USkeletalMeshSocket* Socket = SkinnedComponent->GetSocketInfoByName(SocketName, SocketLocalTransform, BoneIndex))
			{
				// Socket overrides can redirect the requested name, only the socket actually found is in the socket list
				OutHandle.SocketIndex = FoundSocketIndex(Socket->SocketName);
				OutHandle.BoneIndex = BoneIndex;
				// A socket on a bone this mesh lacks has a bone-relative transform the engine skips too, so it is not passed off as component space
				OutHandle.LocalTransform = BoneIndex != INDEX_NONE ? FTransform3f(SocketLocalTransform) : FTransform3f::Identity;
			}
			else
			{
				BoneIndex = SkinnedComponent->GetBoneIndex(SocketName);
				if (BoneIndex != INDEX_NONE)
				{
					OutHandle.SocketIndex = FoundSocketIndex(SocketName);
					OutHandle.BoneIndex = BoneIndex;
					OutHandle.LocalTransform = FTransform3f::Identity;
				}
			}
			return true;
		}

		if (Cast<USceneComponent>(ResolvedObject))
		{
			OutHandle.SocketIndex = SocketNames.IndexOfByKey(SocketName);
			OutHandle.bEvaluateByName = OutHandle.SocketIndex != INDEX_NONE;
			return true;
		}

		return false;
	}

	virtual bool GetSocketHandleTransformsInternal(UObject* ResolvedObject, TConstArrayView<FNiagaraSocketHandle> SocketHandles, TArrayView<FTransform3f> OutSocketTransforms) const override
	{
		const USceneComponent* SceneComponent = Cast<USceneComponent>(ResolvedObject);
		if (SceneComponent == nullptr)
		{
			return false;
		}

		const USkinnedMeshComponent* SkinnedComponent = Cast<USkinnedMeshComponent>(SceneComponent);

		// GetBoneTransform returns identity when there is no pose to read, which would pass a bone-relative LocalTransform off as component space
		const USkinnedMeshComponent* PoseComponent = SkinnedComponent ? SkinnedComponent->LeaderPoseComponent.Get() : nullptr;
		PoseComponent = PoseComponent ? PoseComponent : SkinnedComponent;
		const bool bHasPose = PoseComponent != nullptr;
		const USkinnedAsset* SkinnedAsset = SkinnedComponent ? SkinnedComponent->GetSkinnedAsset() : nullptr;

		for (int32 iHandle = 0; iHandle < SocketHandles.Num(); ++iHandle)
		{
			const FNiagaraSocketHandle& Handle = SocketHandles[iHandle];
			if (Handle.SocketIndex == INDEX_NONE)
			{
				OutSocketTransforms[iHandle] = FTransform3f::Identity;
			}
			else if (Handle.bEvaluateByName)
			{
				const FName SocketName = SocketNames.IsValidIndex(Handle.SocketIndex) ? SocketNames[Handle.SocketIndex] : NAME_None;
				OutSocketTransforms[iHandle] = FTransform3f(SceneComponent->GetSocketTransform(SocketName, ERelativeTransformSpace::RTS_Component));
			}
			else if (SkinnedComponent && Handle.BoneIndex != INDEX_NONE)
			{
				const bool bBoneInPose = bHasPose && IsBoneInPose(SkinnedComponent, PoseComponent, Handle.BoneIndex);
				OutSocketTransforms[iHandle] = bBoneInPose
					? Handle.LocalTransform * FTransform3f(SkinnedComponent->GetBoneTransform(Handle.BoneIndex, FTransform::Identity))
					: GetRefPoseHandleTransform(SkinnedAsset, Handle);
			}
			else
			{
				OutSocketTransforms[iHandle] = Handle.LocalTransform;
			}
		}
		return true;
	}

	virtual const USkinnedAsset* GetSkinnedAssetForResolvedObject() const override
	{
		if (const USkinnedMeshComponent* SkinnedComponent = Cast<USkinnedMeshComponent>(WeakResolvedObject.Get()))
		{
			return SkinnedComponent->GetSkinnedAsset();
		}
		return FNiagaraSceneComponentSocketUtils::GetSkinnedAssetForResolvedObject();
	}

	virtual UObject* GetAssetForResolvedObject() const override
	{
		UObject* ResolvedObject = WeakResolvedObject.Get();
		if (const USkinnedMeshComponent* SkinnedComponent = Cast<USkinnedMeshComponent>(ResolvedObject))
		{
			return SkinnedComponent->GetSkinnedAsset();
		}
		if (const UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(ResolvedObject))
		{
			return StaticMeshComponent->GetStaticMesh();
		}
		return FNiagaraSceneComponentSocketUtils::GetAssetForResolvedObject();
	}
};
