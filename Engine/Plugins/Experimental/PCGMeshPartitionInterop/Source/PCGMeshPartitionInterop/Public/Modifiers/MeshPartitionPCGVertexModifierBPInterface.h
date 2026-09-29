// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Interface.h"

#include "MeshPartitionPCGVertexModifierBPInterface.generated.h"

namespace UE::MeshPartition
{
UINTERFACE(MinimalAPI, NotBlueprintable)
class UPCGVertexModifierBPInterface : public UInterface
{
	GENERATED_BODY()
};


/**
* This interface exists in a non-editor module to allow some functions to be called in
*  blueprints that do not derive from an editor-only class.
*/
class PCGMESHPARTITIONINTEROP_API IPCGVertexModifierBPInterface
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintCallable, Category = "PCGVertexModifier")
	virtual UPCGGraphInstance* GetPCGGraphInstance() = 0;

	/** Changes the bounds type to a box and sets the dimensions. */
	UFUNCTION(BlueprintCallable, Category = "PCGVertexModifier")
	virtual void SetBoundsBox(const FVector& BoxDimensions) = 0;

	/** Changes the bounds type to a cylinder and sets the dimensions. */
	UFUNCTION(BlueprintCallable, Category = "PCGVertexModifier")
	virtual void SetBoundsCylinder(double Radius, double Height) = 0;
};
}