// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Components/PrimitiveComponent.h"

#include "MeshPartitionComponent.generated.h"

#define UE_API MESHPARTITION_API

namespace UE::MeshPartition
{
class UMeshPartitionDefinition;

/**
* Base class for a component of AMeshPartition actor.
* This is a component to be able to be stripped during the cook process.
* This should contain common interfaces between runtime and editor,
* but also allows to implement the differences only useful for specific modes.
*
* #todo_megamesh [roey]: This is derived from UPrimitiveComponent so that it is targetable by any UPrimitiveComponentBackedTarget modeling tools.
*                        Ideally this wouldn't be necessary, and perhaps we should solve this with a UMegaMeshTargetComponent specifically for this purpose
*                        so that runtime is not affected.
*/
UCLASS(MinimalAPI, ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class UMeshPartitionComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:	
	UE_API UMeshPartitionComponent();

	virtual void PostRegisterMegaMeshComponents() {}
	virtual void PostUnregisterMegaMeshComponents() {}

	/**
	* Callback called when the owner's currently used UMeshPartitionDefinition changed.
	*/
	virtual void OnDefinitionChanged(UMeshPartitionDefinition* InNewDefinition) {}
};
} // namespace UE::MeshPartition

#undef UE_API
