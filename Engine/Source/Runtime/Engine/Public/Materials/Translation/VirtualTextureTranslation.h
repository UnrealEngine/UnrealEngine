// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MaterialValueType.h"
#include "MIR/MIREmitter.h"
#include "Materials/Translation/MaterialEmitter.h"

class FMaterial;
struct FShaderCompilerEnvironment;
class URuntimeVirtualTexture;
class UTexture;
class UTextureCollection;
enum class EMaterialCacheAttribute : uint8;
struct FMaterialCacheTagLayout;

#if WITH_EDITOR

namespace MaterialTranslation
{

ENGINE_API MIR::FType GetVirtualTextureType();

ENGINE_API MIR::FType GetRuntimeVirtualTextureType(bool bAdaptive);

ENGINE_API MIR::FType GetMeshPaintVirtualTextureType();

ENGINE_API bool IsVirtualTextureType(MIR::FType Type);

ENGINE_API bool IsVirtualTextureCollectionType(MIR::FType Type);

ENGINE_API bool IsTextureFromVirtualCollection(MIR::FValueRef Value);

ENGINE_API bool IsMeshPaintVirtualTextureType(MIR::FType Type);

ENGINE_API EMaterialValueType GetVirtualTextureMaterialValueType(MIR::FType Type);

ENGINE_API EMaterialValueType GetVirtualTextureMaterialValueType(const UObject* TextureObject);

// Adapts a virtual texture source to the texture and sampler ABI used by custom HLSL.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureCustomHLSLInput(FMaterialEmitter& Em, MIR::FValueRef Value);

// Returns the uniform texture reference assigned during analysis.
ENGINE_API int32 GetVirtualTextureReferenceIndex(const MIR::FModule& Module, const MIR::FValue* Value);

// Unwraps a virtual texture source to its underlying texture uniform.
[[nodiscard]] ENGINE_API MIR::FValueRef GetVirtualTextureUniformValue(MIR::FValueRef Value);

// As above, preserving side effects.
[[nodiscard]] ENGINE_API MIR::FValueRef GetVirtualTextureUniformValue(FMaterialEmitter& Em, MIR::FValueRef Value);

// Emits a texture uniform, using a virtual texture source when required.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureUniform(FMaterialEmitter& Em, FName Name, UTexture* Texture, EMaterialSamplerType SamplerType);

// Emits a runtime virtual texture source, optionally at preallocated stack indices.
[[nodiscard]] ENGINE_API MIR::FValueRef EmitRuntimeVirtualTextureUniform(FMaterialEmitter& Em, FName Name, URuntimeVirtualTexture* VirtualTexture, EMaterialSamplerType SamplerType, int32 VTLayerIndex = INDEX_NONE, int32 VTPageTableIndex = 0);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitMeshPaintVirtualTexture(FMaterialEmitter& Em);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureCollection(FMaterialEmitter& Em, FName Name, UTextureCollection* TextureCollection);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitTextureFromVirtualCollection(FMaterialEmitter& Em, MIR::FValueRef Collection, MIR::FValueRef Index, MIR::FType MemberType);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureCollectionCount(FMaterialEmitter& Em, MIR::FValueRef Collection);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureGather(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::ETextureReadMode GatherMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureSample(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureSampleLevel(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipLevel, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureSampleBias(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipBias, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitVirtualTextureSampleGrad(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback = true);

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

// Why a tag of Layout can't be written or sampled (no layers, or missing those surface distance is reconstructed from),
// empty if it can. Same checks as the legacy translator.
FString GetMaterialCacheTagLayoutError(const FMaterialCacheTagLayout& Layout);

// Returns the stack index, reusing the stack of an identical layout.
ENGINE_API int32 RegisterMaterialCacheTagStack(FMaterialEmitter& Em, const FMaterialCacheTagLayout& Layout);

/** Returns the field stack index, reusing the stack of the same parameter */
ENGINE_API int32 RegisterMaterialCacheFieldStack(FMaterialEmitter& Em, FName ParameterName);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitMaterialCacheFieldParameter(FMaterialEmitter& Em, FName ParameterName);

// The struct of the values a runtime virtual texture sample holds.
ENGINE_API const MIR::FAggregate* GetRuntimeVirtualTextureSampleAggregate();

// Samples a runtime virtual texture.
MIR::FValueRef EmitRuntimeVirtualTextureSample(FMaterialEmitter& Em, const FMaterialEmitter::FRuntimeVirtualTextureSampleParams& Params);

// The structs of the source and of the options of a Material Cache sample.
ENGINE_API const MIR::FAggregate* GetMaterialCacheSourceAggregate();
ENGINE_API const MIR::FAggregate* GetMaterialCacheOptionsAggregate();

// The source of a Material Cache sample, and the sample itself.
MIR::FValueRef EmitMaterialCacheSource(FMaterialEmitter& Em, FMaterialEmitter::EMaterialCacheSource Kind, MIR::FValueRef Value);
MIR::FValueRef SetMaterialCacheSampleSource(FMaterialEmitter& Em, FMaterialEmitter::FMaterialCacheSampleParams& Params, MIR::FValueRef Source, MIR::FValueRef Options);
MIR::FValueRef EmitMaterialCacheSample(FMaterialEmitter& Em, const FMaterialEmitter::FMaterialCacheSampleParams& Params);

ENGINE_API MIR::FType GetMaterialCacheABufferType(FMaterialEmitter& Em, int32 StackIndex);

[[nodiscard]] ENGINE_API MIR::FValueRef EmitMaterialCacheTexture(FMaterialEmitter& Em, int32 StackIndex, int32 LayerIndex);

/** A null TagOffset binds the shaded primitive's own tag */
[[nodiscard]] ENGINE_API MIR::FValueRef EmitMaterialCacheBinding(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TagOffset);

ENGINE_API FMaterialCacheAttributeDecode GetMaterialCacheAttributeDecode(const FMaterialCacheTagLayout& Layout, int32 PackedAttributeIndex);

// Keeps a writer error live so compatibility compiles still report it, even when no MaterialCache output is emitted.
[[nodiscard]] ENGINE_API MIR::FValueRef RetainMaterialCacheError(FMaterialEmitter& Em, MIR::FValueRef Value);

// Returns a retained error if the stack already has a writer.
[[nodiscard]] ENGINE_API MIR::FValueRef RecordMaterialCacheOutput(FMaterialEmitter& Em, int32 StackIndex, MIR::FValueRef Value, const TCHAR* TagName);

ENGINE_API bool UsesMaterialCache(const MIR::FModule& Module);

// Emits deferred MaterialCache outputs. Called at root scope once the expression graph is built.
ENGINE_API void PostBuildVirtualTextures(FMaterialEmitter& Em, MIR::FModule& Module);

ENGINE_API void PostAnalyzeVirtualTextures(MIR::FModule& Module);

// Gets what the virtual texture stack with the given index reads once the module is analyzed: the uniform value of the
// virtual texture of each layer, null for a layer no texture is set to, and the index of the referenced texture the
// stack is preallocated for, INDEX_NONE if none.
void GetVirtualTextureStackLayout(const MIR::FModule& Module, int32 StackIndex, TArray<const MIR::FValue*, TInlineAllocator<VIRTUALTEXTURE_SPACE_MAXLAYERS>>& OutLayers, int32& OutPreallocatedStackTextureIndex);

// Gets the tag of each material cache tag stack of the module and the parameter of each of its field stacks.
void GetMaterialCacheStacks(const MIR::FModule& Module, TArray<FGuid>& OutTags, TArray<FMaterialParameterInfo>& OutFieldParameters);

ENGINE_API void GenerateVirtualTextureHLSL(const FMaterial* Material, const MIR::FModule* Module, TMap<FString, FString>& OutParameters);

ENGINE_API void ModifyVirtualTextureCompilationEnvironment(const FMaterial* Material, const MIR::FModule* Module, FShaderCompilerEnvironment& OutEnvironment);

} // namespace MaterialTranslation

#endif // WITH_EDITOR
