// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The texture kinds the material emitter translates through an interface instead of knowing them: virtual textures
// (streamed, runtime and mesh paint), virtual texture collections and material cache fields. They are all MIR user
// types, so the emitter checks IsUserType() before asking, and ordinary textures never reach the interface.

#pragma once

#if WITH_EDITOR

#include "MaterialValueType.h"
#include "MIR/MIREmitter.h"

class FMaterialEmitter;
class UObject;
class UTexture;
class UTextureCollection;
enum EMaterialSamplerType : int;

namespace MaterialTranslation
{

class ITextureKindTranslator
{
public:
	virtual ~ITextureKindTranslator() = default;

	// The MIR type of MCT_TextureVirtual, MCT_TextureMeshPaint or MCT_MaterialCacheField.
	virtual MIR::FType GetType(EMaterialValueType Type) const = 0;

	// The material value type of a user type, MCT_Unknown if it isn't one of these kinds.
	virtual EMaterialValueType GetMaterialValueType(MIR::FType Type) const = 0;

	// The material value type of a texture object that isn't a UTexture (a runtime virtual texture), MCT_Unknown for others.
	virtual EMaterialValueType GetMaterialValueType(const UObject* TextureObject) const = 0;

	// Whether a user type is a virtual texture, or a virtual texture collection.
	virtual bool IsTexture(MIR::FType Type) const = 0;
	virtual bool IsCollection(MIR::FType Type) const = 0;

	// Whether Value is a texture read from a virtual texture collection. It has no texture object or size.
	virtual bool IsTextureFromCollection(MIR::FValueRef Value) const = 0;

	// The texture uniform under the virtual texture Value; the second keeps the side effects Value carries.
	virtual MIR::FValueRef GetUniformValue(MIR::FValueRef Value) const = 0;
	virtual MIR::FValueRef EmitUniformValue(FMaterialEmitter& Em, MIR::FValueRef Value) const = 0;

	// The index of the texture reference of the virtual texture Value, from the analysis of Module.
	virtual int32 GetReferenceIndex(const MIR::FModule& Module, const MIR::FValue* Value) const = 0;

	// The virtual texture uniform of Texture, a texture of MCT_TextureVirtual.
	virtual MIR::FValueRef EmitTextureUniform(FMaterialEmitter& Em, FName Name, UTexture* Texture, EMaterialSamplerType SamplerType) const = 0;

	// The uniform of a virtual texture collection.
	virtual MIR::FValueRef EmitCollectionUniform(FMaterialEmitter& Em, FName Name, UTextureCollection* TextureCollection) const = 0;

	// The mesh paint virtual texture of the shaded primitive.
	virtual MIR::FValueRef EmitMeshPaintTexture(FMaterialEmitter& Em) const = 0;

	// The material cache field parameter ParameterName.
	virtual MIR::FValueRef EmitMaterialCacheFieldParameter(FMaterialEmitter& Em, FName ParameterName) const = 0;

	// Reads of a virtual texture, as the FMaterialEmitter texture reads of the same names.
	virtual MIR::FValueRef EmitGather(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::ETextureReadMode GatherMode, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback) const = 0;
	virtual MIR::FValueRef EmitSample(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback) const = 0;
	virtual MIR::FValueRef EmitSampleLevel(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipLevel, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback) const = 0;
	virtual MIR::FValueRef EmitSampleBias(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef MipBias, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback) const = 0;
	virtual MIR::FValueRef EmitSampleGrad(FMaterialEmitter& Em, MIR::FValueRef Texture, MIR::FValueRef TexCoord, MIR::FValueRef TexCoordDdx, MIR::FValueRef TexCoordDdy, bool bAutomaticViewMipBias, const MIR::FTextureSampleAttributes& Attributes, bool bEnableFeedback) const = 0;

	// The virtual texture Value as custom HLSL takes a texture and its sampler.
	virtual MIR::FValueRef EmitCustomHLSLInput(FMaterialEmitter& Em, MIR::FValueRef Value) const = 0;

	// The texture at Index of the virtual texture collection Collection, and the number of textures in it.
	virtual MIR::FValueRef EmitTextureFromCollection(FMaterialEmitter& Em, MIR::FValueRef Collection, MIR::FValueRef Index, MIR::FType MemberType) const = 0;
	virtual MIR::FValueRef EmitCollectionCount(FMaterialEmitter& Em, MIR::FValueRef Collection) const = 0;
};

// The texture kind translator of the process, Engine's. Change it during static initialization only, to one that
// outlives every translation: translations on other threads read it without synchronization.
extern const ITextureKindTranslator* GTextureKindTranslator;

} // namespace MaterialTranslation

#endif // WITH_EDITOR
