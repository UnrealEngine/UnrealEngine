// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/BoxSphereBounds.h"

#include "MeshEntityComponentBaseImpl.generated.h"

#define UE_API COMPONENT_API

namespace verse
{
class entity;
class mesh_component;
}

class UBodySetup;
class UMaterialInterface;

// Base implementation for a mesh_component
UCLASS(MinimalAPI, Abstract)
class UMeshEntityComponentBaseImpl : public UObject
{
	GENERATED_BODY()

public:
	virtual void OnConstructInternal() {}
	virtual void InitializeMass(TNotNull<verse::entity*> Entity) {}
	virtual void OnInitialized() {}
	virtual void OnUninitializing() {}
	virtual void AddToWorld() PURE_VIRTUAL(UMeshEntityComponentBaseImpl::AddToWorld, );
	virtual void RemoveFromWorld() PURE_VIRTUAL(UMeshEntityComponentBaseImpl::RemoveFromWorld, );
	virtual void BeginSimulation() PURE_VIRTUAL(UMeshEntityComponentBaseImpl::BeginSimulation, );
	virtual void EndSimulation() PURE_VIRTUAL(UMeshEntityComponentBaseImpl::EndSimulation, );
	virtual UBodySetup* GetBodySetup() const PURE_VIRTUAL(UMeshEntityComponentBaseImpl::GetBodySetup, return nullptr; );
	virtual void UpdateMeshTransform(float DeltaTime) PURE_VIRTUAL(UMeshEntityComponentBaseImpl::UpdateMeshTransform, );
	virtual void SetParameterFromProperty(const FProperty* InProperty) PURE_VIRTUAL(UMeshEntityComponentBaseImpl::SetParameterFromProperty, );
	virtual void OnVisualPropertyChanged() PURE_VIRTUAL(UMeshEntityComponentBaseImpl::OnVisualPropertyChanged, );
	virtual bool IsAddedToWorld()  PURE_VIRTUAL(UMeshEntityComponentBaseImpl::IsAddedToWorld, return false; );
	virtual const FBoxSphereBounds& GetBounds() const PURE_VIRTUAL(UMeshEntityComponentBaseImpl::GetBounds, static FBoxSphereBounds DefaultBounds; return DefaultBounds; );
	virtual FBoxSphereBounds GetLocalBounds() const PURE_VIRTUAL(UMeshEntityComponentBaseImpl::GetLocalBounds, return FBoxSphereBounds(); );
	virtual void PrecachePSOs() PURE_VIRTUAL(UMeshEntityComponentBaseImpl::PrecachePSOs, );
	virtual int32 GetNumMaterials() const PURE_VIRTUAL(UMeshEntityComponentBaseImpl::GetNumMaterials, return 0; );
	virtual int32 GetMaterialSlotIndex(FName InMaterialSlotName) const PURE_VIRTUAL(UMeshEntityComponentBaseImpl::GetMaterialSlotIndex, return INDEX_NONE; );

#if WITH_EDITOR
	virtual  void SetRenderAsSelected(bool bSelected) PURE_VIRTUAL(UMeshEntityComponentBaseImpl::SetRenderAsSelected, );
	virtual  void SetLevelInstanceEditingState(bool bInLevelInstanceEditingState) PURE_VIRTUAL(UMeshEntityComponentBaseImpl::SetLevelInstanceEditingState, );
	virtual  void SetHiddenInEditor(bool bHidden) PURE_VIRTUAL(UMeshEntityComponentBaseImpl::SetHiddenInEditor, );
	virtual  bool IsHiddenInEditor() const PURE_VIRTUAL(UMeshEntityComponentBaseImpl::IsHiddenInEditor, return false; );
#endif // WITH_EDITOR

	UE_API verse::mesh_component* GetMeshComponent() const;
	UE_API TNotNull<verse::mesh_component*> GetMeshComponentChecked() const;
	UE_API void GetMaterialsFromComponent(TArray<TObjectPtr<UMaterialInterface>>& OutMaterials) const;

	/** Return the transform of a named socket or bone. Return true if found, false otherwise. */
	virtual bool GetSocketTransform(FName InSocketName, FTransform& OutTransform, bool bWorldSpace) const { return false; }

	/** Existence-only check for a socket or bone. */
	virtual bool HasSocket(FName InSocketName) const { return false; }

	/** Return true if the socket's value is fixed/does not change over time. */
	virtual bool AreSocketTransformsFixed() const { return true; }
};

#undef UE_API
