// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UDynamicMesh.h"

#include "DynamicMeshProcessor.generated.h"



// Blueprints with this parent class can define general processing to apply to a dynamic mesh
// which can then be used to define procedural operations e.g. in Dataflow or other contexts
UCLASS(Abstract, BlueprintType, Blueprintable)
class GEOMETRYFRAMEWORK_API UDynamicMeshProcessorBlueprint : public UObject
{
	GENERATED_BODY()
public:

	/// Apply some processing to change the input mesh
	/// @param TargetMesh Mesh to update (in place)
	/// @param bFailed Set to true to report that the processing has failed
	UFUNCTION(BlueprintImplementableEvent, BlueprintCallable, Category = "MeshProcessor")
	void ProcessDynamicMesh(UDynamicMesh* TargetMesh, bool& bFailed);
};

