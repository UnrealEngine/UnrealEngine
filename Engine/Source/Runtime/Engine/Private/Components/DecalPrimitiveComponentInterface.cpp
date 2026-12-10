// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/DecalPrimitiveComponentInterface.h"
#include "Components/DecalComponent.h"
#include "GameFramework/Actor.h"
#include "SceneProxies/DecalSceneProxy.h"

bool FDecalPrimitiveComponentInterface::IsRenderStateCreated() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->IsRenderStateCreated();
}

bool FDecalPrimitiveComponentInterface::IsRenderStateDirty() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->IsRenderStateDirty();
}

bool FDecalPrimitiveComponentInterface::ShouldCreateRenderState() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->ShouldCreateRenderState();
}

bool FDecalPrimitiveComponentInterface::IsRegistered() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->IsRegistered();
}

bool FDecalPrimitiveComponentInterface::IsUnreachable() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->IsUnreachable();
}

UWorld* FDecalPrimitiveComponentInterface::GetWorld() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetWorld();
}

FSceneInterface* FDecalPrimitiveComponentInterface::GetScene() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetScene();
}

FPrimitiveComponentId FDecalPrimitiveComponentInterface::GetPrimitiveSceneId() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetPrimitiveSceneId();
}

FPrimitiveSceneProxy* FDecalPrimitiveComponentInterface::GetSceneProxy() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetSceneData().SceneProxy;
}

void FDecalPrimitiveComponentInterface::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	UDecalComponent::GetPrimitiveComponent(this)->GetUsedMaterials(OutMaterials, bGetDebugMaterials);
}

void FDecalPrimitiveComponentInterface::MarkRenderStateDirty()
{
	UDecalComponent::GetPrimitiveComponent(this)->MarkRenderStateDirty();
}

void FDecalPrimitiveComponentInterface::DestroyRenderState()
{
	UDecalComponent::GetPrimitiveComponent(this)->DestroyRenderState_Concurrent();
}

void FDecalPrimitiveComponentInterface::CreateRenderState(FRegisterComponentContext* Context)
{
	UDecalComponent::GetPrimitiveComponent(this)->CreateRenderState_Concurrent(Context);
}

void FDecalPrimitiveComponentInterface::PrecachePSOs()
{
	UDecalComponent::GetPrimitiveComponent(this)->PrecachePSOs();
}

FString FDecalPrimitiveComponentInterface::GetName() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetName();
}

FString FDecalPrimitiveComponentInterface::GetFullName() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetFullName();
}

FTransform FDecalPrimitiveComponentInterface::GetTransform() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetComponentTransform();
}

const FBoxSphereBounds& FDecalPrimitiveComponentInterface::GetBounds() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->Bounds;
}

float FDecalPrimitiveComponentInterface::GetLastRenderTimeOnScreen() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetSceneData().GetLastRenderTimeOnScreen();
}

UObject* FDecalPrimitiveComponentInterface::GetUObject()
{
	return UDecalComponent::GetPrimitiveComponent(this);
}

const UObject* FDecalPrimitiveComponentInterface::GetUObject() const
{
	return UDecalComponent::GetPrimitiveComponent(this);
}

UObject* FDecalPrimitiveComponentInterface::GetOwner() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetOwner();
}

FString FDecalPrimitiveComponentInterface::GetOwnerName() const
{
	const UDecalComponent* Component = UDecalComponent::GetPrimitiveComponent(this);

#if ACTOR_HAS_LABELS
	if (Component->GetOwner())
	{
		return Component->GetOwner()->GetActorNameOrLabel();
	}
#endif

	return Component->GetName();
}

FPrimitiveSceneProxy* FDecalPrimitiveComponentInterface::CreateSceneProxy()
{
	UDecalComponent* Component = UDecalComponent::GetPrimitiveComponent(this);
	FDecalSceneProxy* SceneProxy = Component->CreateDecalSceneProxy();
	Component->GetSceneData().SceneProxy = SceneProxy;
	return SceneProxy;
}

FRenderAssetOwnerStreamingState& FDecalPrimitiveComponentInterface::GetStreamingState() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetStreamingState();
}

ULevel* FDecalPrimitiveComponentInterface::GetComponentLevel() const
{
	return UDecalComponent::GetPrimitiveComponent(this)->GetComponentLevel();
}

