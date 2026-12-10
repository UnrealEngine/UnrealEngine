// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Decals/DecalBatching.h"

#include "Decals/DecalDesc.h"
#include "HAL/ThreadSafeCounter.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamPrimitiveUtils.h"

namespace UE::Decal::Batching
{
	bool CanBatch(FDecalDesc const& InDesc, const bool bInAddressedIndividually)
	{
		if (bInAddressedIndividually)
		{
			return false;
		}
		// Owner-see is per primitive (visibility relevance), and gameplay addresses those decals individually.
		if (InDesc.bOnlyOwnerSee || InDesc.bOwnerNoSee)
		{
			return false;
		}
		return true;
	}

	FBatchKey MakeBatchKey(FDecalDesc const& InDesc, const uint64 InGroupId)
	{
		FBatchKey Key;
		Key.Material = FDecalSceneProxy::GetEffectiveDecalMaterial(InDesc.DecalMaterial);
		Key.GroupId = InGroupId;
		Key.SortOrder = InDesc.SortOrder;
		Key.bDrawInGame = InDesc.bDrawInGame;
		Key.bDrawInEditor = InDesc.bDrawInEditor;
		Key.bMirrored = InDesc.TransformWithDecalScale.GetDeterminant() < 0.0f;
		return Key;
	}

	TArray<TArray<int32>> MakeGroups(TConstArrayView<TOptional<FBatchKey>> InKeys)
	{
		TArray<TArray<int32>> Groups;
		TMap<FBatchKey, int32> KeyToGroup;
		for (int32 Index = 0; Index < InKeys.Num(); ++Index)
		{
			if (!InKeys[Index].IsSet())
			{
				Groups.AddDefaulted_GetRef().Add(Index);
				continue;
			}

			// Copy the group index out before Add, the map is not touched again for this key.
			const int32* ExistingGroup = KeyToGroup.Find(InKeys[Index].GetValue());
			if (ExistingGroup)
			{
				Groups[*ExistingGroup].Add(Index);
				continue;
			}

			const int32 NewGroup = Groups.Num();
			Groups.AddDefaulted_GetRef().Add(Index);
			KeyToGroup.Add(InKeys[Index].GetValue(), NewGroup);
		}
		return Groups;
	}

	FDecalInstance MakeInstance(FDecalDesc const& InDesc, FVector const& InPrimitiveOrigin, const float InSpawnTime)
	{
		FDecalInstance Instance;
		FTransform DecalToPrimitive = InDesc.TransformWithDecalScale;
		DecalToPrimitive.SetLocation(DecalToPrimitive.GetLocation() - InPrimitiveOrigin);
		// The transform already holds the decal size.
		Instance.LocalToPrimitive = FDecalInstance::MakeLocalToPrimitive(DecalToPrimitive, FVector::OneVector);
		Instance.Color = InDesc.DecalColor;
		Instance.FadeScreenSize = InDesc.FadeScreenSize;
		if (InDesc.bShouldFade)
		{
			Instance.LifetimeFade = FDecalLifetimeFade::Make(InSpawnTime, InDesc.FadeDuration, InDesc.FadeStartDelay, InDesc.FadeInDuration, InDesc.FadeInStartDelay);
		}
		return Instance;
	}
}

namespace UE::Decal::Batching::Private
{
	static FThreadSafeCounter GNumLiveDecalPrimitives;
}

int32 FDecalPrimitive::GetNumLive()
{
	return UE::Decal::Batching::Private::GNumLiveDecalPrimitives.GetValue();
}

void FDecalPrimitive::InitOwnerFields(FDecalPrimitiveSceneProxyDesc& OutProxyDesc, FSceneInterface& InScene, FPrimitiveComponentId InComponentId, FOwnerInfo const& InOwnerInfo)
{
	OutProxyDesc.Component = InOwnerInfo.PrimitiveUObject;
	OutProxyDesc.Owner = InOwnerInfo.Owner;
	OutProxyDesc.PrimitiveComponentInterface = InOwnerInfo.PrimitiveComponentInterface;
	OutProxyDesc.Scene = &InScene;
	OutProxyDesc.World = InScene.GetWorld();
	OutProxyDesc.FeatureLevel = InScene.GetFeatureLevel();
	// Also the sort key tie break between primitives (deterministic, not a pointer).
	OutProxyDesc.ComponentId = InComponentId;
#if STATS
	OutProxyDesc.StatId = InOwnerInfo.StatId;
#endif
}

