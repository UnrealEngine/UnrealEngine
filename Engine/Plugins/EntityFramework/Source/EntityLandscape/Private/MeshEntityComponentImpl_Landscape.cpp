// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshEntityComponentImpl_Landscape.h"

#include "AnimationRuntime.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "Mass/ExecutionContext.h"
#include "MeshComponentHelper.h"
#include "MeshEntityComponent.h"
#include "ObjectCacheEventSink.h"
#include "SceneInterface.h"
#include "Assets/AssetTypes.h"
#include "VerseVM/VVMNames.h"


ULandscapeHeightfieldCollisionComponent* FMeshEntityComponentImpl_Landscape::GetLandscapeCollisionComponent() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? Cast<ULandscapeHeightfieldCollisionComponent>(MeshComponent->GetUEAsset()) : nullptr;
}

FTransform FMeshEntityComponentImpl_Landscape::GetTransform() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? MeshComponent->GetTransform() : FTransform();
}

FBoxSphereBounds FMeshEntityComponentImpl_Landscape::ComputeBounds(const FTransform& LocalToWorld) const
{
	if (ULandscapeHeightfieldCollisionComponent* LandscapeCollisionComponent = GetLandscapeCollisionComponent())
	{
		return LandscapeCollisionComponent->CalcBounds(LocalToWorld);
	}

	return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0.f);
}

void FMeshEntityComponentImpl_Landscape::AddToWorld()
{
	if (GetLandscapeCollisionComponent() != nullptr)
	{
		LocalBounds = ComputeBounds(FTransform::Identity);
		GlobalBounds = ComputeBounds(GetTransform());
		bIsAddedToWorld = true;
	}
}

void FMeshEntityComponentImpl_Landscape::RemoveFromWorld()
{
	bIsAddedToWorld = false;
}

void FMeshEntityComponentImpl_Landscape::BeginSimulation()
{
	//Do nothing
}

void FMeshEntityComponentImpl_Landscape::EndSimulation()
{
	//Do nothing
}

UBodySetup* FMeshEntityComponentImpl_Landscape::GetBodySetup() const
{
	return nullptr;  // ULandscapeHeightfieldCollisionComponent doesn't use a UBodySetup
}

void FMeshEntityComponentImpl_Landscape::SetParameterFromProperty(const FProperty* InProperty)
{
	// No properties managed from verse, currently.
	// if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InProperty))
	// {
	// }
}

void FMeshEntityComponentImpl_Landscape::OnVisualPropertyChanged()
{
}

bool FMeshEntityComponentImpl_Landscape::IsAddedToWorld() const
{
	return bIsAddedToWorld;
}

const FBoxSphereBounds& FMeshEntityComponentImpl_Landscape::GetBounds() const
{
	return GlobalBounds;
}

FBoxSphereBounds FMeshEntityComponentImpl_Landscape::GetLocalBounds() const
{
	return LocalBounds;
}

void FMeshEntityComponentImpl_Landscape::PrecachePSOs()
{
	// Never renders.  Do nothing.
}

int32 FMeshEntityComponentImpl_Landscape::GetNumMaterials() const
{
	return 0;
}

int32 FMeshEntityComponentImpl_Landscape::GetMaterialSlotIndex(FName InMaterialSlotName) const
{
	return INDEX_NONE;
}

#if WITH_EDITOR

void FMeshEntityComponentImpl_Landscape::SetRenderAsSelected(bool bInSelected)
{
	//Do nothing
}

void FMeshEntityComponentImpl_Landscape::SetLevelInstanceEditingState(bool bInLevelInstanceEditingState)
{
	//Do nothing
}

void FMeshEntityComponentImpl_Landscape::SetHiddenInEditor(bool bHidden)
{
	//Do nothing
}

bool FMeshEntityComponentImpl_Landscape::IsHiddenInEditor() const
{
	return false;
}

#endif //WITH_EDITOR
