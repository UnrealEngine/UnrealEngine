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

#if WITH_EDITOR
	virtual  void SetRenderAsSelected(bool bSelected) override;
	virtual  void SetLevelInstanceEditingState(bool bInLevelInstanceEditingState) override;
	virtual  void SetHiddenInEditor(bool bHidden) override;
	virtual  bool IsHiddenInEditor() const override;
#endif // WITH_EDITOR

private:
	void SetupVisualizationMeshFragment(TNotNull<verse::entity*> Entity, TNotNull<verse::mesh_component*> Component) const;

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
