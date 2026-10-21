// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Module/UAFModuleInstanceComponent.h"

#include "EntityWorldTransformModuleComponent.generated.h"

namespace verse
{
class mesh_component;
}

// Pushes the bound entity's world transform into FUAFMeshTransformComponent each tick.
// Entity-hosted rigs have no USceneComponent, so this is the only source of their world transform.
USTRUCT()
struct FEntityWorldTransformModuleComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	void SetMeshComponent(verse::mesh_component* InMeshComponent);

private:
	virtual void OnBeginExecution(float InDeltaTime) override;

	TWeakObjectPtr<verse::mesh_component> OwnerComponent;
};
