// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MaterialValueType.h"
#include "MIR/MIREmitter.h"

class FMaterial;
class FMaterialEmitter;
struct FShaderCompilerEnvironment;
class URuntimeVirtualTexture;
class UTexture;
class UTextureCollection;
enum class EMaterialCacheAttribute : uint8;
struct FMaterialCacheTagLayout;

#if WITH_EDITOR

namespace MaterialToMIR::VirtualTexture
{

// Returns the user type used by ordinary virtual textures.
ENGINE_API MIR::FType GetType();

// Returns the runtime virtual texture type for the requested page-table mode.
ENGINE_API MIR::FType GetRuntimeType(bool bAdaptive);

// Returns the user type used by mesh-paint virtual textures.
ENGINE_API MIR::FType GetMeshPaintType();

// Reports whether Type belongs to this virtual texture module.
ENGINE_API bool IsType(MIR::FType Type);

// Reports whether Type is a virtual texture collection type.
ENGINE_API bool IsCollectionType(MIR::FType Type);

// Reports whether a texture value selects a member of a virtual collection.
ENGINE_API bool IsTextureFromCollection(MIR::FValueRef Value);

// Reports whether Type is the mesh-paint virtual texture type.
ENGINE_API bool IsMeshPaintType(MIR::FType Type);

// Maps a virtual texture type to its material value type.
ENGINE_API EMaterialValueType GetMaterialValueType(MIR::FType Type);

// Returns the material value type represented by a texture object.
ENGINE_API EMaterialValueType GetTextureMaterialValueType(const UObject* TextureObject);

// Adapts a virtual texture source to the texture and sampler ABI used by custom HLSL.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitCustomHLSLTextureInput(FMaterialEmitter& Em, MIR::FValueRef Value);

// Returns the uniform texture reference assigned during analysis.
ENGINE_API int32 GetTextureReferenceIndex(const MIR::FModule& Module, const MIR::FValue* Value);

// Unwraps a virtual texture source to its underlying texture uniform.
[[nodiscard]] ENGINE_API MIR::FValueRef GetTextureUniformValue(MIR::FValueRef Value);

// Unwraps a virtual texture source while preserving side effects.
[[nodiscard]] ENGINE_API MIR::FValueRef GetTextureUniformValue(FMaterialEmitter& Em, MIR::FValueRef Value);

// Emits a texture uniform, using a virtual texture source when required.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureUniform(FMaterialEmitter& Em, FName Name, UTexture* Texture, EMaterialSamplerType SamplerType);

// Emits a runtime virtual texture source with optional preallocated stack indices.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitRuntimeTextureUniform(FMaterialEmitter& Em, FName Name, URuntimeVirtualTexture* VirtualTexture, EMaterialSamplerType SamplerType, int32 VTLayerIndex = INDEX_NONE, int32 VTPageTableIndex = 0);

// Emits the mesh-paint virtual texture source.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitMeshPaintTexture(FMaterialEmitter& Em);

// Emits an indirect virtual texture collection source.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureCollection(FMaterialEmitter& Em, FName Name, UTextureCollection* TextureCollection);

// Selects a typed virtual texture from an indirect collection.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureFromCollection(FMaterialEmitter& Em, MIR::FValueRef Collection, MIR::FValueRef Index, MIR::FType MemberType);

// Returns the runtime element count of an indirect texture collection.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureCollectionCount(FMaterialEmitter& Em, MIR::FValueRef Collection);

// Gathers a channel from a virtual texture and records feedback when enabled.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureGather(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::ETextureReadMode GatherMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Samples a virtual texture with implicit derivatives and optional feedback.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureSample(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Samples an explicit virtual texture mip and records feedback when enabled.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureSampleLevel(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipLevel, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Samples a virtual texture with a mip bias and optional feedback.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureSampleBias(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipBias, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

// Samples a virtual texture with explicit gradients and optional feedback.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureSampleGrad(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

enum class EMaterialCacheAttributeDecode : uint8
{
	None,
	WorldSpaceNormal,
	WorldSpaceGeometricNormal,
	TangentSpaceNormal,
	BaseColorYCoCg,
};

struct FMaterialCacheAttributeDecode
{
	int32 LayerIndex = INDEX_NONE;
	int32 SwizzleOffset = 0;
	int32 StoredComponentCount = 0;
	EMaterialCacheAttributeDecode Op = EMaterialCacheAttributeDecode::None;
};

ENGINE_API MIR::FType GetMaterialCacheFieldType();

ENGINE_API bool IsMaterialCacheFieldType(MIR::FType Type);

// Registers a MaterialCache tag layout and returns its stack index.
ENGINE_API int32 RegisterMaterialCacheTagStack(FMaterialEmitter& Em, const FMaterialCacheTagLayout& Layout);

/** Registers a MaterialCache field parameter and returns its field stack index */
ENGINE_API int32 RegisterMaterialCacheFieldStack(FMaterialEmitter& Em, FName ParameterName);

// Returns the ABuffer user type associated with a MaterialCache stack.
ENGINE_API MIR::FType GetMaterialCacheABufferType(FMaterialEmitter& Em, int32 StackIndex);

// Emits one virtual texture layer from a MaterialCache stack.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitMaterialCacheTexture(FMaterialEmitter& Em, int32 StackIndex, int32 LayerIndex);

/** Binds a MaterialCache texture source to a tag descriptor offset, null for the shaded primitive's own */
[[nodiscard]] ENGINE_API MIR::FValueRef EmitMaterialCacheBinding(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TagOffset);

/** Returns the layer and decode operation for the attribute at PackedAttributeIndex */
ENGINE_API FMaterialCacheAttributeDecode GetMaterialCacheAttributeDecode(const FMaterialCacheTagLayout& Layout, int32 PackedAttributeIndex);

// Keeps writer errors live even when no MaterialCache output could be emitted.
[[nodiscard]] ENGINE_API MIR::FValueRef RetainMaterialCacheError(FMaterialEmitter& Em, MIR::FValueRef Value);

// Records the ABuffer output, returning a retained error for duplicate writers.
[[nodiscard]] ENGINE_API MIR::FValueRef RecordMaterialCacheOutput(FMaterialEmitter& Em, int32 StackIndex, MIR::FValueRef Value, const TCHAR* TagName);

// Returns whether the built expression graph of Module samples or writes the Material Cache.
ENGINE_API bool UsesMaterialCache(const MIR::FModule& Module);

// Emits deferred MaterialCache outputs. Called by the graph builder at root scope once the expression graph is built.
ENGINE_API void PostBuild(FMaterialEmitter& Em, MIR::FModule& Module);

// Completes virtual texture analysis after the MIR analyzer has run.
ENGINE_API void PostAnalysis(MIR::FModule& Module);

// Adds virtual texture template parameters required by generated material HLSL.
ENGINE_API void GenerateHLSL(const FMaterial* Material, const MIR::FModule* Module, TMap<FString, FString>& OutParameters);

// Adds virtual texture defines required by shader compilation.
ENGINE_API void ModifyCompilationEnvironment(const FMaterial* Material, const MIR::FModule* Module, FShaderCompilerEnvironment& OutEnvironment);

} // namespace MaterialToMIR::VirtualTexture

#endif // WITH_EDITOR
