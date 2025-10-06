// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoPrimitiveComponentInterface.h"
#include "FastGeoPrimitiveComponent.h"
#include "FastGeoContainer.h"
#include "Materials/MaterialInterface.h"

bool FFastGeoPrimitiveComponentInterface::IsRenderStateCreated() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->IsRenderStateCreated();
}

bool FFastGeoPrimitiveComponentInterface::IsRenderStateDirty() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->IsRenderStateDirty();
}

bool FFastGeoPrimitiveComponentInterface::ShouldCreateRenderState() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->ShouldCreateRenderState();
}

bool FFastGeoPrimitiveComponentInterface::IsRegistered() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->IsRegistered();
}

bool FFastGeoPrimitiveComponentInterface::IsUnreachable() const
{
	const UObject* Owner = GetOwner();
	return !Owner || Owner->IsUnreachable();
}

UWorld* FFastGeoPrimitiveComponentInterface::GetWorld() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->GetWorld();
}

FSceneInterface* FFastGeoPrimitiveComponentInterface::GetScene() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->GetScene();
}

FPrimitiveSceneProxy* FFastGeoPrimitiveComponentInterface::GetSceneProxy() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->GetSceneProxy();
}

void FFastGeoPrimitiveComponentInterface::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->GetUsedMaterials(OutMaterials, bGetDebugMaterials);
}

void FFastGeoPrimitiveComponentInterface::GetStreamableRenderAssetInfo(TArray<FStreamingRenderAssetPrimitiveInfo>& StreamableRenderAssets) const
{
}

void FFastGeoPrimitiveComponentInterface::MarkRenderStateDirty()
{
	FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->MarkRenderStateDirty();
}

void FFastGeoPrimitiveComponentInterface::DestroyRenderState()
{
	FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->DestroyRenderState(nullptr);
}

void FFastGeoPrimitiveComponentInterface::CreateRenderState(FRegisterComponentContext* Context)
{
	FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->CreateRenderState(Context);
}

FString FFastGeoPrimitiveComponentInterface::GetName() const
{
	return GetNameSafe(GetUObject());
}

FString FFastGeoPrimitiveComponentInterface::GetFullName() const
{
	return GetFullNameSafe(GetUObject());
}

FTransform FFastGeoPrimitiveComponentInterface::GetTransform() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->GetComponentTransform();
}

FBoxSphereBounds FFastGeoPrimitiveComponentInterface::GetBounds() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->GetBounds();
}

float FFastGeoPrimitiveComponentInterface::GetLastRenderTimeOnScreen() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->GetLastRenderTimeOnScreen();
}

void FFastGeoPrimitiveComponentInterface::GetPrimitiveStats(FPrimitiveStats& PrimitiveStats) const
{
}

UObject* FFastGeoPrimitiveComponentInterface::GetUObject()
{
	return GetOwner();
}

const UObject* FFastGeoPrimitiveComponentInterface::GetUObject() const
{
	return GetOwner();
}

UObject* FFastGeoPrimitiveComponentInterface::GetOwner() const
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->GetOwnerContainer();
}

FString FFastGeoPrimitiveComponentInterface::GetOwnerName() const
{
	return GetNameSafe(GetOwner());
}

FPrimitiveSceneProxy* FFastGeoPrimitiveComponentInterface::CreateSceneProxy()
{
	return FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->CreateSceneProxy();
}

void FFastGeoPrimitiveComponentInterface::PrecachePSOs()
{
	FFastGeoPrimitiveComponent::GetPrimitiveComponent(this)->PrecachePSOs();
}

HHitProxy* FFastGeoPrimitiveComponentInterface::CreatePrimitiveHitProxies(TArray<TRefCountPtr<HHitProxy> >& OutHitProxies)
{
	return nullptr;
}

#if WITH_EDITOR
HHitProxy* FFastGeoPrimitiveComponentInterface::CreateMeshHitProxy(int32 SectionIndex, int32 MaterialIndex)
{
	return nullptr;
}
#endif