// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
