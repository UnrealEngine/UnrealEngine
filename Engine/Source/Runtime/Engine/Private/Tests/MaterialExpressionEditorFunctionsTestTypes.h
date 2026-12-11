// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionEditorFunctions.h"

#include "MaterialExpressionEditorFunctionsTestTypes.generated.h"

#if WITH_TESTS

/**
 * An expression class that overrides the editor functions, the way an expression in another module would. Abstract and
 * private, so the material editor neither lists nor creates it; tests read its default object. Test builds only.
 */
UCLASS(Abstract, Partial, meta=(Private))
class UMaterialExpressionEditorFunctionsTestExpression : public UMaterialExpression
{
	GENERATED_BODY()
};

#if WITH_EDITOR
/** Constructed in place of FMaterialExpressionEditorFunctions in UMaterialExpressionEditorFunctionsTestExpression. */
UPARTIAL(UMaterialExpressionEditorFunctionsTestExpression)
struct FMaterialExpressionEditorFunctionsTestOverride : public FMaterialExpressionEditorFunctions
{
	GENERATED_BODY()

	static constexpr int32 Height = 1234;

	virtual int32 GetHeight() const override { return Height; }
};
#endif // WITH_EDITOR

#endif // WITH_TESTS
