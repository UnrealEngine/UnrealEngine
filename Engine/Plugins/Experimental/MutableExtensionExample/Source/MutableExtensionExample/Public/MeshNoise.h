// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/External/Operation.h"

#include "MeshNoise.generated.h"


USTRUCT()
struct FMeshNoise : public UE::Mutable::FExternalOperation
{
	GENERATED_BODY()
	
	virtual ~FMeshNoise() override = default;
	virtual FName GetName() const override;
	virtual TArray<TPair<FName, const UScriptStruct*>> GetInputs() const override;
	virtual TPair<FName, const UScriptStruct*> GetOutput() const override;
	virtual void Evaluate(UE::Mutable::FContext& Context) const override;

	const static FName NameInputMesh;

	const static FName NameInputFactor;

	/** Operation constant. This value will be copied when compiling a Customizable Object, hence it can not be changed at runtime.
	 *
	 * If a value needs to change at runtime, it must be a Parameter. */
	UPROPERTY(EditAnywhere, Category = "Mesh Noise")
	int32 Seed = 0;
};