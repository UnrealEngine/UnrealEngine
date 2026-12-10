// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Decals/DecalPrimitiveComponent.h"

/**
 * IPrimitiveComponent implementation of UDecalComponent. Decals stay USceneComponents, this interface lets the object
 * cache, hidden and show-only lists, PSO precaching, streaming and material change propagation treat them as primitives.
 */
class FDecalPrimitiveComponentInterface : public FDecalPrimitiveComponentBase
{
public:
	virtual bool IsRenderStateCreated() const override;
	virtual bool IsRenderStateDirty() const override;
	virtual bool ShouldCreateRenderState() const override;
	virtual bool IsRegistered() const override;
	virtual bool IsUnreachable() const override;

	virtual UWorld* GetWorld() const override;
	virtual FSceneInterface* GetScene() const override;
	virtual FPrimitiveComponentId GetPrimitiveSceneId() const override;
	virtual FPrimitiveSceneProxy* GetSceneProxy() const override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const override;
	virtual void MarkRenderStateDirty() override;
	virtual void DestroyRenderState() override;
	virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	virtual void PrecachePSOs() override;

	virtual FString GetName() const override;
	virtual FString GetFullName() const override;
	virtual FTransform GetTransform() const override;
	virtual const FBoxSphereBounds& GetBounds() const override;
	virtual float GetLastRenderTimeOnScreen() const override;

	virtual UObject* GetUObject() override;
	virtual const UObject* GetUObject() const override;
	virtual UObject* GetOwner() const override;
	virtual FString GetOwnerName() const override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;

	virtual FRenderAssetOwnerStreamingState& GetStreamingState() const override;
	virtual ULevel* GetComponentLevel() const override;


};
