// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MaterialIRCommon.h"
#include "MaterialShared.h"

#if WITH_EDITOR

namespace MIR::Internal {

// Returns the material value type of the specified UTexture or URuntimeVirtualTexture.
EMaterialValueType GetTextureMaterialValueType(const UObject* TextureObject);

// @massimo.tristano expose an internal "Context" struct between the builder and the emitter, and move these methods
// to the context itself

// Requests the value for the given input, pushing its source expression as a dependency if not yet built.
// Returns true if the value is already available, false if a new dependency was pushed.
bool RequestInputValue(FMaterialIRModuleBuilderImpl* Builder, const FExpressionInput* Input);

// Returns the value flowing into given expression input (previously set through `BindValueToExpressionInput`).
FValue* FetchValueFromExpressionInput(FMaterialIRModuleBuilderImpl* Builder, const FExpressionInput* Input);

// Flows a value into given expression input.
void BindValueToExpressionInput(FMaterialIRModuleBuilderImpl* Builder, const FExpressionInput* Input, FValue* Value);

// Flows a value int given expression output.
void BindValueToExpressionOutput(FMaterialIRModuleBuilderImpl* Builder, const FExpressionOutput* Output, FValue* Value);

} // namespace MIR::Internal

#endif // #if WITH_EDITOR

