// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/EngineTypes.h"
#include "MaterialQualityLevel.h"
#include "RHIFeatureLevel.h"
#include "SceneTypes.h"
#include "Materials/MIR/MIRCommon.h"
#include "Materials/MIR/MIRUserData.h"
#include "Materials/MaterialTranslatorProfile.h"
#include "Misc/MemStack.h"
#include "Templates/Function.h"

#if WITH_EDITOR

enum ESubstrateMaterialExport : uint8;
enum ESubstrateMaterialExportContext : uint8;

// Generating a module happens in two independent halves, in this order:
//
//   BuildModuleGraph() turns the material expression graph into the module's IR graph, and stops there.
//   AnalyzeModule()    analyzes that IR graph and completes the module with everything derived from it.
//
// Neither half knows about the other. Whatever the analysis needs from the build is state the caller
// owns and passes to both: see FBuildModuleParams::MetadataBuilder, SubstrateTranslatorData and UserData.

namespace MIR {

// Effective settings of the FMaterial being translated. They can differ from the UMaterial's, through material instance
// overrides and derived translations such as material baking.
struct FMaterialSettings
{
	EBlendMode BlendMode = EBlendMode::BLEND_MAX;

	// Material baking renders any material as a surface.
	EMaterialDomain MaterialDomain{};

	// Shading models and whether they come from the material expression graph. Lightmass exports render unlit, and
	// material bakes default lit, unless Substrate is enabled.
	FMaterialShadingModelField ShadingModels;
	bool bIsShadingModelFromMaterialExpression = false;

	// Whether a material bake converts the world space normals and tangents it outputs to tangent space.
	bool bBakeNormalsToTangentSpace = false;
};

// Inputs to a single BuildModuleGraph() run.
struct FBuildModuleParams
{
	// Emitter used to build the module. Owned by the caller, which initializes it on the module beforehand (see
	// FEmitter::FEmitter) and can use it to make declarations the build relies on, such as aggregates.
	FEmitter* Emitter{};

	// Material interface providing the source expressions and parameter values.
	UMaterialInterface* MaterialInterface{};

	// Shader platform used to resolve platform-dependent material behavior.
	EShaderPlatform ShaderPlatform = EShaderPlatform::SP_NumPlatforms;

	// Target platform associated with this translation, if available.
	const ITargetPlatform* TargetPlatform{};

	// Feature level used to select supported features and expression branches.
	ERHIFeatureLevel::Type FeatureLevel = ERHIFeatureLevel::Num;

	// Quality level used to select material quality branches.
	EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;

	// Effective settings of the material being translated.
	FMaterialSettings MaterialSettings;

	// Static parameter overrides used to specialize the material graph.
	const FStaticParameterSet* StaticParameters{};

	// Shader map id the module is translated for, if any. Its static switches decide which forced-dynamic switches
	// build as dynamic branches, so the module always matches the id it is cached under.
	const FMaterialShaderMapId* ShaderMapId{};

	// Optional destination for editor-facing material insights.
	FMaterialInsights* TargetInsights{};

	// Optional expression whose output is built as a material graph preview.
	UMaterialExpression* PreviewExpression{};

	// Output pin to preview when PreviewExpression is set.
	int32 PreviewOutputIndex = 0;

	// Writes the preview value raw, without gamma encoding and clamp.
	bool bPreviewLinear = false;

	// Compatibility or strict semantics followed by expression translation.
	EMaterialTranslatorProfile Profile = EMaterialTranslatorProfile::Compatibility;

	// Whether the FMaterial being translated is a preview material.
	bool bIsPreviewMaterial = false;

	// Whether the material uses MFPM_Half_WithShaderParameters.
	bool bDefaultParametersHalf = false;

	// Type-checks all quality branches instead of only the selected quality level.
	bool bValidationMode = false;

	// When an expression loop is found, rebuild the on-demand expressions with several outputs on it once per requested
	// output instead of reporting it, and restart. An expression built for a single output can then request only the
	// variant of its inputs that output needs (see FEmitter::GetRequestedOutput and FEmitter::GetVariant), which lets
	// graphs whose loop only exists at the granularity of whole values build.
	bool bBreakLoopsPerOutput = false;

