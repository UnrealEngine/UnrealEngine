// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshEntityComponentBaseImpl.h"
#include "Components/ComponentInterfaces.h"
#include "Math/BoxSphereBounds.h"
#include "PrimitiveSceneProxyDesc.h"

#include "MeshEntityComponentImpl_Landscape.generated.h"

class FLandscapeComponentHelper;
class FMeshComponentHelper;
class UPhysicsAsset;
class FEntityLandscapeModule;
class ULandscapeHeightfieldCollisionComponent;


/** Implementation for mesh_component supporting ULandscapeHeightfieldCollisionComponent */
UCLASS()
class UMeshEntityComponentImpl_Landscape : public UMeshEntityComponentBaseImpl
{
	GENERATED_BODY()

public:
	// UMeshEntityComponentImpl interface
	virtual void AddToWorld() override;
	virtual void RemoveFromWorld() override;
	virtual void BeginSimulation() override;
	virtual void EndSimulation() override;
	virtual UBodySetup* GetBodySetup() const override;
	virtual void UpdateMeshTransform(float DeltaTime) override;
	virtual void SetParameterFromProperty(const FProperty * InProperty) override;
	virtual void OnVisualPropertyChanged() override;
	virtual bool IsAddedToWorld() override;
	virtual const FBoxSphereBounds& GetBounds() const override;
	virtual FBoxSphereBounds GetLocalBounds() const override;
	virtual void PrecachePSOs() override;
	virtual int32 GetNumMaterials() const override;
	virtual int32 GetMaterialSlotIndex(FName InMaterialSlotName) const override;

#if WITH_EDITOR
	virtual void SetRenderAsSelected(bool bSelected) override;
	virtual void SetLevelInstanceEditingState(bool bInLevelInstanceEditingState) override;
	virtual void SetHiddenInEditor(bool bHidden) override;
	virtual bool IsHiddenInEditor() const override;
#endif // WITH_EDITOR
	
private:

	ULandscapeHeightfieldCollisionComponent* GetLandscapeCollisionComponent() const;
	FTransform GetTransform() const;
	FBoxSphereBounds ComputeBounds(const FTransform& LocalToWorld) const;

	FBoxSphereBounds LocalBounds;
	FBoxSphereBounds GlobalBounds;
	bool bIsAddedToWorld = false;
};
