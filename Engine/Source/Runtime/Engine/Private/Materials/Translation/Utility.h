// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_EDITOR

#include "Containers/UnrealString.h"
#include "Materials/MaterialProperty.h"
#include "MIR/MIRCommon.h"
#include "RHIDefinitions.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "UObject/NameTypes.h"

class FMaterialEmitter;
class UMaterialExpression;
class UObject;
enum class EMaterialExpressionPrecision : uint8;
struct FExpressionInput;
struct FMaterialModuleParams;

namespace MaterialTranslation
{

// Returns the name of the input of Expression, empty if Input is not one of its inputs. Slow, only call when reporting an
// error.
FName SlowFindInputName(UMaterialExpression* Expression, const FExpressionInput* Input);

// Appends the packages that Object's package depends on but that do not exist on disk, e.g. a material function that
// failed to load. Appends nothing if there are none. Slow, only call when reporting an error.
void AppendMissingPackageDependencies(const UObject* Object, FString& InOutMessage);

// Requests the precision Property declares on Value, the value a root output of Property reads.
// The request is OR'd into the precision flags, so Full wins when the value is requested both ways.
// Uniforms are left alone, their precision comes from the EMaterialFloatPrecisionMode of the material.
void RequestMaterialPropertyPrecision(MIR::FValueRef Value, EMaterialProperty Property);

// The precision request the precision setting of an expression stands for.
MIR::EPrecisionFlags GetPrecisionFlags(EMaterialExpressionPrecision Precision);

// The feature level a Feature Level Switch selects on ShaderPlatform: its parent's for a preview platform.
ERHIFeatureLevel::Type GetFeatureLevelToCompile(EShaderPlatform ShaderPlatform, ERHIFeatureLevel::Type FeatureLevel);

// Brings the function call expressions nested in the layer and blend functions of the material up to date with the
// functions they call, as the layers expression builds those functions without a call expression of its own that would.
// Call it before the expression graph is built. Off the game thread it runs the update there and waits for it.
void UpdateMaterialLayerFunctions(const FMaterialModuleParams& Params);

// Compatibility mode: replaces a primitive that a static switch yielding MaterialAttributes passed through from its active
// branch with the MaterialAttributes value legacy compiles for it, only BaseColor set. For the MaterialAttributes consumers
// that otherwise read a primitive as every attribute. Leaves any other value unchanged.
void ApplyStaticSwitchPrimitive(FMaterialEmitter& Em, MIR::FValueRef& InOutValue);

// The shading path a Shading Path Switch selects on ShaderPlatform.
ERHIShadingPath::Type GetShadingPathToCompile(EShaderPlatform ShaderPlatform, ERHIFeatureLevel::Type FeatureLevel);

} // namespace MaterialTranslation

#endif // WITH_EDITOR
