// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/MaterialUniforms.h"

#if WITH_EDITOR

#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/Translation/MaterialFrontend.h"
#include "Materials/Translation/MaterialModuleData.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRModuleAnalyzer.h"
#include "MIR/MIRPreshader.h"
#include "MIR/MIRUtils.h"
#include "MIR/MIRValues.h"
#include "Shader/ShaderTypes.h"

uint32 GetTypeHash(const FMaterialUniformSource& Source)
{
	uint32 Hash = HashCombineFast(GetTypeHash(Source.Type), GetTypeHash(Source.ParameterInfo));
	Hash = HashCombineFast(Hash, PointerHash(Source.DefaultValue));
	Hash = HashCombineFast(Hash, GetTypeHash((uint8)Source.ParameterType));
	Hash = HashCombineFast(Hash, PointerHash(Source.DefaultObject));
	Hash = HashCombineFast(Hash, GetTypeHash((uint8)Source.TextureOp));
	Hash = HashCombineFast(Hash, PointerHash(Source.TextureUniform));
	Hash = HashCombineFast(Hash, GetTypeHash(Source.TextureOpData));
	return Hash;
}

void FMaterialUniformSources::Add(const FMaterialUniformSource& Source, MIR::FValue* Uniform, EMaterialSamplerType SamplerType)
{
	Uniforms.Add(Source, Uniform);
	Sources.Add(Uniform, Source);
	if (SamplerType != SAMPLERTYPE_MAX)
	{
		SamplerTypes.Add(Uniform, SamplerType);
	}
}

EMaterialSamplerType FMaterialUniformSources::GetSamplerType(const MIR::FValue* Uniform) const
{
	const EMaterialSamplerType* SamplerType = SamplerTypes.Find(Uniform);
	return SamplerType ? *SamplerType : SAMPLERTYPE_MAX;
}

int32 FMaterialUniformSources::GetUniformIndex(const MIR::FValue* Uniform) const
{
	const int32* UniformIndex = UniformIndices.Find(Uniform);
	return UniformIndex ? *UniformIndex : INDEX_NONE;
}

namespace
{

// Maps built-in texture types to their material parameter representation.
EMaterialTextureParameterType TextureTypeToParameterType(MIR::FType Type)
{
	switch (Type.GetKind())
	{
		case MIR::ETypeKind::Texture2D: return EMaterialTextureParameterType::Standard2D;
		case MIR::ETypeKind::Texture2DArray: return EMaterialTextureParameterType::Array2D;
		case MIR::ETypeKind::TextureCube: return EMaterialTextureParameterType::Cube;
		case MIR::ETypeKind::TextureCubeArray: return EMaterialTextureParameterType::ArrayCube;
		case MIR::ETypeKind::Texture3D: return EMaterialTextureParameterType::Volume;
		case MIR::ETypeKind::SparseVolumeTexture: return EMaterialTextureParameterType::SparseVolume;
		default: UE_MIR_UNREACHABLE();
	}
}

// Returns the shader frequencies of the stages Value was analyzed in.
EShaderFrequencyMask GetShaderFrequencyMask(const MIR::FValue* Value)
{
	EShaderFrequencyMask Mask = 0;
	if (Value->IsAnalyzed(MIR::Stage_Vertex))
	{
		Mask |= static_cast<EShaderFrequencyMask>(1u << SF_Vertex);
	}
	if (Value->IsAnalyzed(MIR::Stage_Pixel))
	{
		Mask |= static_cast<EShaderFrequencyMask>(1u << SF_Pixel);
	}
	if (Value->IsAnalyzed(MIR::Stage_Compute))
	{
		Mask |= static_cast<EShaderFrequencyMask>(1u << SF_Compute);
	}
	return Mask;
}

// Returns the kind of numeric material parameter holding a value of the given type, None if no kind does.
EMaterialParameterType GetNumericParameterType(MIR::FType Type)
{
	if (Type == MIR::FType::MakeFloatScalar())
	{
		return EMaterialParameterType::Scalar;
	}
	if (Type == MIR::FType::MakeFloatVector(4))
	{
		return EMaterialParameterType::Vector;
	}
	if (Type == MIR::FType::MakeDoubleVector(4))
	{
		return EMaterialParameterType::DoubleVector;
	}
	if (Type == MIR::FType::MakeBoolScalar())
	{
		return EMaterialParameterType::StaticSwitch;
	}
	return EMaterialParameterType::None;
}

const MIR::FConstant* GetConstantComponent(const MIR::FValue* Constant, int32 Index)
{
	if (const MIR::FConstant* Scalar = MIR::As<MIR::FConstant>(Constant))
	{
		check(Index == 0);
		return Scalar;
	}
	else
	{
		return MIR::As<MIR::FConstant>(MIR::As<MIR::FComposite>(Constant)->GetComponents()[Index]);
	}
}

UE::Shader::FValue ConstantToShaderValue(const MIR::FValue* Constant)
{
	UE::Shader::FValue ShaderValue;
	ShaderValue.Type = Constant->Type.ToValueType();

	MIR::FPrimitive PrimitiveType = Constant->Type.GetPrimitive();
	for (int i = 0, NumComponents = PrimitiveType.NumComponents(); i < NumComponents; ++i)
	{
		switch (PrimitiveType.ScalarKind)
		{
			case MIR::EScalarKind::Boolean: ShaderValue.Component.Add(GetConstantComponent(Constant, i)->Boolean); break;
			case MIR::EScalarKind::Integer: ShaderValue.Component.Add((int)GetConstantComponent(Constant, i)->Integer); break;
			case MIR::EScalarKind::Float:   ShaderValue.Component.Add(GetConstantComponent(Constant, i)->Float); break;
			case MIR::EScalarKind::Double:  ShaderValue.Component.Add(GetConstantComponent(Constant, i)->Double); break;
		}
	}

	return ShaderValue;
}

struct FMaterialUniformRegistrar
{
	MIR::FModule& Module;
	FMaterialFrontend& Frontend;
	FMaterialModuleData& ModuleData;
	FUniformExpressionSet& UniformExpressionSet;

