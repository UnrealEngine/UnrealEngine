// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorEntityBridge.h"
#include "MeshEntityComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace verse
{
	class entity;
}

class UActorComponent;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;

class FStaticMeshComponentBridge : public TActorEntityBridge<verse::mesh_component>
{

public:
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

private:
	void OnEntityComponentStaticMeshChanged(verse::mesh_component& InEntityStaticMeshComponent);
	void OnEntityComponentMaterialChanged(verse::mesh_component& InEntityStaticMeshComponent);
	void OnActorComponentRenderStateDirty(UActorComponent& ActorComponent);
	void OnActorComponentStaticMeshChanged();
	void OnActorComponentMaterialChanged(const UMaterialInterface* ChangedMaterial, const int64 SlotIndex);

	TWeakObjectPtr<UStaticMeshComponent> ActorStaticMeshComponent;
	TWeakObjectPtr<verse::mesh_component> EntityStaticMeshComponent;
	TWeakObjectPtr<verse::entity> Entity;
};
