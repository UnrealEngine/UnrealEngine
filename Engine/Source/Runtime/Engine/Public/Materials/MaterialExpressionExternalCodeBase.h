// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialExpression.h"

#include "MaterialExpressionExternalCodeBase.generated.h"

UCLASS(abstract, hidecategories=Object, MinimalAPI)
class UMaterialExpressionExternalCodeBase : public UMaterialExpression
{
	GENERATED_BODY()

public:
	/** Identifier of the external HLSL code this expression inserts into the material shader. */
	UPROPERTY(Config)
	FName ExternalCodeIdentifier;

	//~ Begin UMaterialExpression Interface
#if WITH_EDITOR
	virtual void Build(MIR::FEmitter& Emitter) override;
	virtual int32 Compile(class FMaterialCompiler* Compiler, int32 OutputIndex) override;
#endif
	//~ End UMaterialExpression Interface

};