	// Maps default values to their offset in the default values of the uniform expression set.
	TMap<UE::Shader::FValue, uint32> DefaultValueOffsets;

	FMaterialUniformRegistrar(MIR::FModule& InModule, FMaterialFrontend& InFrontend)
		: Module(InModule)
		, Frontend(InFrontend)
		, ModuleData(FMaterialModuleData::Get(InModule))
		, UniformExpressionSet(ModuleData.CompilationOutput.UniformExpressionSet)
	{
	}

	void ReportError(const MIR::FValue* Uniform, FString Message)
	{
		const MIR::FValueSource* Source = Frontend.FindSource(Uniform);

		// A texture is registered once for itself and once for each value read from it.
		if (Module.GetErrors().ContainsByPredicate([Source, &Message](const MIR::FModule::FError& Error) { return Error.Source == Source && Error.Message == Message; }))
		{
			return;
		}
		Module.AddError(Source, MoveTemp(Message));
	}

	void RegisterPrimitiveUniform(const MIR::FPrimitiveUniform* Uniform)
	{
		const FMaterialUniformSource& Source = ModuleData.UniformSources.GetSource(Uniform);
		if (Source.TextureOp != EPreshader2Opcode::Invalid)
		{
			RegisterTextureValue(Uniform, Source);
		}
		else
		{
			RegisterNumericParameter(Uniform, Source);
		}
	}

