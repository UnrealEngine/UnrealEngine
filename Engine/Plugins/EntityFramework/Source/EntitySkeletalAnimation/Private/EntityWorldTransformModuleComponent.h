// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Module/UAFModuleInstanceComponent.h"

#include "EntityWorldTransformModuleComponent.generated.h"

class UMeshEntityComponentImpl_Skinned;

// Pushes the bound entity's world transform into FUAFMeshTransformComponent each tick.
USTRUCT()
struct FEntityWorldTransformModuleComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	void SetMeshImpl(UMeshEntityComponentImpl_Skinned* InMeshImpl);

private:
	virtual void OnBeginExecution(float InDeltaTime) override;

	TWeakObjectPtr<UMeshEntityComponentImpl_Skinned> MeshImpl;
};
