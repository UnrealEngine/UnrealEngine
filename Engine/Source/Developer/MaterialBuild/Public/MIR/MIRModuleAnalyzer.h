// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "MIR/MIRCommon.h"
#include "Shader/Preshader.h"

#if WITH_EDITOR

#define UE_API MATERIALBUILD_API

namespace MIR {

struct IFrontend;

struct FModuleAnalysisParams
{
	// Required.
	FModule* Module{};

	// Receives the analysis errors and events. Required.
	IFrontend* Frontend{};

	// Sidecar data produced while the graph was built, handed to extern analysis.
	FUserData* BuildUserData{};

	// Layout of the vertex interpolators: number of scalar slots in a page and maximum number of pages (32 at most).
	int32 NumVertexInterpolatorSlotsPerPage = 0;
	int32 MaxNumVertexInterpolatorPages = 0;

	// The maximum number of loop iterations an entry point can run, an iteration of a nested loop counting once per
	// iteration of the loops around it.
	int32 MaxLoopIterations = 256;
};

// Information the analysis produces for a uniform table besides what it records in the table itself.
struct FUniformTableAnalysisResult
{
	// Number of values the preshader computes into the primitive uniform buffer.
	int32 NumPreshaderOutputs = 0;

	// Bytecode computing the preshader outputs from the primitive uniforms.
	UE::Shader::FPreshaderData Preshader;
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

	// One entry for each uniform table of the module, by table index.
	TArray<FUniformTableAnalysisResult> UniformTables;
};

// Analyzes the IR graph a frontend built into Params.Module, completing it with what backends need to lower it.
//
// Every live value analyzes itself, crawling the graph backwards from the outputs of each entry point. Entry points
// are analyzed in reverse stage order, so that the vertex interpolators later stages read are enabled before the
// vertex stage is analyzed. The body of a graph function is analyzed when the first call to it is, before the call, so
// a body nothing calls is not analyzed, see FModule::IsEntryPointAnalyzed(). A graph function can only be called from
// the stage its body is built for. Precision is then resolved over all live values, the analyzed instructions of each
// entry point are ordered into blocks a backend can lower, and the live uniforms of each uniform table are allocated in
// its buffer, which the module records in the table.
//
// Returns false if an error was reported.
UE_API bool AnalyzeModule(const FModuleAnalysisParams& Params, FModuleAnalysisResult& OutResult);

} // namespace MIR

#undef UE_API

#endif // WITH_EDITOR
