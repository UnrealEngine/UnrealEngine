// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Module/UAFModuleInstanceComponent.h"

#include "EntityWorldTransformModuleComponent.generated.h"

namespace verse
{
class mesh_component;
}

// Pushes the bound entity's world transform as the system's mesh and host transforms each frame.
// Entity-hosted systems have no USceneComponent, so this is their only source of world transform.
USTRUCT()
struct FEntityWorldTransformModuleComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	// Also pushes the current transform, so the Initialize event sees it on the first tick
	void SetMeshComponent(verse::mesh_component* InMeshComponent);

private:
	virtual void OnBeginExecution(float InDeltaTime) override;

	void PushTransforms();

	TWeakObjectPtr<verse::mesh_component> OwnerComponent;
};