FDecalPrimitive* FDecalPrimitive::CreateSingle(FSceneInterface& InScene, FDecalDesc const& InDecalDesc, const float InSpawnTime, FOwnerInfo const& InOwnerInfo)
{
	FDecalPrimitive* Primitive = new FDecalPrimitive();
	Primitive->Scene = &InScene;
	Primitive->bBatched = false;
	Primitive->PrimitiveOrigin = InDecalDesc.TransformWithDecalScale.GetLocation();

	FDecalDesc DecalDesc = InDecalDesc;
	DecalDesc.InitializationWorldTimeSeconds = InSpawnTime;

	FDecalPrimitiveSceneProxyDesc ProxyDesc;
	FDecalSceneProxy::InitProxyDesc(DecalDesc, ProxyDesc);
	InitOwnerFields(ProxyDesc, InScene, Primitive->SceneData.PrimitiveSceneId, InOwnerInfo);

	FDecalSceneProxy* Proxy = new FDecalSceneProxy(ProxyDesc, DecalDesc);
	Primitive->Register(Proxy, FDecalSceneProxy::GetUnitBoxLocalBounds(), InDecalDesc.TransformWithDecalScale.ToMatrixWithScale(), InOwnerInfo);
	return Primitive;
}

FDecalPrimitive* FDecalPrimitive::CreateBatched(FSceneInterface& InScene, FDecalDesc const& InDecalDesc, FVector const& InPrimitiveOrigin, TArray<FDecalInstance>&& InInstances, FOwnerInfo const& InOwnerInfo)
{
	check(!InInstances.IsEmpty());
	FDecalPrimitive* Primitive = new FDecalPrimitive();
	Primitive->Scene = &InScene;
	Primitive->bBatched = true;
	Primitive->PrimitiveOrigin = InPrimitiveOrigin;
	Primitive->Instances = MoveTemp(InInstances);

	// Mirrored decals batch apart (FBatchKey::bMirrored). The primitive transform carries the mirroring so the cached
	// draw culls the right faces, and the instances are stored un-mirrored relative to it.
	Primitive->bMirroredPrimitive = Primitive->Instances[0].LocalToPrimitive.Determinant() < 0.0f;
	Primitive->UnmirrorInstances(Primitive->Instances);
	const FMatrix PrimitiveToWorld = Primitive->bMirroredPrimitive ? FScaleMatrix(FVector(-1.0, 1.0, 1.0)) * FTranslationMatrix(InPrimitiveOrigin) : FMatrix(FTranslationMatrix(InPrimitiveOrigin));

	FDecalPrimitiveSceneProxyDesc ProxyDesc;
	FDecalSceneProxy::InitProxyDesc(InDecalDesc, ProxyDesc);
	ProxyDesc.Instances = Primitive->Instances;
	InitOwnerFields(ProxyDesc, InScene, Primitive->SceneData.PrimitiveSceneId, InOwnerInfo);

	FDecalSceneProxy* Proxy = new FDecalSceneProxy(ProxyDesc, InDecalDesc);
	Primitive->Register(Proxy, FDecalSceneProxy::GetInstancesLocalBounds(Primitive->Instances), PrimitiveToWorld, InOwnerInfo);
	return Primitive;
}

void FDecalPrimitive::UnmirrorInstances(TArrayView<FDecalInstance> InOutInstances) const
{
	if (!bMirroredPrimitive)
	{
		return;
	}
	// LocalToPrimitive * Mirror * (Mirror * Translation) is the original LocalToPrimitive * Translation.
	const FMatrix44f Mirror(FScaleMatrix(FVector(-1.0, 1.0, 1.0)));
	for (FDecalInstance& Instance : InOutInstances)
	{
		Instance.LocalToPrimitive = Instance.LocalToPrimitive * Mirror;
	}
}

void FDecalPrimitive::Register(FDecalSceneProxy* InProxy, FBoxSphereBounds const& InLocalBounds, FMatrix const& InPrimitiveToWorld, FOwnerInfo const& InOwnerInfo)
{
	SceneData.SceneProxy = InProxy;

	SceneDesc.ProxyDesc = nullptr;
	SceneDesc.PrimitiveComponentInterface = InOwnerInfo.PrimitiveComponentInterface;
	SceneDesc.PrimitiveSceneData = &SceneData;
	SceneDesc.SceneProxy = InProxy;
	SceneDesc.Mobility = EComponentMobility::Movable;
	SceneDesc.LocalBounds = InLocalBounds;
	SceneDesc.Bounds = InLocalBounds.TransformBy(InPrimitiveToWorld);
	SceneDesc.RenderMatrix = InPrimitiveToWorld;
	SceneDesc.AttachmentRootPosition = InPrimitiveToWorld.GetOrigin();
	SceneDesc.PrimitiveUObject = InOwnerInfo.PrimitiveUObject;
	SceneDesc.World = Scene->GetWorld();
	SceneDesc.SourceTypeId = UE::StateStream::GetSourceTypeId<FDecalPrimitive>();

	UE::StateStream::Primitive::CreateSceneProxy(Scene->GetWorld(), &SceneDesc);
	UE::Decal::Batching::Private::GNumLiveDecalPrimitives.Increment();
}

