// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/External/Operation.h"

#include "MeshIdentity.generated.h"


USTRUCT()
struct FMeshIdentity : public UE::Mutable::FExternalOperation
{
	GENERATED_BODY()
	
	virtual ~FMeshIdentity() override = default;
	virtual FName GetName() const override;
	virtual TArray<TPair<FName, const UScriptStruct*>> GetInputs() const override;
	virtual TPair<FName, const UScriptStruct*> GetOutput() const override;
	virtual void Evaluate(UE::Mutable::FContext& Context) const override;

	const static FName NameInputMesh;
};