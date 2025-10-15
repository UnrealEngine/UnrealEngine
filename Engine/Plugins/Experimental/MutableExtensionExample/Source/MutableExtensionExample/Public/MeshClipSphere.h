// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/External/Operation.h"

#include "MeshClipSphere.generated.h"


USTRUCT()
struct FMeshClipSphere : public UE::Mutable::FExternalOperation
{
	GENERATED_BODY()
	
	virtual ~FMeshClipSphere() override = default;
	virtual FName GetName() const override;
	virtual TArray<TPair<FName, const UScriptStruct*>> GetInputs() const override;
	virtual TPair<FName, const UScriptStruct*> GetOutput() const override;
	virtual void Evaluate(UE::Mutable::FContext& Context) const override;

	const static FName NameInputMesh;

	const static FName NameInputPrimitiveSphere;
};