void FDecalPrimitive::RemoveAndDelete(FDecalPrimitive* InPrimitive)
{
	if (!InPrimitive)
	{
		return;
	}

	if (InPrimitive->SceneData.SceneProxy && InPrimitive->Scene)
	{
		UE::StateStream::Primitive::ReleaseSceneProxy(&InPrimitive->SceneDesc);
		InPrimitive->Scene->ReleasePrimitive(&InPrimitive->SceneDesc);
		UE::Decal::Batching::Private::GNumLiveDecalPrimitives.Decrement();
	}

	// The render thread releases the primitive before it runs this, the primitive scene info data must outlive that. The remove command
	// queued above takes the primitive out at the next scene update, which every render starts with, and nothing reads its scene data
	// before then: the owner may go once that command ran, whichever tick the entity's release lands in.
	ENQUEUE_RENDER_COMMAND(FDeleteDecalPrimitive)(
		[InPrimitive](FRHICommandListBase&)
		{
			delete InPrimitive;
		});
}

void FDecalPrimitive::UpdateTransform(FTransform const& InTransformWithDecalScale)
{
	if (bBatched || !Scene || !SceneData.SceneProxy)
	{
		return;
	}

	const FMatrix DecalToWorld = InTransformWithDecalScale.ToMatrixWithScale();
	PrimitiveOrigin = DecalToWorld.GetOrigin();
	SceneDesc.RenderMatrix = DecalToWorld;
	SceneDesc.AttachmentRootPosition = PrimitiveOrigin;
	SceneDesc.Bounds = SceneDesc.LocalBounds.TransformBy(DecalToWorld);
	UE::StateStream::Primitive::UpdatePrimitiveTransform(*Scene, &SceneDesc);
}

void FDecalPrimitive::UpdateInstances(const int32 InFirstInstance, TArray<FDecalInstance>&& InInstances)
{
	if (!Scene || InInstances.IsEmpty())
	{
		return;
	}

	if (!bBatched)
	{
		if (InFirstInstance != 0 || InInstances.Num() != 1)
		{
			return;
		}
		// The decal transform is the primitive transform.
		InInstances[0].LocalToPrimitive = FMatrix44f::Identity;
		FDecalSceneProxy::UpdateInstances(*Scene, SceneDesc,0, MoveTemp(InInstances));
		return;
	}

	if (InFirstInstance < 0 || InFirstInstance > Instances.Num())
	{
		return;
	}
	// Subtract, the sum of the two could overflow.
	if (InInstances.Num() > Instances.Num() - InFirstInstance)
	{
		return;
	}

	UnmirrorInstances(InInstances);

	FBox LocalBox = SceneDesc.LocalBounds.GetBox();
	bool bGrow = false;
	for (int32 Index = 0; Index < InInstances.Num(); ++Index)
	{
		Instances[InFirstInstance + Index] = InInstances[Index];
		const FBox InstanceBox = FDecalSceneProxy::GetUnitBoxLocalBounds().GetBox().TransformBy(FMatrix(InInstances[Index].LocalToPrimitive));
		if (!LocalBox.IsInsideOrOn(InstanceBox))
		{
			LocalBox += InstanceBox;
			bGrow = true;
		}
	}

	// Grow the bounds first: the instance update captures them from SceneDesc and the renderer applies it after the
	// transform update, stale bounds would overwrite the grown ones.
	if (bGrow)
	{
		// Grow only, the primitive bounds shrink when the owner re-creates the primitive.
		SceneDesc.LocalBounds = FBoxSphereBounds(LocalBox);
		SceneDesc.Bounds = SceneDesc.LocalBounds.TransformBy(SceneDesc.RenderMatrix);
	}

	FDecalSceneProxy::UpdateInstances(*Scene, SceneDesc,InFirstInstance, MoveTemp(InInstances));

	if (bGrow)
	{
		UE::StateStream::Primitive::UpdatePrimitiveTransform(*Scene, &SceneDesc);
	}
}
