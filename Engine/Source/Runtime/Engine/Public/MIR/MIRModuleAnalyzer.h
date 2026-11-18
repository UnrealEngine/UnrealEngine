// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MIR/MIRCommon.h"

#if WITH_EDITOR

class FUniformExpressionSet;
class UMaterialInterface;
class UMaterialParameterCollection;

#define UE_API ENGINE_API

namespace MIR {

struct IFrontend;

// Settings of a module analysis.
struct FModuleAnalyzerSettings
{
	// The material interface providing the referenced textures and texture collections uniforms are registered with,
	// also handed to extern analysis.
	// MIR_TODO: material parameter dependency, removed once uniform registration is decoupled from the uniform expression set.
	UMaterialInterface* MaterialInterface{};

	// Receives the uniforms the analysis registers and, once instructions are linked, the uniform buffer layout.
	// MIR_TODO: material parameter dependency, removed once uniform registration is decoupled from the uniform expression set.
	FUniformExpressionSet* UniformExpressionSet{};

	// The shader platform the uniform buffer is laid out for.
	EShaderPlatform ShaderPlatform{};

	// Optional frontend the module was built for, see IFrontend.
	IFrontend* Frontend{};

	// Sidecar data produced while the graph was built, handed to extern analysis.
	FUserData* BuildUserData{};

	// Whether leaf parameter values default to half precision unless overridden by explicit user markup.
	bool bDefaultParametersHalf = false;

	// Layout of the vertex interpolators: number of scalar slots in a page and maximum number of pages (32 at most).
	int32 NumVertexInterpolatorSlotsPerPage = 0;
	int32 MaxNumVertexInterpolatorPages = 0;

	// The maximum number of loop iterations an entry point can run, an iteration of a nested loop counting once per
	// iteration of the loops around it.
	int32 MaxLoopIterations = 256;
};

// Information the analysis produces besides what it records in the module itself.
struct FModuleAnalysisResult
{
	// Number of math components that run at half and full precision.
	int32 NumHalfPrecisionMathComponents = 0;
	int32 NumFullPrecisionMathComponents = 0;

	// Estimated number of texture samples in each stage.
	int32 EstimatedTextureSamples[NumStages] = {};

	// Whether any vertex interpolator is used, and the number of interpolator scalars allocated.
	bool bUsesVertexInterpolator = false;
	int32 NumUsedVertexInterpolatorScalars = 0;

	// The parameter collections the analyzed values read, indexed by FMaterialParameterCollection::Analysis_CollectionIndex.
	TArray<UMaterialParameterCollection*> ParameterCollections;

	// Size of the preshader buffer part read by the vertex stage, in float4s, and number of preshader outputs.
	int32 NumVSPreshaderFloat4s = 0;
	int32 NumPreshaderOutputs = 0;
};

// Analyzes the IR graph a frontend built into a module, completing it with what backends need to lower it.
//
// Every live value analyzes itself, crawling the graph backwards from the outputs of each entry point. Entry points
// are analyzed in reverse stage order, so that the vertex interpolators later stages read are enabled before the
// vertex stage is analyzed. Precision is then resolved over all live values, the analyzed instructions of each entry
// point are ordered into blocks a backend can lower, and the preshader buffer is laid out.
//
// Returns whether the module is still valid.
UE_API bool AnalyzeModule(FModule& Module, const FModuleAnalyzerSettings& Settings, FModuleAnalysisResult& OutResult);

} // namespace MIR

#undef UE_API

#endif // WITH_EDITOR
