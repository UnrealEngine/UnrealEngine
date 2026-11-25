// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Containers/Map.h"
#include "Engine/EngineTypes.h"
#include "Materials/MaterialParameters.h"
#include "MIR/MIRTypes.h"
#include "Shader/Preshader2.h"

class FMaterialFrontend;
class UObject;

namespace MIR
{
	class FModule;
	struct FModuleAnalysisResult;
	struct FTextureUniform;
	struct FValue;
}

// What provides the value of a uniform the material frontend declares.
struct FMaterialUniformSource
{
	MIR::FType Type;

	// The parameter the value is read from, with its owner (a material layer or blend, none for global parameters).
	// The name is None for a texture or texture collection no parameter overrides, and for a value read from a texture.
	FMaterialParameterInfo ParameterInfo;

	// Numeric parameter: its default value, a constant.
	const MIR::FValue* DefaultValue = nullptr;

	// Numeric parameter: the kind of material parameter it is, None for the kind matching Type.
	EMaterialParameterType ParameterType = EMaterialParameterType::None;

	// Texture or texture collection: the object bound by default.
	UObject* DefaultObject = nullptr;

	// Value read from a texture, such as its size: the operation reading it (Invalid for the other sources), the
	// uniform of the texture and the data the operation takes.
	EPreshader2Opcode TextureOp = EPreshader2Opcode::Invalid;
	const MIR::FTextureUniform* TextureUniform = nullptr;
	int32 TextureOpData = 0;

	bool operator==(const FMaterialUniformSource& Other) const = default;

	friend uint32 GetTypeHash(const FMaterialUniformSource& Source);
};

// The uniforms a material module declares and what each one reads.
struct FMaterialUniformSources
{
	// Returns the uniform declared for Source, null if none was.
	MIR::FValue* FindUniform(const FMaterialUniformSource& Source) const { return Uniforms.FindRef(Source); }

	// Records Uniform as the uniform declared for Source. SamplerType is the sampler type a texture is declared with.
	void Add(const FMaterialUniformSource& Source, MIR::FValue* Uniform, EMaterialSamplerType SamplerType = SAMPLERTYPE_MAX);

	// Returns the source of Uniform, null if it has none.
	const FMaterialUniformSource* FindSource(const MIR::FValue* Uniform) const { return Sources.Find(Uniform); }

	// Returns the source of Uniform, which must have one.
	const FMaterialUniformSource& GetSource(const MIR::FValue* Uniform) const { return Sources.FindChecked(Uniform); }

	// Returns the sampler type the texture Uniform was first declared with, SAMPLERTYPE_MAX if none.
	EMaterialSamplerType GetSamplerType(const MIR::FValue* Uniform) const;

	// Returns the slot a texture or texture collection uniform is bound to among the ones of its type, INDEX_NONE if none.
	int32 GetUniformIndex(const MIR::FValue* Uniform) const;
	void SetUniformIndex(const MIR::FValue* Uniform, int32 UniformIndex) { UniformIndices.Add(Uniform, UniformIndex); }

private:
	TMap<FMaterialUniformSource, MIR::FValue*> Uniforms;
	TMap<const MIR::FValue*, FMaterialUniformSource> Sources;
	TMap<const MIR::FValue*, EMaterialSamplerType> SamplerTypes;
	TMap<const MIR::FValue*, int32> UniformIndices;
};

namespace MaterialTranslation
{

// Registers the live uniforms of an analyzed module with the uniform expression set of its compilation output,
// along with the preshader buffer layout and bytecode. Uniforms the material has no value for are module errors.
void RegisterMaterialUniforms(MIR::FModule& Module, const MIR::FModuleAnalysisResult& Analysis, FMaterialFrontend& Frontend);

} // namespace MaterialTranslation

#endif // WITH_EDITOR
