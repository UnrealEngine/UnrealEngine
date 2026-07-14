// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Module/UAFModuleInstanceComponent.h"

#include "EntityWorldTransformModuleComponent.generated.h"

struct FMeshEntityComponentImpl_Skinned;

namespace verse
{
class mesh_component;
}

// Pushes the bound entity's world transform into FUAFMeshTransformComponent each tick.
USTRUCT()
struct FEntityWorldTransformModuleComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	void SetMeshImpl(FMeshEntityComponentImpl_Skinned* InMeshImpl);

private:
	virtual void OnBeginExecution(float InDeltaTime) override;

	TWeakObjectPtr<verse::mesh_component> OwnerComponent;
};
