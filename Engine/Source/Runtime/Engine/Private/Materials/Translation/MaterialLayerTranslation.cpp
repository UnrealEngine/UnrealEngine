// Copyright Epic Games, Inc. All Rights Reserved.

// The translation of a layer root to MIR on its own, with no material in the path. It reuses the build and analysis
// steps of the material translation (MaterialTranslator_MIR.h) with its own root emission and result.

#include "Materials/Translation/MaterialLayerTranslation.h"

#if WITH_EDITOR

#include "DataDrivenShaderPlatformInfo.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialToMIRVirtualTexture.h"
#include "Materials/Translation/MaterialTranslator_MIR.h"
#include "Materials/Translation/MaterialUniforms.h"
#include "Materials/Translation/Utility.h"
#include "MIR/MIRTypes.h"
#include "MIR/MIRValues.h"
#include "Misc/ScopeExit.h"

namespace UE::MaterialTranslatorMIR
{

// Returns the settings the module of a layer root is generated with: the translation target of InParams, and the
// settings of the default surface material for what expressions read from the material being translated. A layer is
// translated the same way whatever material it ends up in, so no material of the caller takes part.
static FMaterialModuleParams MakeLayerModuleParams(FTranslateMaterialLayerParams const& InParams)
{
	UMaterial* const SettingsMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	const bool bCompatibilityMode = SettingsMaterial->GetTranslatorProfile() == EMaterialTranslatorProfile::Compatibility;

	return {
		.MaterialInterface = SettingsMaterial,
		.ShaderPlatform = InParams.ShaderPlatform,
		.TargetPlatform = InParams.TargetPlatform,
		.FeatureLevel = GetMaxSupportedFeatureLevel(InParams.ShaderPlatform),
		.QualityLevel = InParams.QualityLevel,
		.BlendMode = SettingsMaterial->GetBlendMode(),
		.MaterialDomain = SettingsMaterial->MaterialDomain,
		.ShadingModels = SettingsMaterial->GetShadingModels(),
		.bIsShadingModelFromMaterialExpression = SettingsMaterial->IsShadingModelFromMaterialExpression(),
		.bCompatibilityMode = bCompatibilityMode,
		.bBreakLoopsPerOutput = bCompatibilityMode,
	};
}

// Builds the IR graph implementing a layer: crawls the expression graph of the layer root from its output, calling
// Build() on each expression, then outputs each attribute of the MaterialAttributes value it produces from the pixel and
// the compute stage. Unlike a material, a layer has no property pins, no Substrate tree and no custom outputs, and
// nothing the host material would add to its outputs. Returns whether the module is still valid.
static bool BuildLayerModule(FTranslation& T, UMaterialFunctionInterface& InLayerRoot, FExpressionInput& OutLayerRootInput)
{
	T.Emitter.Frontend = &T.Frontend;
	T.Emitter.Initialize(T.Params, T.SubstrateTranslatorData, T.BuildUserData);

	FMemMark MemMark { FMemStack::Get() };
	T.Graph.Emplace(T.Emitter, T.Frontend, T.SubstrateTranslatorData, T.Params.bBreakLoopsPerOutput, &InLayerRoot);
	T.Emitter.SetGraph(&T.Graph.GetValue());
	ON_SCOPE_EXIT
	{
		T.Emitter.SetCurrentSource(nullptr);
		T.Emitter.SetGraph(nullptr);
		T.SubstrateTranslatorData.ClearMIREmitter();
	};

	InitializeBuild(T);
	T.SubstrateTranslatorData.Initialize(T.Params.MaterialInterface, T.ModuleData.CompilationOutput, nullptr, &T.Emitter, T.Module);

	TArray<FFunctionExpressionInput> FunctionInputs;
	TArray<FFunctionExpressionOutput> FunctionOutputs;
	InLayerRoot.GetInputsAndOutputs(FunctionInputs, FunctionOutputs);
	if (FunctionOutputs.Num() != 1)
	{
		T.Module->AddError(nullptr, FString::Printf(TEXT("Layer root '%s' must have exactly one output (it has %d)."), *InLayerRoot.GetName(), FunctionOutputs.Num()));
		return false;
	}

	// A function output expression has a single bypass output.
	OutLayerRootInput.Connect(0, FunctionOutputs[0].ExpressionOutput.Get());

	// Like the material outputs, the root output is requested again after each drain of the build stack, as subgraphs
	// declared meanwhile change how it resolves.
	T.Graph->ResetToRootScope();
	TOptional<MIR::FValue*> RootValue = T.Graph->RequestInputValue(&OutLayerRootInput);
	do
	{
		BuildExpressionStack(T);
		T.Graph->ResetToRootScope();
		RootValue = T.Graph->RequestInputValue(&OutLayerRootInput);
	}
	while (T.Module->IsValid() && !T.Graph->ExpressionStack.IsEmpty());

	if (!T.Module->IsValid())
	{
		return false;
	}

	// The Material Cache tag and field stacks, and the outputs its write nodes defer, belong to the material being
	// rendered, a palette has no way to merge them across layers yet.
	if (MaterialToMIR::VirtualTexture::UsesMaterialCache(*T.Module))
	{
		T.Module->AddError(nullptr, FString::Printf(TEXT("Layer root '%s' uses the Material Cache, which layers do not support."), *InLayerRoot.GetName()));
		return false;
	}

	MIR::FValue* const MaterialAttributesValue = RootValue.Get(nullptr);
	if (!MaterialAttributesValue)
	{
		T.Module->AddError(nullptr, FString::Printf(TEXT("Layer root '%s' has no value connected to its output."), *InLayerRoot.GetName()));
		return false;
	}

	// A poison value carries its own deferred error, which reports when the root outputs are analyzed.
	if (!MaterialAttributesValue->Type.IsPoison() && !T.Emitter.IsMaterialAttributes(MaterialAttributesValue->Type))
	{
		T.Module->AddError(nullptr, FString::Printf(TEXT("The output of layer root '%s' is not a MaterialAttributes value (it is a '%s' instead)."), *InLayerRoot.GetName(), *MaterialAttributesValue->Type.GetSpelling()));
		return false;
	}

	for (const EMaterialProperty Property : MaterialAttributesAggregate::GetMaterialProperties())
	{
		// The front material is built from the Substrate tree of a material, which a layer does not have. The customized
		// UVs belong to the base material: a layer reads texture coordinates, it does not define them, and their default
		// value would make every layer read every texture coordinate.
		if (Property == MP_FrontMaterial || IsMaterialPropertyCustomizedUV(Property))
		{
			continue;
		}

		const MIR::FValueRef AttributeValue = T.Emitter.Subscript(MaterialAttributesValue, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
		const FString Name = MaterialAttributesAggregate::GetAttribute(Property)->Name.ToString();
		for (const MIR::EStage Stage : { MIR::Stage_Pixel, MIR::Stage_Compute })
		{
			const MIR::FValueRef StageValue = AttributeValue.IsValid() ? AttributeValue.To(AttributeValue->GetStageValue(Stage)) : AttributeValue;
			RequestMaterialPropertyPrecision(StageValue, Property);
			T.Emitter.RootOutput(T.ModuleData.EntryPoints.GetStageEntryPoint(Stage), Name, StageValue);
		}
	}

	return T.Module->IsValid();
}

// Analyzes the IR graph built for the layer with the MIR module analyzer, and collects what the analysis found into
// OutTranslation: the uniforms and the textures they refer to, which the layer owns, and the inputs the layer needs
// from its palette. Returns whether the module is still valid.
static bool AnalyzeLayerModule(FTranslation& T, FMaterialLayerTranslation& OutTranslation)
{
	FMemMark MemMark { FMemStack::Get() };

	// The layer owns its texture index space: the textures of its uniforms are appended as they resolve.
	T.ModuleData.OwnedReferencedTextures.Emplace();

	const MIR::FModuleAnalyzerSettings Settings = MakeModuleAnalyzerSettings(T);

	MIR::FModuleAnalysisResult Result;
	const bool bAnalyzed = MIR::AnalyzeModule(*T.Module, Settings, Result);

	// A layer has no vertex stage to write interpolators from.
	if (Result.bUsesVertexInterpolator)
	{
		T.Module->AddError(nullptr, TEXT("A layer cannot use vertex interpolators, it is only evaluated in the pixel and the compute stage."));
	}

	if (!bAnalyzed || !T.Module->IsValid())
	{
		return false;
	}

	RegisterMaterialUniforms(*T.Module, Result, T.Frontend);
	if (!T.Module->IsValid())
	{
		return false;
	}

	// Record virtual texture feedback counts from the analyzed graph.
	MaterialToMIR::VirtualTexture::PostAnalysis(*T.Module);

	FMaterialCompilationOutput& CompilationOutput = T.ModuleData.CompilationOutput;
	CompilationOutput.UniformExpressionSet.SetParameterCollections(T.ModuleData.ParameterCollections);

	OutTranslation.UniformLayout.UniformExpressionSet = CompilationOutput.UniformExpressionSet;
	OutTranslation.UniformLayout.ReferencedTextures = MoveTemp(T.ModuleData.OwnedReferencedTextures.GetValue());
	FMaterialLayerRequiredInputs& RequiredInputs = OutTranslation.RequiredInputs;
	RequiredInputs.TexCoordMask = T.ModuleData.InterpolatedTexCoordsMask;
	RequiredInputs.NumVirtualTextureFeedbackRequests = CompilationOutput.NumVirtualTextureFeedbackRequests;
	return true;
}

} // namespace UE::MaterialTranslatorMIR

bool TranslateMaterialLayer(FTranslateMaterialLayerParams const& InParams, FMaterialLayerTranslation& OutTranslation)
{
	using namespace UE::MaterialTranslatorMIR;

	check(IsInGameThread());
	check(InParams.LayerRoot);

	if (InParams.OutCompileErrors)
	{
		InParams.OutCompileErrors->Empty();
	}
	if (InParams.OutErrorExpressions)
	{
		InParams.OutErrorExpressions->Empty();
	}
	OutTranslation = {};

	// Built aside and moved into OutTranslation at the end, so that an owner reporting OutTranslation to the garbage
	// collector never sees it half built.
	FMaterialLayerTranslation Translation;

	MIR::FModule Module;
	FTranslation T{ MakeLayerModuleParams(InParams), Module };

	// Plays the part the property pins of a material play, the graph refers to it until the translation ends.
	FExpressionInput LayerRootInput;
	if (!BuildLayerModule(T, *InParams.LayerRoot, LayerRootInput))
	{
		ForwardModuleErrors(InParams.OutCompileErrors, InParams.OutErrorExpressions, Module);
		return false;
	}

	// Values emitted from here on are not part of the layer graph.
	T.Emitter.Frontend = nullptr;

	if (!AnalyzeLayerModule(T, Translation))
	{
		ForwardModuleErrors(InParams.OutCompileErrors, InParams.OutErrorExpressions, Module);
		return false;
	}

	OutTranslation = MoveTemp(Translation);
	return true;
}

#endif // WITH_EDITOR
