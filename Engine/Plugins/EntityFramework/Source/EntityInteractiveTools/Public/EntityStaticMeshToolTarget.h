// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ComponentSourceInterfaces.h"
#include "TargetInterfaces/SceneObjectTarget.h"
#include "ToolTargets/StaticMeshToolTarget.h"

#include "EntityStaticMeshToolTarget.generated.h"

#define UE_API ENTITYINTERACTIVETOOLS_API

class UStaticMesh;

namespace verse
{
	class entity;
	class mesh_component;
	class transform_component;
}

namespace UE::SceneGraph
{

namespace EntityStaticMeshToolTargetUtils
{
	UE_API UStaticMesh* FindStaticMesh(const verse::entity* InEntity);

	UE_API verse::entity* ResolveEntity(UObject* SourceObject);
}

/** A tool target for a Scene Graph entity whose verse::mesh_component is backed by a UStaticMesh. */
UCLASS(MinimalAPI, Transient)
	class UEntityStaticMeshToolTarget : public UStaticMeshToolTarget, public ISceneObjectTarget
{
	GENERATED_BODY()

public:
	//~ Begin ISceneObjectTarget interface
	UE_API virtual FTransform GetWorldTransform() const override;
	UE_API virtual void SetOwnerVisibility(bool bVisible) const override;
	UE_API virtual void SetWorldTransform(const FTransform& InTransform) override;
	//~ End ISceneObjectTarget interface
	UE_API verse::entity* GetEntity() const;
	/** @return the mesh component supplying this target's static mesh. */
	UE_API verse::mesh_component* GetMeshComponent() const;

	//~ Begin UToolTarget interface
	UE_API virtual bool IsValid() const override;
	//~ End UToolTarget interface

protected:
	TWeakObjectPtr<verse::entity> Entity;

	friend class UEntityStaticMeshToolTargetFactory;

private:
	/** @return the transform component holding this entity's global transform. */
	UE_API verse::transform_component* GetTransformComponent() const;
};

/** Factory for UEntityStaticMeshToolTarget. */
UCLASS(MinimalAPI, Transient)
	class UEntityStaticMeshToolTargetFactory : public UStaticMeshToolTargetFactory
{
	GENERATED_BODY()

public:
	UE_API virtual bool CanBuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& TargetTypeInfo) const override;
	UE_API virtual UToolTarget* BuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& TargetTypeInfo) override;
};
} // namespace UE::SceneGraph

#undef UE_API