	void RegisterNumericParameter(const MIR::FPrimitiveUniform* Uniform, const FMaterialUniformSource& Source)
	{
		// TODO: By the way material parameters work we are confined to only a very limited set of types that we could potentially support.
		//       We should rework the parameter system to accept any primitive type: for example, we should split parameters into "primitive" parameters
		//       and all other "object" (e.g. texture) parameters. Then make primitive parameter be of any primitive type.
		// The source names the kind of parameter when it is not the one matching the type, like a toon profile, a float.
		const EMaterialParameterType ParameterType = Source.ParameterType != EMaterialParameterType::None ? Source.ParameterType : GetNumericParameterType(Uniform->Type);
		if (ParameterType == EMaterialParameterType::None)
		{
			ReportError(Uniform, FString::Printf(TEXT("Material parameters can currently only be of these types: float, float4, double4 or bool. Specified type is '%s'."), *Uniform->Type.GetSpelling()));
			return;
		}

		checkf(Source.DefaultValue, TEXT("The uniform reads no source the material frontend registered, declare it through FMaterialEmitter."));
		const UE::Shader::FValue DefaultValue = ConstantToShaderValue(Source.DefaultValue);
		uint32 DefaultValueOffset = 0;
		if (!MIR::Find(DefaultValueOffsets, DefaultValue, DefaultValueOffset))
		{
			DefaultValueOffset = UniformExpressionSet.AddDefaultParameterValue(DefaultValue);
			DefaultValueOffsets.Add(DefaultValue, DefaultValueOffset);
		}

		const int32 ParameterIndex = UniformExpressionSet.FindOrAddNumericParameter(ParameterType, Source.ParameterInfo, DefaultValueOffset);

		// The offset is in bits for a bool, which is bit packed.
		const int32 Offset = Uniform->Analysis_PreshaderOffset - 1;
		const int32 NumComponents = Uniform->Analysis_NumAllocatedComponents();
		UniformExpressionSet.AddNumericParameterEvaluation(ParameterIndex, Offset, NumComponents);

		Frontend.OnUniformParameterAllocated(Source.ParameterInfo.Name, Offset, Uniform->Type.GetPrimitive().ScalarKind, NumComponents);
	}

	// Registers the preshader operation computing the value a primitive uniform reads from a texture.
	void RegisterTextureValue(const MIR::FPrimitiveUniform* Uniform, const FMaterialUniformSource& Source)
	{
		// A texture a value is read from is one of the textures of the material.
		const MIR::FTextureUniform* TextureUniform = Source.TextureUniform;
		RegisterTexture(TextureUniform, GetShaderFrequencyMask(Uniform));

		const FMaterialParameterInfo& TextureParameterInfo = ModuleData.UniformSources.GetSource(TextureUniform).ParameterInfo;
		const int32 TextureIndex = ModuleData.ResolveTextureIndex(TextureUniform->Texture);

		// Shaders read doubles in the LWC representation.
		EPreshader2Type Preshader2Type = MIR::FPreshaderEmitter::ToPreshader2Type(Uniform->Type.GetPrimitive().ScalarKind);
		if (Preshader2Type == EPreshader2Type::Double)
		{
			Preshader2Type = EPreshader2Type::LWC;
		}
		const int32 Offset = Uniform->Analysis_PreshaderOffset - 1;
		const int32 NumComponents = Uniform->Analysis_NumAllocatedComponents();
		UE::Preshader2::EmitTextureOp(UniformExpressionSet.GetPreshaderData(), Source.TextureOp, Preshader2Type, (uint8)NumComponents, (uint16)Offset,
			FHashedMaterialParameterInfo(TextureParameterInfo), TextureIndex, Source.TextureOpData);
	}

	void RegisterTexture(const MIR::FTextureUniform* Uniform, EShaderFrequencyMask ShaderFrequencyMask)
	{
		// The externs reading a texture of a user-defined type register it.
		if (Uniform->Type.IsUserType())
		{
			return;
		}

		const int32 TextureIndex = ModuleData.ResolveTextureIndex(Uniform->Texture);
		if (TextureIndex == INDEX_NONE)
		{
			ReportError(Uniform, FString::Printf(TEXT("Could not resolve referenced texture '%s'."), *GetNameSafe(Uniform->Texture)));
			return;
		}

		if (Uniform->Type.Is(MIR::ETypeKind::TextureExternal))
		{
			const FMaterialExternalTextureParameterInfo ExternalTextureInfo
			{
				.ExternalTextureGuid = CastChecked<UTexture>(Uniform->Texture)->GetExternalTextureGuid(),
				.SourceTextureIndex = TextureIndex,
			};
			ModuleData.UniformSources.SetUniformIndex(Uniform, UniformExpressionSet.FindOrAddExternalTextureParameter(ExternalTextureInfo));
			return;
		}

		const FMaterialTextureParameterInfo TextureParameterInfo
		{
			.ParameterInfo            = ModuleData.UniformSources.GetSource(Uniform).ParameterInfo,
			.TextureIndex             = TextureIndex,
			.SamplerSource            = SSM_FromTextureAsset,
			.bResolvedHalfPrecision   = IsLDRSamplerType(ModuleData.UniformSources.GetSamplerType(Uniform)) && !IsHDRTexture(Uniform->Texture),
		};

		const EMaterialTextureParameterType ParameterType = TextureTypeToParameterType(Uniform->Type);
		const int32 UniformIndex = UniformExpressionSet.FindOrAddTextureParameter(ParameterType, TextureParameterInfo);
		ModuleData.UniformSources.SetUniformIndex(Uniform, UniformIndex);
		UniformExpressionSet.AddTextureShaderFrequencyMask(ParameterType, UniformIndex, ShaderFrequencyMask);

		// The element type the texture is declared with must match the precision its reads resolved to.
		if (Uniform->Analysis_ReadPrecision != MIR::ETextureUniformPrecision::Unresolved)
		{
			UniformExpressionSet.SetTextureResolvedHalfPrecision(ParameterType, UniformIndex, Uniform->Analysis_ReadPrecision == MIR::ETextureUniformPrecision::Half);
		}
	}

