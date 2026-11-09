// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Materials/MIR/MIREmitter.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionTextureObjectFromCollection.h"
#include "Materials/MaterialExpressionViewProperty.h"
#include "Materials/MaterialExpressionWorldPosition.h"

class UMaterialAggregate;
class UMaterialExpressionStaticBoolParameter;
class UObject;
class UTexture;
class UTextureCollection;

#define UE_API ENGINE_API

namespace MaterialToMIR
{

// Maps a material value type to MIR, including feature-owned user types and the MaterialAttributes aggregate.
UE_API MIR::FType TypeFromMaterialValue(MIR::FEmitter& Em, EMaterialValueType Type);

// Returns the MIR aggregate equivalent to the given material aggregate, declaring it in the module the first time it
// is requested along with the aggregates nested in it. Constructor is only used by that first declaration. If the
// material aggregate references a missing or cyclic nested aggregate, reports the error, sets OutError to the error
// value and returns null. Callers must forward OutError (e.g. through UE_MIR_CHECK), since the compatibility profile
// only reports errors that reach an output.
UE_API const MIR::FAggregate* DeclareMaterialAggregate(MIR::FEmitter& Em, const UMaterialAggregate* Aggregate, MIR::FValueRef& OutError, MIR::FAggregateConstructor Constructor = nullptr);

// Declares the MaterialAttributes aggregate, the MIR equivalent of MaterialAttributesAggregate::Get(). Call this once
// right after initializing the emitter, before building the material.
UE_API const MIR::FAggregate* DeclareMaterialAttributesAggregate(MIR::FEmitter& Em);

// Returns the MaterialAttributes aggregate declared by DeclareMaterialAttributesAggregate().
UE_API const MIR::FAggregate* GetMaterialAttributesAggregate(MIR::FEmitter& Em);

// Returns the MaterialAttributes aggregate declared in Module by DeclareMaterialAttributesAggregate().
UE_API const MIR::FAggregate* GetMaterialAttributesAggregate(const MIR::FModule& Module);

// Returns the MIR type of the MaterialAttributes aggregate.
UE_API MIR::FType GetMaterialAttributesType(MIR::FEmitter& Em);

// Returns whether Type is the MaterialAttributes aggregate type.
UE_API bool IsMaterialAttributes(MIR::FEmitter& Em, MIR::FType Type);

// Emits a MaterialAttributes value with every attribute set to its default.
UE_API MIR::FValueRef EmitDefaultMaterialAttributes(MIR::FEmitter& Em);

// Inverse of TypeFromMaterialValue. Returns the EMaterialValueType that best matches the given MIR type,
// or MCT_Unknown when no exact mapping exists. Useful when an MIR value has no backing UObject (e.g. textures produced
// by an FExtern) and the legacy material API still needs an EMaterialValueType.
UE_API EMaterialValueType MaterialValueTypeFromMIRType(MIR::FType Type);

// Returns the material value type represented by a texture object.
UE_API EMaterialValueType GetTextureMaterialValueType(const UObject* TextureObject);

// Returns the texture object represented by a texture value, when one exists.
UE_API UObject* GetTextureObject(MIR::FValueRef Value);

// Returns the uniform texture reference represented by a texture value.
UE_API MIR::FValueRef GetTextureUniformValue(MIR::FValueRef Value);

// Returns the uniform texture reference while preserving side effects.
UE_API MIR::FValueRef GetTextureUniformValue(MIR::FEmitter& Em, MIR::FValueRef Value);

// Returns the texture reference index assigned during analysis.
UE_API int32 GetTextureReferenceIndex(const MIR::FModule& Module, const MIR::FValue* Value);

// Emits the texture representation selected for the supplied texture object.
UE_API MIR::FValueRef EmitTextureUniform(MIR::FEmitter& Em, FName Name, UTexture* Texture, EMaterialSamplerType SamplerType);

// Gathers a channel from the material texture implementation selected by Texture's type.
[[nodiscard]] UE_API MIR::FValueRef EmitTextureGather(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::ETextureReadMode GatherMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Samples the material texture implementation selected by Texture's type.
[[nodiscard]] UE_API MIR::FValueRef EmitTextureSample(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Samples an explicit mip from the material texture implementation selected by Texture's type.
[[nodiscard]] UE_API MIR::FValueRef EmitTextureSampleLevel(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipLevel, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Samples with a mip bias from the material texture implementation selected by Texture's type.
[[nodiscard]] UE_API MIR::FValueRef EmitTextureSampleBias(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipBias, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Samples with explicit gradients from the material texture implementation selected by Texture's type.
[[nodiscard]] UE_API MIR::FValueRef EmitTextureSampleGrad(MIR::FEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Adapts a texture value to the resource ABI used by custom HLSL.
UE_API MIR::FValueRef EmitCustomHLSLTextureInput(MIR::FEmitter& Em, MIR::FValueRef Value);

// Emits the representation selected for the supplied texture collection.
UE_API MIR::FValueRef EmitTextureCollection(MIR::FEmitter& Em, FName Name, UTextureCollection* TextureCollection);

// Selects a typed texture from a texture collection.
UE_API MIR::FValueRef EmitTextureFromCollection(MIR::FEmitter& Em, MIR::FValueRef Collection, MIR::FValueRef Index, MIR::FType MemberType);

// Returns the runtime element count of a texture collection.
UE_API MIR::FValueRef EmitTextureCollectionCount(MIR::FEmitter& Em, MIR::FValueRef Collection);

// The maximum number of arguments EmitExternFromMaterialDecl() can pass to an extern.
inline constexpr int32 MaxExternFromMaterialDeclArguments = 4;

// Whether the material is translated for a Lightmass export (see EMaterialShaderMapUsage::IsLightmassExport). It replaces
// the inputs Lightmass cannot provide, like FLightmassMaterialCompiler does with the legacy translator.
UE_API bool IsLightmassExport(const MIR::FEmitter& Em);

// Whether the material is translated for a material bake (see EMaterialShaderMapUsage::IsMaterialExport). It replaces
// the inputs a bake cannot provide, like FExportMaterialCompiler does with the legacy translator.
UE_API bool IsMaterialExport(const MIR::FEmitter& Em);

// Returns the value a material bake or Lightmass export reads in place of the zero-argument material declaration with
// the given name, or null when the declaration is read as usual.
UE_API MIR::FValueRef TryEmitBakeReplacement(MIR::FEmitter& Em, FName Name);

// Returns true if a static bool parameter is emitted as a dynamic branch: its expression is dynamic, or the static
// parameter set holds it and it is forced dynamic. Forced means absent from the shader map id's static switches when
// translating for an id, otherwise forced by the static switch branch override registry on the emitter's shader platform.
UE_API bool IsStaticSwitchBranchDynamic(MIR::FEmitter& Em, const UMaterialExpressionStaticBoolParameter* Expression);

// Emits the extern implementing the FMaterialExternalCodeDeclaration with given name, as defined in the file
// BaseMaterialExpressions.ini, passing it at most MaxExternFromMaterialDeclArguments arguments. A name that does not
// map to any declaration is reported as an error when the extern is analyzed.
UE_API MIR::FValueRef EmitExternFromMaterialDecl(MIR::FEmitter& Em, FName Name, TConstArrayView<MIR::FValueRef> Arguments = {});


// Maps a MIR analysis stage to its EShaderFrequency mask bit, for recording which shader stages reference a uniform.
UE_API EShaderFrequencyMask StageToShaderFrequencyMask(MIR::EStage Stage);

// Verifies that Input is connected to a real expression, tracing through any reroute nodes iteratively.
// Returns null on success, otherwise the error value for the caller to flow (see UE_MIR_CHECK).
[[nodiscard]] MIR::FValueRef CheckInputIsConnected(MIR::FEmitter& Em, FExpressionInput& Input, const TCHAR* InputName);

// Read the input like the legacy CompileWithDefaultFloat1/Bool: Default is used whenever the input has no value,
// even if connected (unlike FEmitter::InputDefaultXXX, which only use it for a disconnected input in the
// compatibility profile).
[[nodiscard]] UE_API MIR::FValueRef CompileWithDefaultFloat(MIR::FEmitter& Em, const FExpressionInput* Input, float Default);
[[nodiscard]] UE_API MIR::FValueRef CompileWithDefaultBool(MIR::FEmitter& Em, const FExpressionInput* Input, bool Default);

// Emits the viewport UV (float2), normalized to [0,1] across the current view rect.
UE_API MIR::FValueRef EmitViewportUV(MIR::FEmitter& Em);

// Emits the unit vector from the surface toward the camera (float3, world space).
UE_API MIR::FValueRef EmitCameraVector(MIR::FEmitter& Em);

// Emits the camera vector reflected about the pixel normal (float3, world space).
UE_API MIR::FValueRef EmitReflectionVector(MIR::FEmitter& Em);

// Emits the depth of the current pixel from the camera (float).
UE_API MIR::FValueRef EmitPixelDepth(MIR::FEmitter& Em);

// Emits the minimum corner of the object's local-space bounding box (float3).
UE_API MIR::FValueRef EmitObjectLocalBoundsMin(MIR::FEmitter& Em);

// Emits the maximum corner of the object's local-space bounding box (float3).
UE_API MIR::FValueRef EmitObjectLocalBoundsMax(MIR::FEmitter& Em);

// Emits half the size (extent) of the pre-skinned local-space bounding box (float3).
UE_API MIR::FValueRef EmitPreSkinnedLocalBoundsHalf(MIR::FEmitter& Em);

// Emits the full size of the pre-skinned local-space bounding box (float3).
UE_API MIR::FValueRef EmitPreSkinnedLocalBoundsFull(MIR::FEmitter& Em);

// Emits the minimum corner of the pre-skinned local-space bounding box (float3).
UE_API MIR::FValueRef EmitPreSkinnedLocalBoundsMin(MIR::FEmitter& Em);

// Emits the maximum corner of the pre-skinned local-space bounding box (float3).
UE_API MIR::FValueRef EmitPreSkinnedLocalBoundsMax(MIR::FEmitter& Em);

// Emits the first sub-UV frame texture coordinates for sprite particles (float2).
UE_API MIR::FValueRef EmitParticleSubUVCoords0(MIR::FEmitter& Em);

// As EmitParticleSubUVCoords0, with a dependency operand to sequence it after another value.
UE_API MIR::FValueRef EmitParticleSubUVCoords0(MIR::FEmitter& Em, MIR::FValueRef Dependency);

// Emits the second (blend-target) sub-UV frame texture coordinates for sprite particles (float2).
UE_API MIR::FValueRef EmitParticleSubUVCoords1(MIR::FEmitter& Em);

// Emits the blend factor between the two sub-UV frames for sprite particles (float).
UE_API MIR::FValueRef EmitParticleSubUVLerp(MIR::FEmitter& Em);

// Emits the tangent-to-world rotation matrix for the current pixel (float3x3).
UE_API MIR::FValueRef EmitTangentToWorld(MIR::FEmitter& Em);

// Emits the pre-view translation that converts absolute to camera-relative (translated) world space (float3).
UE_API MIR::FValueRef EmitGetPreViewTranslation(MIR::FEmitter& Em);

// Emits the object local-to-world transform as a double-float (LWC) matrix.
UE_API MIR::FValueRef EmitGetLocalToWorldDF(MIR::FEmitter& Em);

// Emits the world-to-object-local transform as a double-float (LWC) matrix.
UE_API MIR::FValueRef EmitGetWorldToLocalDF(MIR::FEmitter& Em);

// Emits the world-to-object-local transform (float4x4).
UE_API MIR::FValueRef EmitGetWorldToLocal(MIR::FEmitter& Em);

// Emits the translated-world to camera-view transform (float4x4).
UE_API MIR::FValueRef EmitTranslatedWorldToCameraView(MIR::FEmitter& Em);

// Emits the translated-world to view transform (float4x4).
UE_API MIR::FValueRef EmitTranslatedWorldToView(MIR::FEmitter& Em);

// Emits the camera-view to translated-world transform (float4x4).
UE_API MIR::FValueRef EmitCameraViewToTranslatedWorld(MIR::FEmitter& Em);

// Emits the view to translated-world transform (float4x4).
UE_API MIR::FValueRef EmitViewToTranslatedWorld(MIR::FEmitter& Em);

// Emits the world-to-particle-local space transform (float4x4).
UE_API MIR::FValueRef EmitWorldToParticle(MIR::FEmitter& Em);

// Emits the world-to-particle-local space transform via its function accessor (float4x4).
UE_API MIR::FValueRef EmitGetWorldToParticle(MIR::FEmitter& Em);

// Emits the particle-local-to-world space transform (float4x4).
UE_API MIR::FValueRef EmitParticleToWorld(MIR::FEmitter& Em);

// Emits the particle-local-to-world space transform via its function accessor (float4x4).
UE_API MIR::FValueRef EmitGetParticleToWorld(MIR::FEmitter& Em);

// Emits the world-to-instance-local transform (float4x4).
UE_API MIR::FValueRef EmitGetWorldToInstance(MIR::FEmitter& Em);

// Emits the world-to-instance-local transform as a double-float (LWC) matrix.
UE_API MIR::FValueRef EmitGetWorldToInstanceDF(MIR::FEmitter& Em);

// Emits the instance-local-to-world transform as a double-float (LWC) matrix.
UE_API MIR::FValueRef EmitGetInstanceToWorldDF(MIR::FEmitter& Em);

// Emits the instance-local-to-world transform (float4x4).
UE_API MIR::FValueRef EmitGetInstanceToWorld(MIR::FEmitter& Em);

// Emits elapsed game time in seconds (float); affected by game pause.
UE_API MIR::FValueRef EmitGameTime(MIR::FEmitter& Em);

// Emits elapsed real time in seconds (float); unaffected by game pause.
UE_API MIR::FValueRef EmitRealTime(MIR::FEmitter& Em);

// Emits +1 for front-facing (non-mirrored) fragments and -1 for mirrored ones (float).
UE_API MIR::FValueRef EmitUnMirrored(MIR::FEmitter& Em);

// Emits the current frame index modulo 8 (int), for temporal/dither effects.
UE_API MIR::FValueRef EmitStateFrameIndexMod8(MIR::FEmitter& Em);

// Emits whether the material is currently being rendered into a global illumination pass (bool).
UE_API MIR::FValueRef EmitGIReplaceState(MIR::FEmitter& Em);

// Emits the illuminance (color) of the scene's main directional light (float3).
UE_API MIR::FValueRef EmitMainDirectionalLightIlluminance(MIR::FEmitter& Em);

// Emits the world-space direction toward the scene's main directional light (float3).
UE_API MIR::FValueRef EmitMainDirectionalLightDirection(MIR::FEmitter& Em);

// Emits the screen-space ddx of the decal's texture coordinates (float2).
UE_API MIR::FValueRef EmitDecalDDX(MIR::FEmitter& Em);

// Emits the screen-space ddy of the decal's texture coordinates (float2).
UE_API MIR::FValueRef EmitDecalDDY(MIR::FEmitter& Em);

// Emits the black-body radiation color for the given temperature in Kelvin (float3).
UE_API MIR::FValueRef EmitBlackBody(MIR::FEmitter& Em, MIR::FValueRef Temperature);

// Emits the Fresnel term (float); a null Normal defaults to the world-space pixel normal.
UE_API MIR::FValueRef EmitFresnel(MIR::FEmitter& Em, MIR::FValueRef Normal, MIR::FValueRef Exponent, MIR::FValueRef BaseReflectFraction);

// Emits and returns the Texture Coordinates value with given index (i.e. TexCoord0, TexCoord1, etc).
// Note: returned type is a float2
UE_API MIR::FValueRef EmitTexCoord(MIR::FEmitter& Em, int32 Index);

// Wraps a UV value with a pass-through marker extern whose Analyze callback sets the PotentiallyManipulateTexCoords flag.
UE_API MIR::FValueRef EmitPotentiallyManipulatedTexCoord(MIR::FEmitter& Em, MIR::FValueRef SourceUV);

// Emits and returns the local space position (float3) for the requested origin and offset mode.
UE_API MIR::FValueRef EmitLocalPosition(MIR::FEmitter& Em, ELocalPositionOrigin LocalOrigin, EPositionIncludedOffsets IncludedOffsets);

// Emits and returns the world space position for the requested offset mode. 
// Returned type is a float3 (camera-relative variants) or double3 (absolute variants).
UE_API MIR::FValueRef EmitWorldPosition(MIR::FEmitter& Em, EWorldPositionIncludedOffsets WorldPositionShaderOffset);

// Sanitizes to correct float/double type and returns InWorldPosition if it is valid.
// Otherwise emits and returns the world position with appropriate camera relative or absolute origin.
UE_API MIR::FValueRef EmitWorldPositionOrDefault(MIR::FEmitter& Em, MIR::FValueRef InWorldPosition, EPositionOrigin PositionOrigin);

enum class EActorOrObjectPosition
{
	Actor, Object,
};

// Emits and returns the actor's or object's world space position. Returned type is float3
// (CameraRelative) or double3 (Absolute). The HLSL composes
// Get[Previous]<Actor|Object>[Translated]WorldPosition(Parameters) based on emission context
// (previous frame, differential). Object has no previous-frame variant.
UE_API MIR::FValueRef EmitActorOrObjectPosition(MIR::FEmitter& Em, EActorOrObjectPosition Mode, EPositionOrigin Origin);

// Emits and returns the world space pixel normal value (float3).
UE_API MIR::FValueRef EmitPixelNormalWS(MIR::FEmitter& Em);

// Emits an exposed view property (camera position, view size, field of view, …); bInvProperty returns its inverse.
UE_API MIR::FValueRef EmitViewProperty(MIR::FEmitter& Em, EMaterialExposedViewProperty Property, bool bInvProperty = false);

// Emits and returns the vertex normal value (float3).
UE_API MIR::FValueRef EmitVertexNormal(MIR::FEmitter& Em);

// Emits and returns the vertex tangent value (float3).
UE_API MIR::FValueRef EmitVertexTangent(MIR::FEmitter& Em);

// Emits and returns the custom primitive data value with given index (float).
// SourceExpression is the expression requesting the data, if any. In the compatibility profile it is used to
// match the legacy UI domain check, which only tests the expression's own material.
UE_API MIR::FValueRef EmitCustomPrimitiveDataFloat1(MIR::FEmitter& Em, int32 Index, const UMaterialExpression* SourceExpression = nullptr);

// Emits and returns the custom primitive data value starting from given index (float4).
// This is equivalent to `Em.Vector(EmitCustomPrimitiveDataFloat1(Em, 10), ..., EmitCustomPrimitiveDataFloat1(Em, 13))`.
UE_API MIR::FValueRef EmitCustomPrimitiveDataFloat4(MIR::FEmitter& Em, int32 Index, const UMaterialExpression* SourceExpression = nullptr);

// State an expression keeps across builds, shared with the expressions referencing it (e.g. a loop and its loop
// iterations). It is per subgraph context, as an expression is built once per context it is instantiated in, but shared
// by the builds of an expression for different variants, requested outputs or Substrate positions.
template <typename T>
using TExpressionStates = TMap<TPair<const UMaterialExpression*, const MIR::FSubgraphContext*>, T>;

// Returns the state of Owner in the current subgraph context, default constructing it on first access. The reference is
// invalidated by the next access to a state of the same type.
template <typename T>
T& GetExpressionState(MIR::FEmitter& Em, const UMaterialExpression* Owner)
{
	TExpressionStates<T>& States = Em.BuildUserData().GetOrSetNew<TExpressionStates<T>>(FName(TEXT("MaterialToMIR.ExpressionStates")));
	const typename TExpressionStates<T>::KeyType Key(Owner, Em.GetSubgraphContext());
	return States.FindOrAdd(Key);
}

// Returns the state of Owner in the current subgraph context, or null if it was never accessed.
template <typename T>
T* FindExpressionState(MIR::FEmitter& Em, const UMaterialExpression* Owner)
{
	TExpressionStates<T>* States = Em.BuildUserData().Get<TExpressionStates<T>>(FName(TEXT("MaterialToMIR.ExpressionStates")));
	const typename TExpressionStates<T>::KeyType Key(Owner, Em.GetSubgraphContext());
	return States ? States->Find(Key) : nullptr;
}

} // MaterialToMIR

#undef UE_API

#endif // WITH_EDITOR
