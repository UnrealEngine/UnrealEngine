// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MIR/MIRCommon.h"
#include "Shader/Preshader.h"

#if WITH_EDITOR

#define UE_API ENGINE_API

namespace MIR {

struct IFrontend;

// Settings of a module analysis.
struct FModuleAnalyzerSettings
{
	// The shader platform the uniform buffer is laid out for.
	EShaderPlatform ShaderPlatform{};

	// Optional frontend the module was built for, see IFrontend.
	IFrontend* Frontend{};

	// Sidecar data produced while the graph was built, handed to extern analysis.
	FUserData* BuildUserData{};

	// Whether primitive uniforms default to half precision unless overridden by explicit precision markup.
	bool bDefaultUniformsHalf = false;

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

	// The live primitive, texture and texture collection uniforms, in analysis order. Texture uniforms of user-defined
	// types are excluded.
	TArray<FValue*> Uniforms;

	// Size of the preshader buffer in float4s, and number of half precision float4s at its head and tail.
	int32 NumPreshaderFloat4s = 0;
	int32 NumPreshaderHalfHeadFloat4s = 0;
	int32 NumPreshaderHalfTailFloat4s = 0;

	// Size of the preshader buffer part read by the vertex stage, in float4s, and number of preshader outputs.
	int32 NumVSPreshaderFloat4s = 0;
	int32 NumPreshaderOutputs = 0;

	// Bytecode computing the preshader outputs from the primitive uniforms.
	UE::Shader::FPreshaderData Preshader;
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