	// Custom output expressions to build into the module.
	TArray<UMaterialExpressionCustomOutput*> CustomOutputExpressions;

	// Optional caller hook invoked at root scope before material property outputs are emitted.
	// TODO: remove once material property outputs are emitted by a root material expression.
	TFunction<void(FEmitter& Emitter)> Temporary_PostBuildCallback;

	// Records editor-facing metadata as the graph is built. Owned by the caller and handed to
	// AnalyzeModule() afterwards, which reads back what was recorded here.
	FMetadataBuilder* MetadataBuilder{};

	// Substrate material system translator state. Owned by the caller and handed to AnalyzeModule() afterwards.
	Substrate::FSubstrateTranslatorData* SubstrateTranslatorData{};

	// Cross-phase sidecar data written by expression Build() implementations. Its allocator also owns
	// subgraph contexts referenced by deferred errors and metadata, so both must remain alive through
	// AnalyzeModule(). Owned by the caller and handed to AnalyzeModule() afterwards.
	FUserData* UserData{};
};

// Inputs to a single AnalyzeModule() run.
struct FAnalyzeModuleParams
{
	// The material being analyzed.
	UMaterialInterface* MaterialInterface{};

	// Same as FBuildModuleParams::MaterialSettings.
	FMaterialSettings MaterialSettings;

	// Owns the value-to-source-expression map used by analyze-time error reporting.
	FMetadataBuilder* MetadataBuilder{};

	// Substrate material system translator data, populated while the graph was built.
	Substrate::FSubstrateTranslatorData* SubstrateTranslatorData{};

	// Sidecar data produced while the graph was built (same container as FEmitter::UserData()).
	FUserData* BuildUserData{};

	// Optional. Specifies the target MaterialInsights to populate, if provided.
	FMaterialInsights* TargetInsights{};

	// True when the material's EMaterialFloatPrecisionMode is MFPM_Half_WithShaderParameters, which makes leaf
	// parameter values default to half precision unless overridden by explicit user markup.
	bool bDefaultParametersHalf = false;

	// Substrate data the base pass exports for material baking and Lightmass, see ESubstrateMaterialExport. Node
	// previews override it with SME_MaterialPreview.
	ESubstrateMaterialExport SubstrateMaterialExportType{};
	ESubstrateMaterialExportContext SubstrateMaterialExportContext{};
	uint8 SubstrateMaterialExportLegacyBlendMode = 0;

	// Mirrors FMaterial::AllowPixelDepthOffset. Combined with the platform gate to decide whether the
	// module reports using pixel depth offset.
	bool bAllowPixelDepthOffset = true;

	// True when translating a material editor graph node preview. Selects the Substrate material-preview
	// export, which makes the base pass output the emissive channel the preview value flows through.
	bool bIsMaterialGraphNodePreview = false;

	// Required. Number of scalar slots available on each vertex interpolator page.
	int32 NumVertexInterpolatorSlotsPerPage{};

	// Required. Maximum number of vertex interpolator pages available to the backend.
	int32 MaxNumVertexInterpolatorPages{};

	// The maximum number of loop iterations an entry point can run, an iteration of a nested loop counting once per
	// iteration of the loops around it.
	int32 MaxLoopIterations = 256;
};

// Builds the IR graph implementing the material into the module Params.Emitter was initialized on. On return the graph
// is complete but unanalyzed; pass the module to AnalyzeModule() to finish generating it. Returns whether the module
// is still valid, that is, whether no errors were raised.
//
// @massimo.tristano Decompose this function and expose each individual stage
// so that we can move more some material specific logic still living in the
// builder outside of MIR to the frontend (the translator driver, currently FMaterial::Translate_New).
bool BuildModuleGraph(const FBuildModuleParams& Params);

// Analyzes the IR graph previously built into Module, crawling it backwards from the output instructions
// of each entry point so that every live value can analyze itself, then completing the module with what
// the analysis feeds: the compilation output, the environment defines and the per entry point ordered
// instruction lists a backend can lower. Returns whether the module is still valid.
bool AnalyzeModule(const FAnalyzeModuleParams& Params, FModule& Module);

} // namespace MIR

#endif
