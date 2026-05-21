// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MIR/MIRCommon.h"
#include "Materials/MaterialParameters.h"
#include "MaterialShared.h"

#if WITH_EDITOR

namespace MIR::Internal {

// Resolves the value for a given expression input, following through call scope boundaries.
// Returns an empty TOptional if a dependency was pushed (caller should defer).
// Returns TOptional with the value (possibly nullptr for disconnected inputs) when available.
TOptional<FValue*> RequestInputValue(FModuleBuilderImpl* Builder, const FExpressionInput* Input);

// Flows a value into a given expression output.
void BindValueToExpressionOutput(FModuleBuilderImpl* Builder, const FExpressionOutput* Output, FValue* Value);

// Registers the current expression as a subgraph with its own scope.
// NumInputs is the number of input expressions in this subgraph.
// Outputs[i] is the inner expression that produces output i.
void DeclareSubgraph(FModuleBuilderImpl* Builder, int32 NumInputs, TConstArrayView<FSubgraphOutputMapping> Outputs);

// DeclareSubgraph overload that also sets the layer/blend parameter owner scope for parameter disambiguation.
void DeclareSubgraph(FModuleBuilderImpl* Builder, int32 NumInputs, TConstArrayView<FSubgraphOutputMapping> Outputs, FMaterialParameterInfo const& ParameterOwner);

// Returns the parameter owner of the nearest enclosing subgraph with a non-global association,
// or a default GlobalParameter FMaterialParameterInfo if no layer/blend scope is active.
FMaterialParameterInfo GetCurrentParameterOwner(FModuleBuilderImpl* Builder);

// Fetches the value from the subgraph expression's input pin at the given index, resolving in the parent scope.
// Returns an empty TOptional if a dependency was pushed (caller should defer).
// Returns nullptr if not inside a subgraph scope or if the index is invalid.
TOptional<FValue*> RequestSubgraphInputValue(FModuleBuilderImpl* Builder, int32 InputIndex);

// Returns the expression that declared the current subgraph scope, or null if at root level.
UMaterialExpression* GetSubgraphExpression(FModuleBuilderImpl* Builder);

// Applies a parameter override from the active subgraph chain to InOutMeta, if any enclosing
// UMaterialExpressionMaterialFunctionCall's MaterialFunction overrides the given parameter.
void ApplySubgraphParameterOverride(FModuleBuilderImpl* Builder, FName ParameterName, FMaterialParameterMetadata& InOutMeta);

} // namespace MIR::Internal

#endif // #if WITH_EDITOR

