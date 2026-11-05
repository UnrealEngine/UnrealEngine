// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextExecuteContext.h"
#include "Graph/RigUnit_AnimNextBase.h"

#include "RigUnit_GetMeshTransform.generated.h"

// Gets the world transform of the bound mesh from FUAFMeshTransformComponent.
USTRUCT(meta=(DisplayName="Get Mesh Transform", Category="Animation Graph", NodeColor="0, 1, 1", Keywords="Mesh, Component, Skeletal, Transform", RequiredComponents="UAFMeshTransformComponent"))
struct FRigUnit_GetMeshTransform : public FRigUnit_AnimNextBase
{
	GENERATED_BODY()

	RIGVM_METHOD()
	void Execute() override;

	virtual FString GetUnitSubTitle() const override { return TEXT("Mesh"); };

	// The world transform of the bound mesh
	UPROPERTY(EditAnywhere, Category = "Graph", meta = (Output))
	FTransform Transform = FTransform::Identity;
};
