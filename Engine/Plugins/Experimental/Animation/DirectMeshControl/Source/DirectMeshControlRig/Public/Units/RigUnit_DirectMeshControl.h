// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Units/Execution/RigUnit_DynamicHierarchy.h"

#include "RigUnit_DirectMeshControl.generated.h"


/**
* DMC FRigUnit_SetupShapeLibraryFromLayer
*/
USTRUCT(meta=(DisplayName="Set Shape Library from Layer", Keywords="Direct Mesh Control, Surface Selection", Varying))
struct FRigUnit_SetupShapeLibraryFromLayer : public FRigUnit_DynamicHierarchyBaseMutable
{
	GENERATED_BODY()

	FRigUnit_SetupShapeLibraryFromLayer()
	{
		LayerName = "dmc-polygroup";
	}

	RIGVM_METHOD()
	virtual void Execute() override;

	/*
	 * The layer to extract
	 */
	UPROPERTY(meta = (Input))
	FName LayerName;
	
	/*
	 * The extracted groups
	 */
	UPROPERTY(meta = (Output))
	TArray<FName> GroupNames;
};
