// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshEntityComponentImpl_Landscape.h"

#include "AnimationRuntime.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "MassExecutionContext.h"
#include "MeshComponentHelper.h"
#include "MeshEntityComponent.h"
#include "ObjectCacheEventSink.h"
#include "SceneInterface.h"
#include "Assets/AssetTypes.h"
#include "VerseVM/VVMNames.h"


ULandscapeHeightfieldCollisionComponent* UMeshEntityComponentImpl_Landscape::GetLandscapeCollisionComponent() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? Cast<ULandscapeHeightfieldCollisionComponent>(MeshComponent->GetUEAsset()) : nullptr;
}

FTransform UMeshEntityComponentImpl_Landscape::GetTransform() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? MeshComponent->GetTransform() : FTransform();
}

FBoxSphereBounds UMeshEntityComponentImpl_Landscape::ComputeBounds(const FTransform& LocalToWorld) const
{
	if (ULandscapeHeightfieldCollisionComponent* LandscapeCollisionComponent = GetLandscapeCollisionComponent())
	{
		return LandscapeCollisionComponent->CalcBounds(LocalToWorld);
	}

	return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0.f);
}

void UMeshEntityComponentImpl_Landscape::AddToWorld()
{
	if (GetLandscapeCollisionComponent() != nullptr)
	{
		LocalBounds = ComputeBounds(FTransform::Identity);
		GlobalBounds = ComputeBounds(GetTransform());
		bIsAddedToWorld = true;
	}
}

void UMeshEntityComponentImpl_Landscape::RemoveFromWorld()
{
	bIsAddedToWorld = false;
}

void UMeshEntityComponentImpl_Landscape::BeginSimulation()
{
	//Do nothing
}

void UMeshEntityComponentImpl_Landscape::EndSimulation()
{
	//Do nothing
}

UBodySetup* UMeshEntityComponentImpl_Landscape::GetBodySetup() const
{
	return nullptr;  // ULandscapeHeightfieldCollisionComponent doesn't use a UBodySetup
}

void UMeshEntityComponentImpl_Landscape::UpdateMeshTransform(float DeltaTime)
{
	//Do nothing
}

void UMeshEntityComponentImpl_Landscape::SetParameterFromProperty(const FProperty* InProperty)
{
	// No properties managed from verse, currently.
	// if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InProperty))
	// {
	// }
}

void UMeshEntityComponentImpl_Landscape::OnVisualPropertyChanged()
{
}

bool UMeshEntityComponentImpl_Landscape::IsAddedToWorld()
{
	return bIsAddedToWorld;
}

const FBoxSphereBounds& UMeshEntityComponentImpl_Landscape::GetBounds() const
{
	return GlobalBounds;
}

FBoxSphereBounds UMeshEntityComponentImpl_Landscape::GetLocalBounds() const
{
	return LocalBounds;
}

void UMeshEntityComponentImpl_Landscape::PrecachePSOs()
{
	// Never renders.  Do nothing.
}

int32 UMeshEntityComponentImpl_Landscape::GetNumMaterials() const
{
	return 0;
}

int32 UMeshEntityComponentImpl_Landscape::GetMaterialSlotIndex(FName InMaterialSlotName) const
{
	return INDEX_NONE;
}

#if WITH_EDITOR

void UMeshEntityComponentImpl_Landscape::SetRenderAsSelected(bool bInSelected)
{
	//Do nothing
}

void UMeshEntityComponentImpl_Landscape::SetLevelInstanceEditingState(bool bInLevelInstanceEditingState)
{
	//Do nothing
}

void UMeshEntityComponentImpl_Landscape::SetHiddenInEditor(bool bHidden)
{
	//Do nothing
}

bool UMeshEntityComponentImpl_Landscape::IsHiddenInEditor() const
{
	return false;
}

#endif //WITH_EDITOR
