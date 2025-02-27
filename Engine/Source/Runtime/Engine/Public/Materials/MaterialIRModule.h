// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MaterialIR.h"
#include "MaterialShared.h"

#if WITH_EDITOR

// This class represents the intermediate representation (IR) of a material build.
// The `IRModule` includes an IR value graph, produced through expression analysis,
// as well as metadata on resource usage and reflection. The IR graph serves as an
// abstract representation of the material and must be translated into a target backend
// such as HLSL or specific Preshader opcodes for execution.
//
// This class is designed to be backend-agnostic, meaning it does not contain any
// HLSL code nor does it configure a `MaterialCompilationOutput` instance. The data
// stored within this class should be sufficient to enable translation to any supported
// backend without requiring additional processing or validation.
class FMaterialIRModule
{
public:
	struct FError
	{
		UMaterialExpression* Expression;
		FString Message;
	};
	
	struct FStatistics
	{
		TBitArray<> ExternalInputUsedMask[SF_NumFrequencies];
		int NumVertexTexCoords;
		int NumPixelTexCoords;
	};

public:
	FMaterialIRModule();
	~FMaterialIRModule();
	void Empty();
	EShaderPlatform GetShaderPlatform() const { return ShaderPlatform; }
	const FMaterialCompilationOutput& GetCompilationOutput() const { return CompilationOutput; }
	TArrayView<const MIR::FSetMaterialOutput* const> GetOutputs(MIR::EStage Stage) const { return Outputs[Stage]; }
	const MIR::FBlock& GetRootBlock(MIR::EStage Stage) const { return *RootBlock[Stage]; }
	TArrayView<const FError> GetErrors() const { return Errors; }
	const FStatistics& GetStatistics() const { return Statistics; }
	FStatistics& GetStatistics() { return Statistics; }
	const FMaterialParameterInfo& GetParameterInfo(uint32 ParameterId) const { return ParameterIdToData[ParameterId].Key; }
	const FMaterialParameterMetadata& GetParameterMetadata(uint32 ParameterId) const { return ParameterIdToData[ParameterId].Value; }

private:
	EShaderPlatform ShaderPlatform;
	FMaterialCompilationOutput CompilationOutput;
	FMemStackBase Allocator{};
	TArray<MIR::FValue*> Values;
	TArray<MIR::FSetMaterialOutput*> Outputs[MIR::NumStages];
	TArray<FError> Errors;
	TArray<FString> Strings;
	MIR::FBlock* RootBlock[MIR::NumStages];
	FStatistics Statistics;
	TMap<FMaterialParameterInfo, uint32> ParameterInfoToId;
	TArray<TPair<FMaterialParameterInfo, FMaterialParameterMetadata>> ParameterIdToData;

	friend MIR::FEmitter;
	friend FMaterialIRModuleBuilder;
	friend FMaterialIRModuleBuilderImpl;
};

#endif // #if WITH_EDITOR
