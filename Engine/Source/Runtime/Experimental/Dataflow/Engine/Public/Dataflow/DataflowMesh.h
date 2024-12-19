// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "DataflowMesh.generated.h"

class UDynamicMesh;
class UMaterialInterface;

/** 
* Containter for storing mesh and material information in Dataflow graph
*/
UCLASS()
class DATAFLOWENGINE_API UDataflowMesh : public UObject
{
	GENERATED_UCLASS_BODY()

public:

	UPROPERTY()
	TObjectPtr<UDynamicMesh> DynamicMesh;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> Materials;
};
