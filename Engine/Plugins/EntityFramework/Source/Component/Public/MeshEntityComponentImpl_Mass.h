// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshEntityComponentBaseImpl.h"
#include "SceneTypes.h"

#define UE_API COMPONENT_API

class UBodySetup;
class UMaterialInterface;

// Mass implementation for a mesh_component
struct FMeshEntityComponentImpl_Mass : public FMeshEntityComponentBaseImpl
{
	using FMeshEntityComponentBaseImpl::FMeshEntityComponentBaseImpl;

	virtual void InitializeMass(TNotNull<verse::entity*> Entity) override;
	virtual void AddToWorld() override;
	virtual void RemoveFromWorld() override;
	virtual void BeginSimulation() override;
	virtual void EndSimulation() override;
	virtual UBodySetup* GetBodySetup() const override;
	virtual void UpdateMeshTransform(float DeltaTime) override;
	virtual void SetParameterFromProperty(const FProperty* InProperty) override;
	virtual void OnVisualPropertyChanged() override;
	virtual bool IsAddedToWorld()  override;
	virtual const FBoxSphereBounds& GetBounds() const override;
	virtual FBoxSphereBounds GetLocalBounds() const override;
	virtual void PrecachePSOs() override;
	virtual int32 GetNumMaterials() const override;
	virtual int32 GetMaterialSlotIndex(FName InMaterialSlotName) const override;
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	virtual void FlushCustomPrimitiveDataToScene() override;

	/**
	 * Nulls every entry of a slot-aligned material snapshot that still holds the default surface material, so the
	 * slot falls through to the mesh asset's material in the render-state helpers instead of becoming an override.
	 * Verse mesh reflection defaults unauthored slot fields to UMaterial::GetDefaultMaterial(MD_Surface), so an
	 * entry equal to it was never explicitly assigned. The legacy impl never promotes untouched fields to
	 * overrides, and the Mass snapshot must match. An explicit assignment of the default surface material itself
	 * is indistinguishable from an untouched field and also falls through.
	 * Returns true when any explicitly assigned entry remains.
	 */
	UE_API static bool NullOutUnassignedDefaultMaterials(TArray<TObjectPtr<UMaterialInterface>>& InOutOverrideMaterials);

#if WITH_EDITOR
	virtual  void SetRenderAsSelected(bool bSelected) override;
	virtual  void SetLevelInstanceEditingState(bool bInLevelInstanceEditingState) override;
	virtual  void SetHiddenInEditor(bool bHidden) override;
	virtual  bool IsHiddenInEditor() const override;
#endif // WITH_EDITOR

private:
	/** Returns whether the visualization or override-materials fragment differed from the live value; true while the entity is not live. */
	bool SetupVisualizationMeshFragment(TNotNull<verse::entity*> Entity, TNotNull<verse::mesh_component*> Component) const;

	/** Graphics bounds of the static mesh asset transformed into the given space; a zero bound at the transform location when the asset is not a static mesh. */
	FBoxSphereBounds ComputeBounds(const FTransform& LocalToWorld) const;

	/**
	 * Backing storage for the GetBounds const-ref contract.
	 * Refreshed on every GetBounds call: transforms flow through Mass, so there is no transform-change hook here to cache against.
	 */
	mutable FBoxSphereBounds CachedWorldBounds;

	// One warning per component for custom primitive data written to an ISM-batched entity (see FlushCustomPrimitiveDataToScene).
	bool bWarnedCustomPrimitiveDataOnISM = false;

#if WITH_EDITOR
	bool bRenderAsSelected = false;
	bool bHiddenInEditor = false;
	bool bLevelInstanceEditingState = false;

	void SetupEditorVisualizationMeshFragment(TNotNull<verse::entity*> Entity) const;
	void UpdateEditorVisualizationMeshFragment(const FName SignalName) const;
#endif// WITH_EDITOR
};

#undef UE_API
