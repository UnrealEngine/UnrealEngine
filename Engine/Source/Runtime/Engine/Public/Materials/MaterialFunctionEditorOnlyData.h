// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionCollection.h"
#include "Materials/MaterialFunctionInterface.h"

#include "MaterialFunctionEditorOnlyData.generated.h"

#define UE_API ENGINE_API

class FObjectPreSaveContext;

/** Editor-only data of a UMaterialFunction: the expressions and comments of its graph. */
UCLASS(MinimalAPI, Optional)
class UMaterialFunctionEditorOnlyData : public UMaterialFunctionInterfaceEditorOnlyData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FMaterialExpressionCollection ExpressionCollection;

	//~ Begin UObject Interface.
	UE_API virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	//~ End UObject Interface.
};

#undef UE_API