	void RegisterTextureCollection(const MIR::FTextureCollectionUniform* Uniform)
	{
		UTextureCollection* Collection = Uniform->TextureCollection;
		const int32 TextureCollectionIndex = ModuleData.ResolveTextureCollectionIndex(Collection);
		if (TextureCollectionIndex == INDEX_NONE)
		{
			ReportError(Uniform, FString::Printf(TEXT("Could not resolve referenced texture collection '%s'."), *Collection->GetName()));
			return;
		}

		FMaterialTextureCollectionParameterInfo Info;
		Info.ParameterInfo = ModuleData.UniformSources.GetSource(Uniform).ParameterInfo;
		Info.TextureCollectionIndex = TextureCollectionIndex;
		Info.ShaderFrequencyMask = static_cast<EShaderFrequencyMask>(0);

		const int32 UniformIndex = UniformExpressionSet.FindOrAddTextureCollectionParameter(Info);
		ModuleData.UniformSources.SetUniformIndex(Uniform, UniformIndex);
		UniformExpressionSet.AddTextureCollectionShaderFrequencyMask(UniformIndex, GetShaderFrequencyMask(Uniform));
	}

	void RegisterUniforms(const MIR::FModuleAnalysisResult& Analysis)
	{
		// The order of registration is the order of the parameters.
		for (const MIR::FValue* Uniform : Analysis.Uniforms)
		{
			switch (Uniform->Kind)
			{
				case MIR::VK_PrimitiveUniform: RegisterPrimitiveUniform(static_cast<const MIR::FPrimitiveUniform*>(Uniform)); break;
				case MIR::VK_TextureUniform: RegisterTexture(static_cast<const MIR::FTextureUniform*>(Uniform), GetShaderFrequencyMask(Uniform)); break;
				case MIR::VK_TextureCollectionUniform: RegisterTextureCollection(static_cast<const MIR::FTextureCollectionUniform*>(Uniform)); break;
				default: UE_MIR_UNREACHABLE();
			}
		}

		UniformExpressionSet.AllocateFromUniformBuffer(Analysis.NumPreshaderFloat4s);
		UniformExpressionSet.SetUniformBufferHalfHead(Analysis.NumPreshaderHalfHeadFloat4s);
		UniformExpressionSet.SetUniformBufferHalfTail(Analysis.NumPreshaderHalfTailFloat4s);

		// The texture operations precede the bytecode, which reads the uniforms they fill.
		UE::Shader::FPreshaderData& Preshader = UniformExpressionSet.GetPreshaderData();
		if (!Analysis.Preshader.Data.IsEmpty())
		{
			check(Analysis.Preshader.bPreshader2 && Analysis.Preshader.Names.IsEmpty());
			Preshader.bPreshader2 = true;
			Preshader.Data.Append(Analysis.Preshader.Data);
		}
		Preshader.Preshader2TemporarySize = Analysis.Preshader.Preshader2TemporarySize;
	}
};

} // namespace

void RegisterMaterialUniforms(MIR::FModule& Module, const MIR::FModuleAnalysisResult& Analysis, FMaterialFrontend& Frontend)
{
	FMaterialUniformRegistrar Registrar(Module, Frontend);
	Registrar.RegisterUniforms(Analysis);
}

#endif // WITH_EDITOR
