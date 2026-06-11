// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshEntityComponentBaseImpl.h"

#include "MeshEntityComponentImpl_Mass.generated.h"

#define UE_API COMPONENT_API

class UBodySetup;
class UMaterialInterface;

// Mass implementation for a mesh_component
UCLASS(MinimalAPI)
class UMeshEntityComponentImpl_Mass : public UMeshEntityComponentBaseImpl
{
	GENERATED_BODY()

public:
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

#if WITH_EDITOR
	virtual  void SetRenderAsSelected(bool bSelected) override;
	virtual  void SetLevelInstanceEditingState(bool bInLevelInstanceEditingState) override;
	virtual  void SetHiddenInEditor(bool bHidden) override;
	virtual  bool IsHiddenInEditor() const override;
#endif // WITH_EDITOR

private:
	void SetupVisualizationMeshFragment(TNotNull<verse::entity*> Entity, TNotNull<verse::mesh_component*> Component) const;

#if WITH_EDITOR	
	bool bRenderAsSelected = false;
	bool bHiddenInEditor = false;
	bool bLevelInstanceEditingState = false;

	void SetupEditorVisualizationMeshFragment(TNotNull<verse::entity*> Entity) const;
	void UpdateEditorVisualizationMeshFragment(const FName SignalName) const;
#endif// WITH_EDITOR
};

#undef UE_API
