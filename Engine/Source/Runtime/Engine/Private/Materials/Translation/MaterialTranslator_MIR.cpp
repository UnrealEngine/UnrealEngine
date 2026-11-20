// Copyright Epic Games, Inc. All Rights Reserved.

// The MIR material translator. FTranslation holds all the data of the translation of a material to MIR, which the
// static functions below operate on, in the order the pipeline invokes them: the build of the module, crawling the
// material expression graph from the material outputs, then its analysis. TranslateMaterialToMIR at the end of the file
// drives the pipeline, and TranslateMaterialToHLSL_MIR lowers its module to HLSL, through the translation DDC.

#include "Materials/Translation/MaterialTranslator.h"

#if WITH_EDITOR

#include "Algo/Reverse.h"
#include "Algo/StableSort.h"
#include "Containers/ArrayView.h"
#include "Engine/SubsurfaceProfile.h"
#include "Engine/Texture.h"
#include "HAL/IConsoleManager.h"
#include "MaterialDomain.h"
#include "MaterialExpressionIO.h"
#include "Materials/Material.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionAbsorptionMediumMaterialOutput.h"
#include "Materials/MaterialExpressionCustomOutput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialInsights.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/MaterialSourceTemplate.h"
#include "Materials/MaterialToMIRVirtualTexture.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Materials/Translation/MaterialFrontend.h"
#include "Materials/Translation/MaterialGraph.h"
#include "Materials/Translation/MaterialMIRToHLSL.h"
#include "Materials/Translation/MaterialModuleData.h"
#include "Materials/Translation/MaterialTranslatorDDC.h"
#include "Materials/Translation/MaterialUniforms.h"
#include "Materials/Translation/SubstrateTranslation.h"
#include "MaterialShared.h"
#include "Math/Color.h"
#include "MIR/MIRDebug.h"
#include "MIR/MIRExtern.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRModuleAnalyzer.h"
#include "MIR/MIRTypes.h"
#include "MIR/MIRUserData.h"
#include "MIR/MIRValues.h"
#include "Misc/FileHelper.h"
#include "Misc/MemStack.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderUtils.h"
#include "ShaderCompiler.h"
#include "ShaderPlatformConfig.h"

namespace UE::MaterialTranslatorMIR
{

// Everything the translation of a material to MIR works on: the settings it is translated with, the module it generates,
// and the state the build of the module and its analysis share.
struct FTranslation
{
	FTranslation(FMaterialModuleParams&& InParams, MIR::FModule& InModule)
		: Params(MoveTemp(InParams))
		, Module(&InModule)
		, ModuleData(FMaterialModuleData::Get(InModule))
		, BuildUserData(SharedAllocator)
		, Frontend(InModule.GetAllocator(), Params.TargetInsights, ModuleData.UniformSources)
		, Emitter(InModule)
	{
	}

	UE_NONCOPYABLE(FTranslation);

	// The settings of the translation, see MakeMaterialModuleParams.
	const FMaterialModuleParams Params;

	// The module being generated, and its material data.
	MIR::FModule* Module;
	FMaterialModuleData& ModuleData;

	// State shared by the build and the analysis: the build populates it, the analysis reads it back.
	FMemStackBase SharedAllocator;
	MIR::FUserData BuildUserData;
	Substrate::FSubstrateTranslatorData SubstrateTranslatorData;

	// The frontend values and errors are attributed through, also recording editor-facing metadata. Its sources live in
	// the module, which the errors attributed to them outlive.
	FMaterialFrontend Frontend;

	// IR value emitter used by expression Build() methods.
	FMaterialEmitter Emitter;

	// The expression graph being built, which the emitter resolves inputs, outputs and subgraphs against. Created once the
	// emitter is initialized.
	TOptional<FMaterialGraph> Graph;

	// Default zero-valued material attributes aggregate.
	MIR::FValue* DefaultMaterialAggregate{};

	// Preview expression input for the material editor preview.
	FColorMaterialInput PreviewInput;

	// Substrate previews compile the selected tree, but display its preview color through emissive.
	bool bPreviewRootsSubstrateTree = false;

	// True when the material's EMaterialFloatPrecisionMode is MFPM_Half_WithShaderParameters, which makes leaf
	// parameter values default to half precision unless overridden by explicit user markup.
	bool bDefaultUniformsHalf = false;
};

// Returns the settings the module of Params.Material is generated with: the effective settings of the material and the
// translation target of Params.
static FMaterialModuleParams MakeMaterialModuleParams(const FTranslateMaterialParams& Params)
{
	FMaterial* const Material = Params.Material;
	UMaterialInterface* const MaterialInterface = Material->GetMaterialInterface();
	const bool bCompatibilityMode = MaterialInterface->GetTranslatorProfile() == EMaterialTranslatorProfile::Compatibility;

	FMaterialModuleParams ModuleParams = {
		.MaterialInterface = MaterialInterface,
		.ShaderPlatform = Material->GetShaderPlatform(),
		.TargetPlatform = Params.TargetPlatform,
		.FeatureLevel = Params.FeatureLevel,
		.QualityLevel = Params.QualityLevel,
		.BlendMode = Material->GetBlendMode(),
		.MaterialDomain = Material->GetMaterialDomain(),
		.ShadingModels = Material->GetShadingModels(),
		.bIsShadingModelFromMaterialExpression = Material->IsShadingModelFromMaterialExpression(),
		.bBakeNormalsToTangentSpace = Material->ShouldBakeNormalsToTangentSpace(),
		.bAllowPixelDepthOffset = Params.bAllowPixelDepthOffset,
		.StaticParameters = Params.StaticParameters,
		.ShaderMapId = Params.ShaderMapId,
		.PreviewExpression = Params.PreviewExpression,
		.PreviewOutputIndex = Params.PreviewOutputIndex,
		.bPreviewLinear = Params.bPreviewLinear,
		.bCompatibilityMode = bCompatibilityMode,
		.bBreakLoopsPerOutput = bCompatibilityMode,
		.bIsPreviewMaterial = Material->IsPreview(),
		.bValidationMode = Params.bValidationMode,
		.TargetInsights = Params.TargetInsights,
	};
	Material->GatherCustomOutputExpressions(ModuleParams.CustomOutputExpressions);
	return ModuleParams;
}

// Sets up the module, the emitter and the builder auxiliary data, everything the expression graph traversal needs.
static void InitializeBuild(FTranslation& T)
{
	// The emitter starts in the root scope for values emitted at the material level.
	T.Graph->ResetToRootScope();

	// Create an IR value to hold the material attributes aggregate default
	T.DefaultMaterialAggregate = T.Emitter.DefaultMaterialAttributes();

	// Set the preview input expression pin
	if (T.Params.PreviewExpression)
	{
		T.PreviewInput.Connect(T.Params.PreviewOutputIndex, T.Params.PreviewExpression);
	}
}

// Initializes the Substrate translator data and processes the Substrate tree topology of the material.
static void InitializeSubstrate(FTranslation& T)
{

	// Setup Substrate translator data to process the Substrate tree and simplification.
	// SUBSTRATE_TODO: forward the FSubstrateCompilationConfig of the compilation step to make the Substrate tab simplification preview work.
	T.SubstrateTranslatorData.Initialize(T.Params.MaterialInterface, T.ModuleData.CompilationOutput, nullptr, &T.Emitter, T.Module);

	// A material getting its shading models from its expressions uses all the declared ones, unfiltered: the material
	// rebuilds its ShadingModels field from the shading models of its graphs.
	// SUBSTRATE_TODO It would be better to use FMaterialModuleData::ShadingModelsFromCompilation gathered from the graph using static evaluation/switches but it is evaluated later.
	FMaterialShadingModelField MaterialShadingModels = !T.Params.PreviewExpression && T.Params.bIsShadingModelFromMaterialExpression
		? T.Params.ShadingModels
		: T.Params.GetPlatformShadingModels();

	bool bDoClearFunctionStack = false;
	T.SubstrateTranslatorData.ProcessSubstrateTreeAndTopology(MaterialShadingModels, T.Params.PreviewExpression, bDoClearFunctionStack, T.Params.PreviewOutputIndex);

	T.bPreviewRootsSubstrateTree = T.PreviewInput.IsConnected() && T.SubstrateTranslatorData.FrontMaterialExpr == T.PreviewInput.Expression;
}

// Maps a material property to its source expression input, honoring preview expression overrides.
static bool GetExpressionInputDescription(FTranslation& T, EMaterialProperty Property, FMaterialInputDescription& Input)
{
	if (Property == MP_EmissiveColor && T.PreviewInput.IsConnected())
	{
		Input.Type = UE::Shader::EValueType::Float3;
		Input.Input = &T.PreviewInput;
		return true;
	}
	else if (Property == MP_FrontMaterial && T.bPreviewRootsSubstrateTree)
	{
		// The previewed SubstrateData-typed node is the root of the Substrate tree.
		Input.Type = UE::Shader::EValueType::Struct;
		Input.Input = &T.PreviewInput;
		Input.bUseConstant = false;
		return true;
	}
	else
	{
		bool bResult = T.Params.MaterialInterface->GetMaterial()->GetExpressionInputDescription(Property, Input);
		/**
		* MP_SubsurfaceColor is currently hacked in the old translator to float4, 
		* but we rely on default types (i.e.float3) for default values in the material editor output.
		* 
		* This hack resolves the default value to use float4 rather than float3 until we can 
		* implement a permanent float4 alternative method in the new translator 
		* (i.e. work towards deprecating the MP_SubsurfaceColor hacks scattered throughout UE).
		*/
		if (Property == MP_SubsurfaceColor)
		{
			Input.Type = UE::Shader::EValueType::Float4;
			Input.ConstantValue = UE::Shader::FValue(Input.ConstantValue.AsLinearColor());
		}

		return bResult;
	}
}

// Adds per shader platform details to IsPropertyActive() which is platform agnostic.
static bool IsPropertyActiveForPlatform(FTranslation& T, const EMaterialProperty Property)
{
	if (Property == MP_Displacement && !DoesPlatformSupportNanite(T.Params.ShaderPlatform))
	{
		return false;
	}
	return T.Emitter.GetMaterialInterface()->IsPropertyActive(Property);
}

// Returns whether given property is a customized UV.
static bool IsMaterialPropertyCustomizedUV(EMaterialProperty Property)
{
	return Property >= MP_CustomizedUVs0 && Property <= MP_LastCustomizedUVs;
}

// This function returns whether a given property is active in the translating material.
// Some properties may be deactivated in the material, such as CustomizedUVx properties, or properties that are inactive for the material's blend mode.
static bool PropertyIsActiveInMaterial(FTranslation& T, const EMaterialProperty Property)
{
	// The node preview flows through the emissive channel and the rest of the material.
	if (T.PreviewInput.IsConnected())
	{
		return Property == MP_EmissiveColor;
	}
	if (!IsPropertyActiveForPlatform(T, Property))
	{
		return false;
	}
	if (IsMaterialPropertyCustomizedUV(Property) && Property >= MP_CustomizedUVs0 + T.Emitter.GetBaseMaterial()->NumCustomizedUVs)
	{
		return false;
	}
	return true;
}

// Seeds the expression stack with the expressions linked to final material outputs.
static void PushRootExpressionDependencies(FTranslation& T)
{
	// If we are processing from the Material Attributes output node, push that dependency here.
	if (T.Params.MaterialInterface->GetMaterial()->bUseMaterialAttributes)
	{
		FMaterialInputDescription Input;
		GetExpressionInputDescription(T, MP_MaterialAttributes, Input);
		T.Graph->RequestInputValue(Input.Input);

		// The node preview input is separate from the material attributes aggregate, so seed it explicitly.
		if (T.PreviewInput.IsConnected())
		{
			T.Graph->RequestInputValue(&T.PreviewInput);
		}
	}
	else
	{
		// Otherwise iterate over each individual material attribute pin and push its connected expression as a dependency.
		for (EMaterialProperty Property : MaterialAttributesAggregate::GetMaterialProperties())
		{
			// Ignore deactivated properties.
			if (!PropertyIsActiveInMaterial(T, Property))
			{
				continue;
			}

			// Read the material input associated to this property
			FMaterialInputDescription Input;
			GetExpressionInputDescription(T, Property, Input);

			// Push the connected expression to this material attribute input as a dependency, if any.
			T.Graph->RequestInputValue(Input.Input);
		}
	}

	// Push the custom output expressions to the dependency queue too.
	// Note: unfortunately the vertex interpolator expression derives from custom output (even if it isn't a custom output)
	// 	     as an artifact of the old translator. We're only interested in actual custom outputs, as vertex interpolators are
	//       handled differently. When the old translator is removed, make UMaterialExpressionVertexInterpolator a simple UMaterialExpression.
	for (UMaterialExpressionCustomOutput* Expression : T.Params.CustomOutputExpressions)
	{
		if (!Cast<UMaterialExpressionVertexInterpolator>(Expression))
		{
			T.Graph->QueueExpression(Expression);
		}
	}
}

// Builds the expression on top of the build stack, or defers it if its dependencies are not built yet.
static void BuildTopExpression(FTranslation& T)
{
	if (UMaterialExpression* Expression = T.Graph->BeginTopExpression())
	{
		// Invoke the expression build function. This will perform semantic analysis, error reporting and
		// emit IR values for its outputs (which will flow into connected expressions inputs).
		Expression->Build(T.Emitter);
		T.Graph->EndTopExpression();
	}
}

// Builds the expressions on the build stack until it is empty.
static void BuildExpressionStack(FTranslation& T)
{
	while (!T.Graph->ExpressionStack.IsEmpty())
	{
		FMemMark MemMark{ FMemStack::Get() };
		BuildTopExpression(T);
	}
}

// Main step. It crawls the expression graph and calls the Build() function on each
// visited expression in order to emit the IR values that implement that expression
// semantics. At the end of this step the IR values graph has been built, but is still
// missing the root SetMaterialProperty instructions.
static bool BuildMaterialExpressionsToIRGraph(FTranslation& T)
{
	// Identify the material property output pins and push their value-producing
	// expressions onto the expression stack to start crawling from them.
	PushRootExpressionDependencies(T);

	do
	{
		BuildExpressionStack(T);

		// Re-seeds root dependencies after each drain because subgraph declarations may have registered
		// new subgraph contexts that change how root inputs resolve (two-pass resolution).
		T.Graph->ResetToRootScope();
		PushRootExpressionDependencies(T);
	}
	while (T.Module->IsValid() && !T.Graph->ExpressionStack.IsEmpty());

	return T.Module->IsValid();
}

// Names of the custom outputs the Substrate front material is evaluated through.
constexpr FStringView SubstrateFrontMaterialName = TEXTVIEW("SubstrateFrontMaterial");
constexpr FStringView SubstrateFrontMaterialFullySimplifiedName = TEXTVIEW("SubstrateFrontMaterialFullySimplified");

// Now that we have generated the IR for the front material output, we store it on a custom output used explicitly later in materials.
// We also generate the IR for the fully simplified version of the front material output by building the Substrate tree again at
// the root position of the SCC_FullySimplified context, which keys every Substrate node separately from its SCC_Default build.
// Then a material shader can decide to use the normal of fully simplified materials based on SUBSTRATE_USE_FULLYSIMPLIFIED_MATERIAL from this single translated shader file.
static bool BuildSubstrateFrontMaterialOutput(FTranslation& T)
{

	// Emissions in this step are synthesized by the translator; attribute them at root.
	T.Graph->ResetToRootScope();

	// Helper to retrieve the resolved FrontMaterial IR value via RequestInputValue, which can resolve through subgraph expressions.
	// Requested from the root scope, a SubstrateData producer resolves to the root operator of the given compilation context.
	//
	// Use the same two-pass treatment as the main build loop in BuildMaterialExpressionsToIRGraph, because subgraph
	// declarations can register subgraph contexts that change how the input resolves. Drain and re-request until it settles.
	auto GetFrontMaterialValue = [&T](Substrate::ESubstrateCompilationContext CompilationContext) -> MIR::FValue*
	{
		FMaterialInputDescription FrontMaterialInputDesc;
		GetExpressionInputDescription(T, MP_FrontMaterial, FrontMaterialInputDesc);

		T.SubstrateTranslatorData.CurrentSubstrateCompilationContext = CompilationContext;
		T.Graph->ResetToRootScope();
		TOptional<MIR::FValue*> ValueOpt = T.Graph->RequestInputValue(FrontMaterialInputDesc.Input);

		while (!ValueOpt.IsSet() && T.Module->IsValid() && !T.Graph->ExpressionStack.IsEmpty())
		{
			// Drain fully.  Exiting early on error can trigger the check(bExpressionRequestsInputsOnDemand) assert in
			// FMaterialEmitter::TryInput, producing a fatal crash instead of reporting encountered errors normally.
			BuildExpressionStack(T);

			T.SubstrateTranslatorData.CurrentSubstrateCompilationContext = CompilationContext;
			T.Graph->ResetToRootScope();
			ValueOpt = T.Graph->RequestInputValue(FrontMaterialInputDesc.Input);
		}

		return ValueOpt.IsSet() ? ValueOpt.GetValue() : nullptr;
	};

	if (T.SubstrateTranslatorData.FrontMaterialExpr)
	{
		MIR::FValueRef SubstrateFrontMaterial = MIR::FValueRef(GetFrontMaterialValue(Substrate::ESubstrateCompilationContext::SCC_Default));
		T.Emitter.SetCustomOutputs(SubstrateFrontMaterialName, { &SubstrateFrontMaterial, 1 }, EMaterialOutputFrequency::PerPixel);

		MIR::FValueRef SubstrateFullySimplified = MIR::FValueRef(GetFrontMaterialValue(Substrate::ESubstrateCompilationContext::SCC_FullySimplified));
		T.Emitter.SetCustomOutputs(SubstrateFrontMaterialFullySimplifiedName, { &SubstrateFullySimplified, 1 }, EMaterialOutputFrequency::PerPixel);

		T.SubstrateTranslatorData.CurrentSubstrateCompilationContext = Substrate::ESubstrateCompilationContext::SCC_Default;
		T.Graph->ResetToRootScope();
	}

	// SubstrateFrontMaterial must always be registered when Substrate is enabled.
	// Because GeneratePixelInputInitializerHLSLCode() unconditionally references it.
	// Fall back to a default slab when no FrontMaterial or hidden conversion provided one.
	// Numeric previews bypass hidden conversion and need the same fallback.
	if (T.SubstrateTranslatorData.bSubstrateEnabled
		&& !T.SubstrateTranslatorData.FrontMaterialExpr
		&& (!T.SubstrateTranslatorData.bMaterialUsesRootNodeToSubstrateHiddenConversion || T.PreviewInput.IsConnected()))
	{
		MIR::FValueRef DefaultSlab = T.Emitter.SubstrateDefaultSlab();
		T.Emitter.SetCustomOutputs(SubstrateFrontMaterialFullySimplifiedName, { &DefaultSlab, 1 }, EMaterialOutputFrequency::PerPixel);
		T.Emitter.SetCustomOutputs(SubstrateFrontMaterialName, { &DefaultSlab, 1 }, EMaterialOutputFrequency::PerPixel);
	}

	return T.Module->IsValid();
}

// Emits the deferred MaterialCache outputs at root scope.
static bool EmitMaterialCacheOutputs(FTranslation& T)
{
	// Emissions in this step are synthesized by the translator; attribute them at root.
	T.Graph->ResetToRootScope();
	MaterialToMIR::VirtualTexture::PostBuild(T.Emitter, *T.Module);
	return T.Module->IsValid();
}

// Material bakes and Lightmass exports render a single material property through the emissive output, which the
// baking renderer reads back, and neutralize the rest of the material. This mirrors what FExportMaterialProxy and
// FLightmassMaterialProxy do with the legacy translator. The shader map usage tells which property is baked.
static EMaterialShaderMapUsage::Type GetShaderMapUsage(FTranslation& T)
{
	return T.Params.ShaderMapId ? T.Params.ShaderMapId->Usage : EMaterialShaderMapUsage::Default;
}

// Returns the material property the bake renders, or MP_MAX when not baking.
static EMaterialProperty GetBakedProperty(FTranslation& T)
{
	switch (GetShaderMapUsage(T))
	{
		case EMaterialShaderMapUsage::LightmassExportEmissive:			return MP_EmissiveColor;
		case EMaterialShaderMapUsage::LightmassExportDiffuse:			return MP_BaseColor;
		case EMaterialShaderMapUsage::LightmassExportOpacity:			return MP_Opacity;
		case EMaterialShaderMapUsage::LightmassExportNormal:			return MP_Normal;
		case EMaterialShaderMapUsage::MaterialExportBaseColor:			return MP_BaseColor;
		case EMaterialShaderMapUsage::MaterialExportSpecular:			return MP_Specular;
		case EMaterialShaderMapUsage::MaterialExportNormal:				return MP_Normal;
		case EMaterialShaderMapUsage::MaterialExportTangent:			return MP_Tangent;
		case EMaterialShaderMapUsage::MaterialExportMetallic:			return MP_Metallic;
		case EMaterialShaderMapUsage::MaterialExportRoughness:			return MP_Roughness;
		case EMaterialShaderMapUsage::MaterialExportAnisotropy:			return MP_Anisotropy;
		case EMaterialShaderMapUsage::MaterialExportAO:					return MP_AmbientOcclusion;
		case EMaterialShaderMapUsage::MaterialExportEmissive:			return MP_EmissiveColor;
		case EMaterialShaderMapUsage::MaterialExportOpacity:			return MP_Opacity;
		case EMaterialShaderMapUsage::MaterialExportOpacityMask:		return MP_OpacityMask;
		case EMaterialShaderMapUsage::MaterialExportSubSurfaceColor:	return MP_SubsurfaceColor;
		case EMaterialShaderMapUsage::MaterialExportClearCoat:			return MP_CustomData0;
		case EMaterialShaderMapUsage::MaterialExportClearCoatRoughness:	return MP_CustomData1;
		case EMaterialShaderMapUsage::MaterialExportCustomOutput:		return MP_CustomOutput;
		case EMaterialShaderMapUsage::MaterialExportShadingModel:		return MP_ShadingModel;
		case EMaterialShaderMapUsage::MaterialExportRefraction:			return MP_Refraction;
		default:														return MP_MAX;
	}
}

// Returns the value of a property the bake reads, defaulted when not connected.
static MIR::FValueRef GetBakeSourcePropertyValue(FTranslation& T, EMaterialProperty Property, MIR::FValue* MaterialAttributesValue)
{
	FMaterialInputDescription InputDesc;
	GetExpressionInputDescription(T, Property, InputDesc);

	// Like legacy (UMaterialInterface::CompileProperty), a property inactive for the material reads as its default,
	// even when connected. For example, an opaque material bakes an opacity of 1 whatever its opacity pin holds.
	if (!IsPropertyActiveForPlatform(T, Property))
	{
		MIR::FValueRef Default = T.Emitter.Subscript(T.DefaultMaterialAggregate, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
		return Property == MP_ShadingModel ? Default : T.Emitter.Cast(Default, MIR::FType::FromShaderType(InputDesc.Type));
	}

	MIR::FValueRef Value = MaterialAttributesValue
		? T.Emitter.Subscript(MaterialAttributesValue, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property))
		: MIR::FValueRef(T.Graph->RequestInputValue(InputDesc.Input).Get(nullptr));

	// Same as the material outputs: the compatibility mode reads a MaterialAttributes value wired into a property pin as that property's attribute.
	if (!MaterialAttributesValue && T.Emitter.IsCompatibilityMode() && Value && T.Emitter.IsMaterialAttributes(Value->Type))
	{
		Value = T.Emitter.Subscript(Value, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
	}

	if (Property == MP_ShadingModel)
	{
		return Value ? Value : T.Emitter.ConstantInt(T.Params.ShadingModels.GetFirstShadingModel());
	}

	if (!Value)
	{
		// Same as the material outputs: a world space normal ignores the inline constant for its default, the vertex normal.
		Value = (Property != MP_Normal || T.Emitter.GetBaseMaterial()->bTangentSpaceNormal) && InputDesc.bUseConstant && UE::MaterialTranslatorUtils::IsValidPropertyForInlineConst(Property)
			? T.Emitter.ConstantFromShaderValue(InputDesc.ConstantValue)
			: T.Emitter.Subscript(T.DefaultMaterialAggregate, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
	}
	return T.Emitter.Cast(Value, MIR::FType::FromShaderType(InputDesc.Type));
}

// Remaps a normal or tangent from [-1, 1] to [0, 1], first converting it to tangent space if the bake asks for it.
static MIR::FValueRef EncodeBakedNormal(FTranslation& T, MIR::FValueRef Normal)
{
	if (T.Params.bBakeNormalsToTangentSpace && !T.Emitter.GetBaseMaterial()->bTangentSpaceNormal)
	{
		Normal = T.Emitter.MatrixMultiply(T.Emitter.TangentToWorld(), T.Emitter.CastToFloat(Normal, 3));
	}
	MIR::FValueRef Half = T.Emitter.ConstantFloat(0.5f);
	return T.Emitter.Add(T.Emitter.Multiply(Normal, Half), Half);
}

// Returns the value of the custom output a material bake renders, named by the shader map id.
static MIR::FValueRef GetBakedCustomOutputValue(FTranslation& T)
{
	const FMaterialCustomOutputAttributeDefinition* CustomAttribute = FMaterialAttributeDefinitionMap::GetCustomAttribute(T.Params.ShaderMapId->UsageCustomOutput);
	if (!CustomAttribute)
	{
		return T.Emitter.ConstantFloat(0.0f);
	}

	// All registered custom output attributes are read from the first input of their expression.
	MIR::FValueRef Value;
	for (UMaterialExpressionCustomOutput* Expression : T.Params.CustomOutputExpressions)
	{
		if (Expression->GetFunctionName() == CustomAttribute->FunctionName)
		{
			if (const FExpressionInput* Input = Expression->GetInput(0))
			{
				Value = T.Graph->RequestInputValue(Input).Get(nullptr);
			}
			break;
		}
	}

	const MIR::FType Type = T.Emitter.TypeFromMaterialValue(CustomAttribute->ValueType);
	if (!Value)
	{
		Value = T.Emitter.ConstantFloat4(FVector4f(CustomAttribute->DefaultValue));
	}
	Value = T.Emitter.Cast(Value, Type);

	if (T.Params.ShaderMapId->UsageCustomOutput == TEXT("ClearCoatBottomNormal"))
	{
		Value = T.Emitter.Cast(EncodeBakedNormal(T, Value), Type);
	}
	return Value;
}

// Builds the value the bake renders through the emissive output.
static MIR::FValueRef BuildBakedEmissive(FTranslation& T, MIR::FValue* MaterialAttributesValue)
{
	const EMaterialProperty BakedProperty = GetBakedProperty(T);
	MIR::FValueRef Zero = T.Emitter.ConstantZero(MIR::EScalarKind::Float);

	if (EMaterialShaderMapUsage::IsLightmassExport(GetShaderMapUsage(T)))
	{
		// Lightmass only reads diffuse, normal and opacity for blend modes it handles, see FLightmassMaterialProxy::WillFillData.
		const UMaterialInterface& MaterialInterface = *T.Params.MaterialInterface;
		const bool bIsOpaqueOrMasked = IsOpaqueBlendMode(MaterialInterface) || IsMaskedBlendMode(MaterialInterface);
		switch (BakedProperty)
		{
			case MP_EmissiveColor:
				return T.Emitter.Max(GetBakeSourcePropertyValue(T, MP_EmissiveColor, MaterialAttributesValue), Zero);

			case MP_BaseColor:
				return bIsOpaqueOrMasked ? T.Emitter.Saturate(GetBakeSourcePropertyValue(T, MP_BaseColor, MaterialAttributesValue)) : Zero;

			case MP_Normal:
				return bIsOpaqueOrMasked ? GetBakeSourcePropertyValue(T, MP_Normal, MaterialAttributesValue) : Zero;

			case MP_Opacity:
			{
				if (IsMaskedBlendMode(MaterialInterface))
				{
					return GetBakeSourcePropertyValue(T, MP_OpacityMask, MaterialAttributesValue);
				}
				if (IsTranslucentBlendMode(MaterialInterface) && T.Emitter.GetBaseMaterial()->GetCastShadowAsMasked())
				{
					return GetBakeSourcePropertyValue(T, MP_Opacity, MaterialAttributesValue);
				}

				const bool bIsModulate = IsModulateBlendMode(MaterialInterface);
				if (!bIsModulate && !IsTranslucentOnlyBlendMode(MaterialInterface) && !IsAdditiveBlendMode(MaterialInterface) && !IsAlphaCompositeBlendMode(MaterialInterface) && !IsAlphaHoldoutBlendMode(MaterialInterface))
				{
					return Zero;
				}

				// Transmission color, from the emissive of unlit materials and the diffuse of lit ones.
				MIR::FValueRef ColoredOpacity = MaterialInterface.GetShadingModels().IsUnlit()
					? GetBakeSourcePropertyValue(T, MP_EmissiveColor, MaterialAttributesValue)
					: T.Emitter.Saturate(GetBakeSourcePropertyValue(T, MP_BaseColor, MaterialAttributesValue));
				if (bIsModulate)
				{
					return ColoredOpacity;
				}
				MIR::FValueRef Opacity = T.Emitter.Saturate(GetBakeSourcePropertyValue(T, MP_Opacity, MaterialAttributesValue));
				return T.Emitter.Lerp(T.Emitter.ConstantFloat3({ 1.0f, 1.0f, 1.0f }), ColoredOpacity, Opacity);
			}

			default:
				UE_MIR_UNREACHABLE();
		}
	}

	switch (BakedProperty)
	{
		case MP_Normal:
		case MP_Tangent:
			return EncodeBakedNormal(T, GetBakeSourcePropertyValue(T, BakedProperty, MaterialAttributesValue));

		case MP_Refraction:
		{
			// Only the index of refraction has a range an 8 bit texture can hold, once remapped from [1, inf) to [1, 0].
			if (T.Emitter.GetBaseMaterial()->RefractionMethod != RM_IndexOfRefraction)
			{
				return Zero;
			}
			MIR::FValueRef One = T.Emitter.ConstantFloat(1.0f);
			return T.Emitter.Divide(One, T.Emitter.Max(One, GetBakeSourcePropertyValue(T, MP_Refraction, MaterialAttributesValue)));
		}

		case MP_ShadingModel:
			// Remapped from [0, MSM_NUM] to [0, 1].
			return T.Emitter.Divide(T.Emitter.CastToFloat(GetBakeSourcePropertyValue(T, MP_ShadingModel, MaterialAttributesValue), 1), T.Emitter.ConstantFloat(static_cast<float>(MSM_NUM)));

		case MP_CustomOutput:
			return GetBakedCustomOutputValue(T);

		default:
			return GetBakeSourcePropertyValue(T, BakedProperty, MaterialAttributesValue);
	}
}

// Returns the value a bake sets to the given material output, or null when the output is built as usual.
static MIR::FValue* BuildBakedPropertyValue(FTranslation& T, EMaterialProperty Property, const FMaterialInputDescription& InputDesc, MIR::FValue* MaterialAttributesValue)
{
	if (GetBakedProperty(T) == MP_MAX)
	{
		return nullptr;
	}

	switch (Property)
	{
		case MP_EmissiveColor:
			return T.Emitter.Cast(BuildBakedEmissive(T, MaterialAttributesValue), MIR::FType::MakeFloatVector(3));

		// Must stay zero, otherwise the texels rendered for the bake would be offset.
		case MP_WorldPositionOffset:
		case MP_Displacement:
		case MP_PixelDepthOffset:
			return T.Emitter.ConstantZero(MIR::FType::FromShaderType(InputDesc.Type));

		// Built as usual. With Substrate, the bake reads its property back from the front material through the
		// Substrate export type instead of the emissive output, see GetSubstrateMaterialExport.
		case MP_FrontMaterial:
		case MP_OpacityMask:
		case MP_ShadingModel:
		case MP_SurfaceThickness:
			return nullptr;

		default:
			// Default values keep the rest of the material from enabling features such as anisotropy.
			return IsMaterialPropertyCustomizedUV(Property)
				? nullptr
				: T.Emitter.Subscript(T.DefaultMaterialAggregate, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
	}
}

// Synthesizes a Substrate slab for non-Substrate materials by converting legacy root properties.
// MaterialAttributesValue is the built MP_MaterialAttributes aggregate when the material has
// bUseMaterialAttributes set, taking precedence over the root property pins in that case.
static MIR::FValue* BuildSubstrateFrontMaterialIRFromRootNodeHiddenConversion(FTranslation& T, MIR::FValue* MaterialAttributesValue)
{

	MIR::FValue* FrontMaterialPropertyValue = T.Emitter.SubstrateDefaultSlab();

	{
		UMaterialInterface* MaterialInterface = T.SubstrateTranslatorData.GetMaterialInterface();
		UMaterial* BaseMaterial = MaterialInterface ? MaterialInterface->GetMaterial() : nullptr;
		UMaterialEditorOnlyData* EditorOnlyData = BaseMaterial ? BaseMaterial->GetEditorOnlyData() : nullptr;
		const EMaterialDomain Domain = T.Params.MaterialDomain;

		// Queue connected root-node inputs and drive the build loop to completion before the BuildCommon calls below read them.
		// PushRootExpressionDependencies() treats a hidden converted material as Substrate (FrontMaterial is the only "active" property).
		// Breaking a loop (see TryBreakLoop) restarts the traversal and drops the queued inputs, so queue them again.
		auto BuildInputDependencies = [&T](TConstArrayView<FExpressionInput*> Inputs)
		{
			int32 NumPerOutputExpressions;
			do
			{
				NumPerOutputExpressions = T.Graph->PerOutputExpressions.Num();
				for (FExpressionInput* Input : Inputs)
				{
					if (Input && Input->GetTracedInput().Expression)
					{
						T.Graph->RequestInputValue(Input);
					}
				}

				// Drain fully.  Exiting early on error can trigger the check(bExpressionRequestsInputsOnDemand) assert in
				// FMaterialEmitter::TryInput, producing a fatal crash instead of reporting encountered errors normally.
				BuildExpressionStack(T);

				// Building leaves the emitter in the scope of the last-built expression, which can be part of a subgraph
				// context.  The BuildCommon calls below assume root material scope, so restore it before those run.
				// They also resolve their operator through the emitter, so the synthesised root operator becomes the active position.
				T.Graph->ResetToRootScope();
				T.Graph->EnterSubstrateRoot(Substrate::ESubstrateCompilationContext::SCC_Default);
			}
			while (NumPerOutputExpressions != T.Graph->PerOutputExpressions.Num());
		};

		T.Graph->EnterSubstrateRoot(Substrate::ESubstrateCompilationContext::SCC_Default);

		if (BaseMaterial && BaseMaterial->bUseMaterialAttributes)
		{
			// Legacy material authored via a MaterialAttributes graph (Make/Set Material Attributes).  Convert the
			// aggregate's legacy attributes into a Substrate slab.
			USubsurfaceProfile* SSSProfile = MaterialInterface ? MaterialInterface->GetSubsurfaceProfileRoot_Internal() : nullptr;
			const bool bHasSSS = SSSProfile != nullptr;

			// Water inputs are Substrate-only pins (unconnected on a legacy material); pre-build them in case they
			// are wired, mirroring the MD_Surface path below.  The MaterialAttributes aggregate itself was already
			// built in BuildMaterialExpressionsToIRGraph.
			BuildInputDependencies({
				T.SubstrateTranslatorData.GetWaterScatteringCoefficients(),
				T.SubstrateTranslatorData.GetWaterAbsorptionCoefficients(),
				T.SubstrateTranslatorData.GetWaterPhaseG(),
				T.SubstrateTranslatorData.GetColorScaleBehindWater(),
			});

			if (MaterialAttributesValue)
			{
				FrontMaterialPropertyValue = UMaterialExpressionSubstrateConvertMaterialAttributes::BuildCommon(
					T.Emitter, BaseMaterial, MIR::FValueRef(MaterialAttributesValue),
					MaterialInterface->GetShadingModels().GetFirstShadingModel(),
					*T.SubstrateTranslatorData.GetWaterScatteringCoefficients(),
					*T.SubstrateTranslatorData.GetWaterAbsorptionCoefficients(),
					*T.SubstrateTranslatorData.GetWaterPhaseG(),
					*T.SubstrateTranslatorData.GetColorScaleBehindWater(),
					bHasSSS, SSSProfile);
			}
		}
		else if (BaseMaterial && (Domain == MD_Surface || Domain == MD_RuntimeVirtualTexture || Domain == MD_DeferredDecal) && EditorOnlyData)
		{
			USubsurfaceProfile* SSSProfile = MaterialInterface ? MaterialInterface->GetSubsurfaceProfileRoot_Internal() : nullptr;
			const bool bHasSSS = SSSProfile != nullptr;
			const bool bHasAnisotropy = EditorOnlyData->Anisotropy.IsConnected();

			BuildInputDependencies({
				&EditorOnlyData->BaseColor, &EditorOnlyData->Specular, &EditorOnlyData->Metallic, &EditorOnlyData->Roughness,
				&EditorOnlyData->EmissiveColor, &EditorOnlyData->Opacity, &EditorOnlyData->SubsurfaceColor,
				&EditorOnlyData->ClearCoat, &EditorOnlyData->ClearCoatRoughness,
				&EditorOnlyData->ShadingModelFromMaterialExpression,
				&EditorOnlyData->Anisotropy, &EditorOnlyData->Normal, &EditorOnlyData->Tangent,
				T.SubstrateTranslatorData.GetThinTranslucentTransmittanceColor(),
				T.SubstrateTranslatorData.GetThinTranslucentSurfaceCoverage(),
				T.SubstrateTranslatorData.GetWaterScatteringCoefficients(),
				T.SubstrateTranslatorData.GetWaterAbsorptionCoefficients(),
				T.SubstrateTranslatorData.GetWaterPhaseG(),
				T.SubstrateTranslatorData.GetColorScaleBehindWater(),
				T.SubstrateTranslatorData.GetClearCoatNormal(),
				T.SubstrateTranslatorData.GetCustomTangent(),
			});

			FrontMaterialPropertyValue = UMaterialExpressionSubstrateShadingModels::BuildCommon(T.Emitter, BaseMaterial,
				EditorOnlyData->BaseColor, EditorOnlyData->Specular, EditorOnlyData->Metallic, EditorOnlyData->Roughness, EditorOnlyData->EmissiveColor,
				EditorOnlyData->Opacity, EditorOnlyData->SubsurfaceColor, EditorOnlyData->ClearCoat, EditorOnlyData->ClearCoatRoughness,
				EditorOnlyData->ShadingModelFromMaterialExpression, MaterialInterface->GetShadingModels().GetFirstShadingModel(),
				*T.SubstrateTranslatorData.GetThinTranslucentTransmittanceColor(), *T.SubstrateTranslatorData.GetThinTranslucentSurfaceCoverage(),
				*T.SubstrateTranslatorData.GetWaterScatteringCoefficients(), *T.SubstrateTranslatorData.GetWaterAbsorptionCoefficients(), *T.SubstrateTranslatorData.GetWaterPhaseG(), *T.SubstrateTranslatorData.GetColorScaleBehindWater(),
				bHasAnisotropy, EditorOnlyData->Anisotropy,
				EditorOnlyData->Normal, EditorOnlyData->Tangent,
				*T.SubstrateTranslatorData.GetClearCoatNormal(), *T.SubstrateTranslatorData.GetCustomTangent(),
				bHasSSS, SSSProfile,
				EditorOnlyData);
		}
		else if (BaseMaterial && Domain == MD_Volume && EditorOnlyData)
		{
			BuildInputDependencies({ &EditorOnlyData->BaseColor, &EditorOnlyData->SubsurfaceColor, &EditorOnlyData->EmissiveColor, &EditorOnlyData->AmbientOcclusion });
			FrontMaterialPropertyValue = UMaterialExpressionSubstrateVolumetricFogCloudBSDF::BuildCommon(T.Emitter,
				EditorOnlyData->BaseColor,
				EditorOnlyData->SubsurfaceColor,
				EditorOnlyData->EmissiveColor,
				EditorOnlyData->AmbientOcclusion,
				MaterialInterface->GetShadingModels().HasOnlyShadingModel(MSM_Unlit),
				EditorOnlyData);
		}
		else if (BaseMaterial && Domain == MD_LightFunction && EditorOnlyData)
		{
			BuildInputDependencies({ &EditorOnlyData->EmissiveColor });
			FrontMaterialPropertyValue = UMaterialExpressionSubstrateLightFunction::BuildCommon(T.Emitter, EditorOnlyData->EmissiveColor, EditorOnlyData);
		}
		else if (BaseMaterial && Domain == MD_PostProcess && EditorOnlyData)
		{
			BuildInputDependencies({ &EditorOnlyData->EmissiveColor, &EditorOnlyData->Opacity });
			FrontMaterialPropertyValue = UMaterialExpressionSubstratePostProcess::BuildCommon(T.Emitter, EditorOnlyData->EmissiveColor, EditorOnlyData->Opacity, EditorOnlyData);
		}
		else if (BaseMaterial && Domain == MD_UI && EditorOnlyData)
		{
			BuildInputDependencies({ &EditorOnlyData->EmissiveColor, &EditorOnlyData->Opacity });
			FrontMaterialPropertyValue = UMaterialExpressionSubstrateUI::BuildCommon(T.Emitter, EditorOnlyData->EmissiveColor, EditorOnlyData->Opacity, EditorOnlyData);
		}
		else if (BaseMaterial)
		{
			return T.Emitter.Error(TEXT("Substrate could not compile the material."));
		}
		// else: MaterialInterface is null (e.g. a material function preview). Fall through to the default slab below.


		// When we are running hidden conversion (bMaterialUsesRootNodeToSubstrateHiddenConversion),
		// We know that we will only ever have a single BSDF and shared local bases. So simply use the same non-fully-simplified as the fully-simplified version of the material too.
		MIR::FValueRef PropertyValueRef = MIR::FValueRef(FrontMaterialPropertyValue);
		T.Emitter.SetCustomOutputs(SubstrateFrontMaterialFullySimplifiedName, { &PropertyValueRef, 1 }, EMaterialOutputFrequency::PerPixel);
		T.Emitter.SetCustomOutputs(SubstrateFrontMaterialName, { &PropertyValueRef, 1 }, EMaterialOutputFrequency::PerPixel);
		// We also copy the copy the shared local bases structure from within GeneratePixelInputInitializerHLSLCode.
	}

	return FrontMaterialPropertyValue;
}

// Emit SetCustomOutputs for custom attributes set on the root MaterialAttributes value.
// Groups already registered by dedicated UMaterialExpression*CustomOutput nodes take precedence.
// Sibling slots in a touched group are guaranteed non-null by UMaterialExpressionSetMaterialAttributes::Build,
// which backfills registered defaults for any siblings the user did not explicitly assign.
//
// MIR_TODO: move to MaterialTranslator.cpp, custom outputs are a frontend concept.
static void EmitMaterialAttributesCustomOutputs(FTranslation& T, MIR::FValue* MaterialAttributesValue)
{
	TArray<FMaterialCustomOutputAttributeDefinition> CustomAttribs;
	FMaterialAttributeDefinitionMap::GetCustomAttributeList(CustomAttribs);
	const MIR::FAggregate* MaterialAttributes = T.Emitter.GetMaterialAttributesAggregate();

	// Custom-output slots are the tail of the aggregate, in CustomAttribs order.
	const int32 FirstCustomSlot = MaterialAttributes->Attributes.Num() - CustomAttribs.Num();

	// Custom-output slots are Optional attributes, left unset unless assigned. If none was assigned anywhere in this
	// build, there is nothing to emit.
	const uint64 NonNullAttributesMask = T.Emitter.GetNonNullAttributesMask(MaterialAttributes);
	if (CustomAttribs.IsEmpty() || (NonNullAttributesMask >> FirstCustomSlot) == 0)
	{
		return;
	}

	// On a composite we can inspect components directly, otherwise fall back to the emitter bitmask.
	MIR::FComposite* Composite = MIR::As<MIR::FComposite>(MaterialAttributesValue);
	auto IsSlotConnected = [&](int32 SlotIndex) -> bool
	{
		return Composite
			? Composite->GetComponents()[SlotIndex] != nullptr
			: (NonNullAttributesMask & (1ull << SlotIndex)) != 0;
	};

	// Each unique ExpressionClass is one custom-output group. Visit each class at most once.
	TArray<UClass*, TInlineAllocator<8>> SeenClasses;
	for (int32 First = 0; First < CustomAttribs.Num(); ++First)
	{
		UClass* GroupClass = CustomAttribs[First].CustomOutputExpressionStaticClass;
		if (!GroupClass || SeenClasses.Contains(GroupClass))
		{
			continue;
		}
		SeenClasses.Add(GroupClass);

		// Pull out the attribs belonging to this group, the max OutputIndex, and whether any slot is connected.
		TArray<int32, TInlineAllocator<4>> GroupIndices;
		int32 MaxOutputIndex = -1;
		bool bAnyConnected = false;
		for (int32 i = First; i < CustomAttribs.Num(); ++i)
		{
			if (CustomAttribs[i].CustomOutputExpressionStaticClass != GroupClass)
			{
				continue;
			}
			GroupIndices.Add(i);
			MaxOutputIndex = FMath::Max(MaxOutputIndex, CustomAttribs[i].OutputIndex);
			bAnyConnected |= IsSlotConnected(FirstCustomSlot + i);
		}
		if (!bAnyConnected)
		{
			continue;
		}

		// Custom-output FunctionNames are "Get"-prefixed (e.g. "GetBentNormal", "GetClearCoatBottomNormal");
		// strip that prefix to recover the bare group name the UMaterialExpression*CustomOutput nodes register
		// (e.g. "BentNormal"), so the bAlreadyEmitted dedup below matches.  The HLSL backend re-adds "Get".
		FStringView GroupName(CustomAttribs[First].FunctionName);
		if (GroupName.StartsWith(TEXT("Get"), ESearchCase::CaseSensitive))
		{
			GroupName.RightChopInline(3);
		}

		// Defer to dedicated UMaterialExpression*CustomOutput nodes if they already emitted this group.
		bool bAlreadyEmitted = false;
		for (FMaterialEmitter::FCustomOutputGroup const& Existing : FMaterialEmitter::GetCustomOutputGroups(*T.Module))
		{
			if (Existing.Name == GroupName)
			{
				bAlreadyEmitted = true;
				break;
			}
		}
		if (bAlreadyEmitted)
		{
			continue;
		}

		// TTemporaryArray hands back uninitialized memory.
		MIR::TTemporaryArray<MIR::FValueRef> Args{ MaxOutputIndex + 1 };
		Args.Zero();
		EShaderFrequency Frequency = SF_Pixel;
		for (int32 i : GroupIndices)
		{
			FMaterialCustomOutputAttributeDefinition const& Attr = CustomAttribs[i];
			Args[Attr.OutputIndex] = T.Emitter.Cast(
				T.Emitter.Subscript(MaterialAttributesValue, FirstCustomSlot + i),
				T.Emitter.TypeFromMaterialValue(Attr.ValueType)); // MIR_TODO dependency on MaterialToMIR temporary, soon to be removed.
			Frequency = Attr.ShaderFrequency;
		}

		T.Emitter.SetCustomOutputs(GroupName, Args,
			Frequency == SF_Vertex
				? EMaterialOutputFrequency::PerVertex
				: EMaterialOutputFrequency::PerPixel);
	}
}

// Materials dont have a final "output expression", so this step grabs the values flowing
// into the material property output pins (if any) and generates SetMaterialProperty instructions
// handling details such as default values, preview material expression, etc.
//
// MIR_TODO: move to MaterialTranslator.cpp, material outputs are a frontend concept.
static bool EmitSetMaterialPropertyInstructions(FTranslation& T)
{

	// Emissions in this step are synthesized by the translator; attribute them at root.
	T.Graph->ResetToRootScope();

	// First, if the material is flagged to use the material attributes aggregate, read its value now
	// so that we can extract its individual attributes later.
	MIR::FValue* MaterialAttributesValue = nullptr;
	if (T.Emitter.GetBaseMaterial()->bUseMaterialAttributes)
	{
		FMaterialInputDescription InputDesc;
		GetExpressionInputDescription(T, MP_MaterialAttributes, InputDesc);

		// Fetch the value from the material attributes input.
		MaterialAttributesValue = T.Graph->RequestInputValue(InputDesc.Input).Get(nullptr);
		if (!MaterialAttributesValue)
		{
			MaterialAttributesValue = T.DefaultMaterialAggregate;
		}

		// Make sure a valid value is present and it is of the correct type. A poison-typed value
		// carries its own deferred error, which reports when the root is analyzed: do not pile a
		// misleading type-mismatch diagnostic on top of it.
		check(!MaterialAttributesValue->IsInvalid());

		if (!MaterialAttributesValue->Type.IsPoison() && !T.Emitter.IsMaterialAttributes(MaterialAttributesValue->Type))
		{
			T.Module->AddError(T.Emitter.GetCurrentSource(), FString::Printf(TEXT("Expression connected to the MaterialAttributes material output is not a MaterialAttributes value (it is a '%s' instead)."), *MaterialAttributesValue->Type.GetSpelling()));
		}

		// Push insight for the MaterialAttributes connection itself so the edge colorizes.
		// The consumer is the material output rather than an expression, so there is no consumer value.
		T.Frontend.OnConnection(T.Params.MaterialInterface->GetMaterial(), (int32)MP_MaterialAttributes, InputDesc.Input->Expression, InputDesc.Input->OutputIndex, MaterialAttributesValue, /*ConsumerValue*/ nullptr);
	}

	// The declared models narrowed to what this platform actually compiles.
	const FMaterialShadingModelField PlatformShadingModels = T.Params.GetPlatformShadingModels();

	for (EMaterialProperty Property : MaterialAttributesAggregate::GetMaterialProperties())
	{
		// Skip CustomizedUV slots that aren't enabled as there is no output to emit for these.
		if (Property >= MP_CustomizedUVs0 + T.Emitter.GetBaseMaterial()->NumCustomizedUVs && Property <= MP_LastCustomizedUVs)
		{
			continue;
		}

		// Get the input description of this material property (input, type, default value, etc).
		FMaterialInputDescription InputDesc;
		GetExpressionInputDescription(T, Property, InputDesc);

		// This holds the value being set to this property.
		MIR::FValue* PropertyValue = nullptr;

		MIR::FValue* BakedPropertyValue = BuildBakedPropertyValue(T, Property, InputDesc, MaterialAttributesValue);

		// Only evaluate expressions for properties that are active for the current blend mode.
		// Inactive properties will skip expression evaluation and leave PropertyValue as nullptr. Then we fall through to the default value path below.
		// SetMaterialOutput is still emitted so the shader variable is always initialized.
		bool bIsPropertyActive = (Property == MP_ShadingModel) || IsPropertyActiveForPlatform(T, Property);
		if (T.PreviewInput.IsConnected())
		{
			// The node preview flows through the emissive channel and neutralizes the rest of the material.
			bIsPropertyActive = Property == MP_EmissiveColor;
		}
		if (bIsPropertyActive && !BakedPropertyValue)
		{
			// If the material attributes value is valid, extract this property attribute from the material attributes aggregate value
			// and manually flow it into the this property material expression input pin.
			// The node preview value supersedes the aggregate's emissive slot when a preview is active.
			if (MaterialAttributesValue && !(Property == MP_EmissiveColor && T.PreviewInput.IsConnected()))
			{
				// For Substrate hidden conversion (legacy materials), the aggregate's FrontMaterial slot is an empty default.
				// Leave PropertyValue null so BuildSubstrateFrontMaterialIRFromRootNodeHiddenConversion fills it in below.
				if (!(Property == MP_FrontMaterial && T.SubstrateTranslatorData.bMaterialUsesRootNodeToSubstrateHiddenConversion))
				{
					PropertyValue = T.Emitter.Subscript(MaterialAttributesValue, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
				}
			}
			else
			{
				// Otherwise grab the value from the individual attribute pin.
				PropertyValue = T.Graph->RequestInputValue(InputDesc.Input).Get(nullptr);

				// Compatibility mode: the legacy translator compiles a MaterialAttributes value wired into a property pin as that property's attribute.
				if (T.Emitter.IsCompatibilityMode() && PropertyValue && T.Emitter.IsMaterialAttributes(PropertyValue->Type))
				{
					PropertyValue = T.Emitter.Subscript(PropertyValue, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
				}
			}
		}
		
		// Determine the value to assign to this material attribute "SetMaterialOutput" instruction
		if (BakedPropertyValue)
		{
			PropertyValue = BakedPropertyValue;
		}
		else if (Property == MP_ShadingModel && (!T.Params.bIsShadingModelFromMaterialExpression || T.PreviewInput.IsConnected()))
		{
			// Don't use shading model coming from expressions if the material states a shading model explicitly, intead of setting it "FromMaterialExpression".
			// Take the platform filtered set, not the declared one.
			PropertyValue = T.Emitter.ConstantInt(PlatformShadingModels.GetFirstShadingModel());
		}
		else if (PropertyValue)
		{
			// Case when the value to assigne to the material attribute is given.

			// If this property is the emissive color and we're previewing the material, apply gamma correction to the previewed value.
			if (Property == MP_EmissiveColor && T.PreviewInput.IsConnected())
			{
				if (PropertyValue->Type.IsSubstrateData())
				{
					PropertyValue = T.Emitter.Extern<MIR::FExternSimpleHLSL>({ MIR::EExternSimpleType::Float3, TEXT("$0.PreviewColor") }, MIR::FValueRef(PropertyValue));
				}

				MIR::FValue* Zero = T.Emitter.ConstantZero(MIR::EScalarKind::Float);

				// Get preview expression back into gamma corrected space, as DrawTile does not do this adjustment.
				if (!T.Params.bPreviewLinear)
				{
					PropertyValue = T.Emitter.Pow(T.Emitter.Max(PropertyValue, Zero), T.Emitter.ConstantFloat(1.0f / 2.2f));
				}
				else
				{
					// Without the gamma math, nothing demotes a large world coordinate value to the float the output takes.
					PropertyValue = T.Emitter.CastToFloatKind(PropertyValue);
				}

				// Preview should display scalars as red, so if this is a scalar, create a vector padded with zeroes
				if (PropertyValue->Type.IsScalar())
				{
					PropertyValue = T.Emitter.Vector3(PropertyValue, Zero, Zero);
				}
				else if (T.Params.bPreviewLinear && PropertyValue->Type.IsVector(2))
				{
					PropertyValue = T.Emitter.Vector3(T.Emitter.Subscript(PropertyValue, 0), T.Emitter.Subscript(PropertyValue, 1), Zero);
				}
				else if (T.Params.bPreviewLinear && PropertyValue->Type.IsVector(4))
				{
					PropertyValue = T.Emitter.Swizzle(PropertyValue, MIR::FSwizzleMask::XYZ());
				}
			}
			else if (Property == MP_FrontMaterial)
			{
				// FrontMaterial must receive a SubstrateData value.
				if (!PropertyValue->Type.IsSubstrateData())
				{
					PropertyValue = T.Emitter.Error(PropertyValue, TEXT("FrontMaterial must receive a SubstrateData value. Connect a Substrate BSDF node to this input."));
				}
			}
			else
			{
				// If a value is flowing in through the connection, cast it to this material attribute type and assign it.
				MIR::FType OutputArgType = MIR::FType::FromShaderType(InputDesc.Type);
				PropertyValue = T.Emitter.Cast(PropertyValue, OutputArgType);
			}
		}
		else if (IsMaterialPropertyCustomizedUV(Property))
		{
			// To keep backwards compatibility with the old translator, a CustomUV attribute pin with no given value
			// does not default to (0,0) (as it should) but to the uncustomized texture coordinate. If we find a customized UV
			// attribute with no value, simply don't emit it entirely. This will default to the default texture coordinates.
			continue;
		}
		else if (Property == MP_FrontMaterial && T.PreviewInput.IsConnected())
		{
			// Node previews display through the Substrate material-preview export, which overrides the
			// output with the emissive channel, so the front material is a null Substrate material like
			// in the legacy translator's preview resource.
			PropertyValue = T.Emitter.SubstrateDefaultSlab();
		}
		else if (Property == MP_FrontMaterial && PropertyValue == nullptr && T.SubstrateTranslatorData.bMaterialUsesRootNodeToSubstrateHiddenConversion)
		{
			// Under Substrate hidden conversion, the material is legacy, so the aggregate's FrontMaterial slot is an empty
			// default, and the front material should be constructed from the root material outputs (or material attributes
			// will have been provided if bUseMaterialAttributes is set on the material).
			PropertyValue = BuildSubstrateFrontMaterialIRFromRootNodeHiddenConversion(T, MaterialAttributesValue);
		}
		else if (bIsPropertyActive && (Property != MP_Normal || T.Emitter.GetBaseMaterial()->bTangentSpaceNormal) && InputDesc.bUseConstant && UE::MaterialTranslatorUtils::IsValidPropertyForInlineConst(Property))
		{
			// If the input is marked to use a constant, assign this output to the specified constant value.
			// Exception: a world-space Normal (bTangentSpaceNormal == false) ignores the inline constant and
			// falls through to its default value (the vertex normal).

			// TWOSIDEDFOLIAGE_SUBSURFACECOLOR_HACK : mirror FColorMaterialInput::CompileWithDefault, where TwoSidedFoliage swaps the generic SubsurfaceColor default for black
			bool bIsGenericSubsurfaceColorDefault = false;
			if (Property == MP_SubsurfaceColor)
			{
				const FLinearColor ConstantColor = InputDesc.ConstantValue.AsLinearColor();
				bIsGenericSubsurfaceColorDefault = (FLinearColor(ConstantColor.R, ConstantColor.G, ConstantColor.B, 0.f) == FLinearColor(FMaterialAttributeDefinitionMap::GetDefaultValue(MP_SubsurfaceColor)));
			}

			PropertyValue = bIsGenericSubsurfaceColorDefault ? T.Emitter.SubsurfaceColorDefault() : T.Emitter.ConstantFromShaderValue(InputDesc.ConstantValue);
		}
		else
		{
			// Otherwise, fallback to assigning this material output to its default value.
			PropertyValue = T.Emitter.Subscript(T.DefaultMaterialAggregate, MaterialAttributesAggregate::MaterialPropertyToAttributeIndex(Property));
		}
		
		// Quit if some error occurred in the operations above.
		if (!T.Module->IsValid())
		{
			return false;
		}

		// The value being set to this material output is now valid.
		check(PropertyValue);

		// Add support for lerp to selection color for PC development builds. Like the legacy proxies, bakes leave it out.
		if (Property == MP_EmissiveColor &&
			!BakedPropertyValue &&
			T.Params.MaterialDomain != MD_Volume &&
			UE::MaterialTranslatorUtils::IsDevelopmentFeatureEnabled(NAME_SelectionColor, T.Params.ShaderPlatform, T.Params.MaterialInterface->GetMaterial()))
		{
			MIR::FValue* SelectionColor = T.Emitter.NamedPrimitiveUniform(NAME_SelectionColor, T.Emitter.ConstantFloat4(UE::Math::TVector4<float>{ 0.f, 0.f, 0.f, 0.f }));
			PropertyValue = T.Emitter.Lerp(PropertyValue, T.Emitter.Swizzle(SelectionColor, MIR::FSwizzleMask::XYZ()), T.Emitter.Subscript(SelectionColor, 3));
		}
		// Append refraction depth bias to refraction for translucent and single layer water materials
		else if (Property == MP_Refraction && (IsTranslucentBlendMode(T.Params.BlendMode) || PlatformShadingModels.HasShadingModel(MSM_SingleLayerWater)))
		{
			MIR::FValueRef RefractionDepthBias = T.Emitter.NamedPrimitiveUniform(FName(TEXT("RefractionDepthBias")), T.Emitter.ConstantFloat(T.Emitter.GetBaseMaterial()->RefractionDepthBias));
			PropertyValue = T.Emitter.Vector3(T.Emitter.CastToFloat(PropertyValue, 2), RefractionDepthBias);
		}
		// Non-distortion blend modes don't consume refraction.
		else if (Property == MP_Refraction)
		{
			PropertyValue = T.Emitter.ConstantFloat3({ 0.0f, 0.0f, 0.0f });
		}
		// Pack SubsurfaceColor (float3) with SubsurfaceProfile ID (float1) into float4.
		else if (Property == MP_SubsurfaceColor)
		{
			const bool bCompilesSubsurface = T.Params.MaterialDomain == MD_Volume
				|| (T.Params.MaterialDomain == MD_Surface && IsSubsurfaceShadingModel(PlatformShadingModels));
			if (bCompilesSubsurface)
			{
				MIR::FValueRef ColorRGB = T.Emitter.Swizzle(PropertyValue, MIR::FSwizzleMask::XYZ());
				MIR::FValueRef ProfileParam = T.Emitter.CastToFloat(T.Emitter.NamedPrimitiveUniform(SubsurfaceProfile::GetSubsurfaceProfileParameterName(), T.Emitter.ConstantFloat(1.0f)), 1);
				PropertyValue = T.Emitter.Vector4(ColorRGB, ProfileParam);
			}
			else
			{
				PropertyValue = T.Emitter.ConstantFloat4(UE::Math::TVector4<float>{ 0.0f, 0.0f, 0.0f, 0.0f });
			}
		}
		
		// Quit if some error occurred in the operations above.
		if (!T.Module->IsValid())
		{
			return false;
		}

		// Emit the SetMaterialProperty instruction
		MIR::FValue* OutputArg = T.Emitter.SetMaterialOutput(Property, PropertyValue);

		// Finally, push this connection insight.  Record it against OutputArg (not PropertyValue), which is the
		// output after StageSwitch peeling was applied (pixel or vertex specific output).  This is the value
		// that entry point precision analysis actually occurs on, while the original StageSwitch never gets
		// precision markup set on it.  As above, the consumer is the material output, so no consumer value is
		// available as a precision fallback.
		T.Frontend.OnConnection(T.Params.MaterialInterface->GetMaterial(), (int32)Property, InputDesc.Input->Expression, InputDesc.Input->OutputIndex, OutputArg, /*ConsumerValue*/ nullptr);
	}

	if (MaterialAttributesValue)
	{
		EmitMaterialAttributesCustomOutputs(T, MaterialAttributesValue);
	}

	return T.Module->IsValid();
}

// Builds the IR graph implementing the material: crawls its expression graph from the material outputs, calling Build()
// on each expression, then emits the material outputs. Returns whether the module is still valid.
static bool BuildMaterialModule(FTranslation& T)
{
	T.Emitter.Frontend = &T.Frontend;
	T.Emitter.Initialize(T.Params, T.SubstrateTranslatorData, T.BuildUserData);

	FMemMark MemMark { FMemStack::Get() };
	T.Graph.Emplace(T.Emitter, T.Frontend, T.SubstrateTranslatorData, T.Params.bBreakLoopsPerOutput);
	T.Emitter.SetGraph(&T.Graph.GetValue());
	ON_SCOPE_EXIT
	{
		T.Emitter.SetCurrentSource(nullptr);
		T.Emitter.SetGraph(nullptr);
		T.SubstrateTranslatorData.ClearMIREmitter();
	};

	InitializeBuild(T);
	InitializeSubstrate(T);

	if (!BuildMaterialExpressionsToIRGraph(T))
	{
		return false;
	}

	if (!BuildSubstrateFrontMaterialOutput(T))
	{
		return false;
	}

	if (!EmitMaterialCacheOutputs(T))
	{
		return false;
	}

	return EmitSetMaterialPropertyInstructions(T);
}

static TAutoConsoleVariable<bool> CVarMaterialIREnableDumpIRGraph(
	TEXT("r.Material.Translator.EnableDumpIRGraph"),
	false,
	TEXT("If true, the material IR translator emits a self-contained interactive HTML use-graph ")
	TEXT("visualization to '{SavedDir}/Materials/IRDumpUseGraph.html' every time a material is built."),
	ECVF_RenderThreadSafe);

// Reports an error attributed to the source that emitted Value, once: outputs several entry points share (e.g. the pixel
// and the compute stages) are checked once per entry point.
static void ReportError(FTranslation& T, const MIR::FValue* Value, FString Message)
{
	const MIR::FValueSource* Source = T.Frontend.FindSource(Value);
	if (!T.Module->GetErrors().ContainsByPredicate([Source, &Message](const MIR::FModule::FError& Error) { return Error.Source == Source && Error.Message == Message; }))
	{
		T.Module->AddError(Source, MoveTemp(Message));
	}
}

// Validates a root output of the entry point with given index and records the value of the material property it sets.
static void CheckRootOutput(FTranslation& T, MIR::FRootOutput* SetMaterialOutput, int32 CurrentEntryPointIndex)
{
	const FMaterialEmitter::FOutputInfo* OutputInfo = FMaterialEmitter::FindOutputInfo(*T.Module, SetMaterialOutput);
	if (!OutputInfo)
	{
		return;
	}

	// Normal output cannot read the pixel normal.
	if (OutputInfo->Property == EMaterialProperty::MP_Normal && SetMaterialOutput->Arg &&
		SetMaterialOutput->Arg->HasAccumulatedGraphProperties(MIR::EGraphProperties::ReadsPixelNormal, CurrentEntryPointIndex))
	{
		ReportError(T, SetMaterialOutput->Arg, TEXT("Normal depends on, or is evaluated together with, a value that reads the PixelNormal, which is only available after the Normal is applied."));
		return;
	}

	// Register the material output argument into the module. This "declares" the final output value of a material property.
	if (OutputInfo->Property < MP_MaterialAttributes)
	{
		T.ModuleData.PropertyValues[OutputInfo->Property] = SetMaterialOutput->Arg;
	}
}

// Validates the root outputs of every entry point. The order decides which entry point's value of a property shared by
// several is recorded: the pixel stage one wins over the compute stage one, as in the analysis order.
static void CheckRootOutputs(FTranslation& T)
{
	TArray<int32, TInlineAllocator<8>> SortedEntryPointIndices;
	for (int32 EntryPointIndex = 0; EntryPointIndex < T.Module->GetNumEntryPoints(); ++EntryPointIndex)
	{
		SortedEntryPointIndices.Add(EntryPointIndex);
	}
	Algo::StableSort(SortedEntryPointIndices, [&T](int32 A, int32 B)
	{
		return T.Module->GetEntryPoint(A).Stage > T.Module->GetEntryPoint(B).Stage;
	});

	for (int32 EntryPointIndex : SortedEntryPointIndices)
	{
		for (MIR::FInstruction* Output : T.Module->GetEntryPoint(EntryPointIndex).Outputs)
		{
			if (MIR::FRootOutput* RootOutput = MIR::As<MIR::FRootOutput>(Output))
			{
				CheckRootOutput(T, RootOutput, EntryPointIndex);
			}
		}
	}
}

static void ValidateEnvironmentDefines(FTranslation& T)
{
	// Match various defines against the material configuration
	if (T.ModuleData.EnvironmentDefines.Contains(TEXT("MIR.SceneDepth")))
	{
		T.ModuleData.bUsesSceneDepth = true;

		if (T.Params.MaterialDomain != MD_PostProcess && !IsTranslucentBlendMode(T.Params.BlendMode))
		{
			T.Module->AddError(nullptr, TEXT("Only transparent or postprocess materials can read from scene depth."));
		}
	}

	// Remove all environment defines that have the "MIR." prefix as they are not meant to propagate into the set of compiler environment defines.
	TCHAR DefineMIRPrefix[5] = {};
	for (auto Iter = T.ModuleData.EnvironmentDefines.CreateIterator(); Iter; ++Iter)
	{
		Iter->ToStringTruncate(DefineMIRPrefix, UE_ARRAY_COUNT(DefineMIRPrefix));
		if (FCString::Strncmp(DefineMIRPrefix, TEXT("MIR."), UE_ARRAY_COUNT(DefineMIRPrefix)) == 0)
		{
			Iter.RemoveCurrent();
		}
	}
}

// Returns whether a material property (e.g. MP_BaseColor) has a value assigned that isn't a constant zero.
// Used to determine if a property is being used.
static bool MaterialPropertyHasNonZeroValue(FTranslation& T, EMaterialProperty InProperty)
{
	const MIR::FValue* Value = T.ModuleData.PropertyValues[InProperty];
	return Value && !Value->AreAllExactlyZero();
}

// Fills in the compilation output that downstream systems (shader compiler, renderer) depend on.
static void FinishSetupMaterialCompilationOutput(FTranslation& T, const MIR::FModuleAnalysisResult& Result)
{
	FMaterialCompilationOutput& CompilationOutput = T.ModuleData.CompilationOutput;

	// UniformExpressionSet
	CompilationOutput.UniformExpressionSet.SetParameterCollections(T.ModuleData.ParameterCollections);

	// NumUsedUVScalars
	const int32 NumInterpolatedTexCoords = 32 - static_cast<int32>(FMath::CountLeadingZeros(T.ModuleData.InterpolatedTexCoordsMask));
	CompilationOutput.NumUsedUVScalars = NumInterpolatedTexCoords * FMaterialIRToHLSLTranslation::NumVertexInterpolatorSlotsPerPage;

	CompilationOutput.NumUsedCustomInterpolatorScalars = Result.NumUsedVertexInterpolatorScalars;

	// Decal response DBuffer samples, one per enabled response channel.
	int32 NumDecalResponseChannels = 0;
	if (UMaterial const* ResponseMaterial = T.Params.MaterialInterface->GetMaterial())
	{
		switch ((EMaterialDecalResponse)ResponseMaterial->GetMaterialDecalResponse())
		{
			case MDR_None:			NumDecalResponseChannels = 0; break;
			case MDR_Color:			NumDecalResponseChannels = 1; break;
			case MDR_Normal:		NumDecalResponseChannels = 1; break;
			case MDR_Roughness:		NumDecalResponseChannels = 1; break;
			case MDR_ColorNormal:		NumDecalResponseChannels = 2; break;
			case MDR_ColorRoughness:	NumDecalResponseChannels = 2; break;
			case MDR_NormalRoughness:	NumDecalResponseChannels = 2; break;
			case MDR_ColorNormalRoughness:	NumDecalResponseChannels = 3; break;
			case MDR_MAX:			break;
		}
	}

	// EstimatedNumTextureSamplesVS/PS are uint16 so clamp for pathological case.
	CompilationOutput.EstimatedNumTextureSamplesVS = (uint16)FMath::Clamp(Result.EstimatedTextureSamples[MIR::Stage_Vertex], 0, (int32)MAX_uint16);
	CompilationOutput.EstimatedNumTextureSamplesPS = (uint16)FMath::Clamp(Result.EstimatedTextureSamples[MIR::Stage_Pixel] + NumDecalResponseChannels, 0, (int32)MAX_uint16);

	// Simple on/off flags depending on whether a non-default value is set to some material property
	CompilationOutput.bUsesWorldPositionOffset  = MaterialPropertyHasNonZeroValue(T, MP_WorldPositionOffset);
	CompilationOutput.bUsesAnisotropy           = MaterialPropertyHasNonZeroValue(T, MP_Anisotropy);
	CompilationOutput.bUsesOpacityMask          = T.ModuleData.IsMaterialPropertyUsed(MP_OpacityMask);
	CompilationOutput.bUsesOpacity              = T.ModuleData.IsMaterialPropertyUsed(MP_Opacity);

	// Pixel depth offset is additionally disabled per platform (usually mobile) and per material resource (for material baking export proxies).
	const bool bPixelDepthOffsetAllowed = AllowPixelDepthOffset(T.Params.ShaderPlatform) && T.Params.bAllowPixelDepthOffset;
	CompilationOutput.bUsesPixelDepthOffset = bPixelDepthOffsetAllowed && MaterialPropertyHasNonZeroValue(T, MP_PixelDepthOffset);

	T.SubstrateTranslatorData.EnableAnisotropy(CompilationOutput.bUsesAnisotropy);

	// Check if displacement is actually used (disable if it was left at the default, out-of-range negative sentinel).
	// An unconnected pin resolves to the negative sentinel emitted by EmitMaterialAttributeDefaultValue, while any
	// authored value is non-negative (in [0,1]) or a dynamic expression.
	const MIR::FValue* DisplacementValue = T.ModuleData.PropertyValues[MP_Displacement];
	const bool bDisplacementConnected = DisplacementValue && !DisplacementValue->AreAllNegative();
	CompilationOutput.bUsesDisplacement 	 |= DoesPlatformSupportNanite(T.Params.ShaderPlatform) && T.Params.MaterialInterface->IsTessellationEnabled() && bDisplacementConnected;
	CompilationOutput.bModifiesMeshPosition  |= CompilationOutput.bUsesPixelDepthOffset || CompilationOutput.bUsesWorldPositionOffset || CompilationOutput.bUsesDisplacement;

	// A material is atlas-compatible if it doesn't sample vertex position, scene depth, scene textures, or manipulate UVs, OR if the artist forced compatibility.
	UMaterial const* const BaseMaterial = T.Params.MaterialInterface->GetMaterial();
	const bool bForceAtlasCompatible = BaseMaterial && BaseMaterial->bForceCompatibleWithLightFunctionAtlas;
	CompilationOutput.bIsLightFunctionAtlasCompatible = (!T.ModuleData.bUsesVertexPosition && !T.ModuleData.bUsesSceneDepth && !CompilationOutput.bNeedsSceneTextures && !T.ModuleData.bPotentiallyManipulateTexCoords) || bForceAtlasCompatible;

	// Run a final material compilation output validation and report any error reported.
	TArray<FString> ValidationErrors;
	UE::MaterialTranslatorUtils::FinalCompileValidation(
		T.Params.MaterialInterface->GetBaseMaterial(),
		CompilationOutput,
		T.ModuleData.ShadingModelsFromCompilation,
		T.Params.BlendMode,
		T.Params.MaterialInterface->GetTranslucencyLightingMode(),
		T.ModuleData.IsMaterialPropertyUsed(MP_FrontMaterial),
		T.Params.ShaderPlatform,
		ValidationErrors);

	for (const FString& ValidationError : ValidationErrors)
	{
		T.Module->AddError(nullptr, *ValidationError);
	}
}

// Completes the module with the material data derived from the analysis.
static bool CompleteMaterialData(FTranslation& T, const MIR::FModuleAnalysisResult& Result)
{

	T.ModuleData.CompilationOutput.bUsesVertexInterpolator |= Result.bUsesVertexInterpolator;
	T.ModuleData.CompilationOutput.NumHalfPrecisionMathComponents = Result.NumHalfPrecisionMathComponents;
	T.ModuleData.CompilationOutput.NumFullPrecisionMathComponents = Result.NumFullPrecisionMathComponents;

	// With precision analysis done, update bIsHalf from each producing value's Analysis_Half flag,
	// so the graph editor can color half-precision wires, and bInLoop from its scopes.
	T.Frontend.FinalizeConnectionInsights();

	// If the material isn't preview and doesn't use expression shading models, or they aren't valid, initialize the shading models to the ones from the material.
	if (T.Params.PreviewExpression || !T.Params.bIsShadingModelFromMaterialExpression || !T.ModuleData.ShadingModelsFromCompilation.IsValid())
	{
		T.ModuleData.ShadingModelsFromCompilation = T.Params.GetPlatformShadingModels();
	}

	// Check the number of post process input is not too large
	int32 NumPostProcessInputs = T.ModuleData.CompilationOutput.GetNumPostProcessInputsUsed();
	if (NumPostProcessInputs > kPostProcessMaterialInputCountMax)
	{
		T.Module->AddError(nullptr, FString::Printf(TEXT("Maximum Scene Texture post process inputs exceeded (%d > %d), between SceneTexture nodes with PostProcessInputs or UserSceneTexture nodes."), NumPostProcessInputs, kPostProcessMaterialInputCountMax));
	}

	// Generate specific code and define.
	GenerateSubstrateMaterialCompilationOutputAndDefines(*T.Module, T.SubstrateTranslatorData, T.Params);

	// Validate environment defines
	ValidateEnvironmentDefines(T);

	// If the layers expression resolved an instance override during Build, feed it back to the material
	// resource so the editor topology widget can display the instanced layer stack.
	if (FMaterialLayersFunctions* InstancedLayers = T.BuildUserData.Get<FMaterialLayersFunctions>())
	{
		if (FMaterialResource* Resource = T.Params.MaterialInterface->GetMaterialResource(T.Params.ShaderPlatform))
		{
			Resource->FeedbackMaterialLayersInstancedGraphFromCompilation(InstancedLayers);
		}
	}

	// Complete the setup of the MaterialCompilationOutput instance
	FinishSetupMaterialCompilationOutput(T, Result);

	return T.Module->IsValid();
}

// Records the preshader buffer layout in the compilation output.
static void RecordPreshaderLayout(FTranslation& T, const MIR::FModuleAnalysisResult& Result)
{
	FMaterialCompilationOutput& CompilationOutput = T.ModuleData.CompilationOutput;

	// VS-frequency preshader outputs are allocated first, so the compact VS buffer is a prefix of the PreshaderBuffer.
	if (UseMaterialVSUniformBuffer())
	{
		FCompactUniformExpressionSet* CompactUniformsVS = CompilationOutput.UniformExpressionSet.CreateCompactUniformsVS();
		check(CompactUniformsVS);
		CompactUniformsVS->UniformPreshaderBufferSize = Result.NumVSPreshaderFloat4s;
	}
	else
	{
		CompilationOutput.UniformExpressionSet.EmptyCompactUniformsVS();
	}

	// Counted by the preshader fixup and not recomputable later, so it has to be carried in the compilation output.
	check(Result.NumPreshaderOutputs <= (int32)MAX_uint16);
	CompilationOutput.NumPreshaderOutputs = (uint16)Result.NumPreshaderOutputs;
}

// Appends the caption of Expression, or its class name when it has none, followed by its class name and address.
// Example: "Multiply" MaterialExpressionMultiply "0x00007FFEDEADBEEF"
static void AppendExpressionDescription(const UMaterialExpression* Expression, FString& Out)
{
	Out.Append(TEXT("\""));
	TArray<FString> Captions;
	Expression->GetCaption(Captions);
	if (Captions.IsEmpty())
	{
		Out.Append(Expression->GetClass()->GetName());
	}
	else
	{
		Out.Append(FString::Join(Captions, TEXT(" ")));
	}
	Out.Append(TEXT("\" "));
	Out.Append(Expression->GetClass()->GetName());
	Out.Appendf(TEXT(" \"0x%p\"\n"), Expression);
}

// Describes the origin of values for the IR dump (see MIR::DebugDumpIR): the originating expression, or a placeholder
// for translator-synthesized values, then a bulleted context chain from the material down the subgraph scopes.
static FString DescribeValueOrigin(const FMaterialInsights::FValueOriginInsight& Origin, FStringView MaterialName)
{
	FString Out;
	if (Origin.OriginExpression)
	{
		AppendExpressionDescription(Origin.OriginExpression, Out);
	}
	else
	{
		Out.Append(TEXT("<builder-internal>\n"));
	}

	Out.Appendf(TEXT("     | %.*s\n"), MaterialName.Len(), MaterialName.GetData());
	for (const FMaterialInsights::FValueContextInsight* Context = Origin.Context; Context; Context = Context->Parent)
	{
		Out.Append(TEXT("     | "));
		if (Context->SubgraphExpression)
		{
			AppendExpressionDescription(Context->SubgraphExpression, Out);
		}
		else
		{
			Out.Append(TEXT("<null>\n"));
		}
	}
	return Out;
}

static TAutoConsoleVariable<int32> CVarMaterialIRDebugDumpLevel(
	TEXT("r.Material.Translator.DebugDump"),
	0,
	TEXT("Whether the material translator should dump debug information about the translated module IR.\n")
	TEXT("0 (Default): No debug dump generated.\n")
	TEXT("1: Dump the material IR instructions to a human-readable textual representation (to '{SavedDir}/Materials/IRDump.txt').\n"),
	ECVF_RenderThreadSafe);

static void GenerateDebugInsights(FTranslation& T, const MIR::FModuleAnalysisResult& Result)
{
	if (!T.Params.TargetInsights)
	{
		return;
	}

	// Dump the module IR to string and store it inside the material insights.
	const FString MaterialName = T.Params.MaterialInterface->GetFullName();
	TMap<const FMaterialInsights::FValueOriginInsight*, FString> OriginDescriptions;
	TMultiMap<const MIR::FValue*, FStringView> ValueOrigins;
	for (const TPair<const MIR::FValue*, const FMaterialInsights::FValueOriginInsight*>& ValueOrigin : T.Params.TargetInsights->ValueOriginInsights)
	{
		FString* Description = OriginDescriptions.Find(ValueOrigin.Value);
		if (!Description)
		{
			Description = &OriginDescriptions.Add(ValueOrigin.Value, DescribeValueOrigin(*ValueOrigin.Value, MaterialName));
		}
		ValueOrigins.Add(ValueOrigin.Key, *Description);
	}

	// The uniform expression set holds the complete preshader, with the instructions reading values from textures.
	MIR::FModuleAnalysisResult DumpedResult = Result;
	DumpedResult.Preshader = T.ModuleData.CompilationOutput.UniformExpressionSet.GetPreshaderData();
	T.Params.TargetInsights->IRString = MIR::DebugDumpIR(MaterialName, *T.Module, &DumpedResult, &ValueOrigins, &T.Frontend);

	// Dump the requested debugging information
	if (CVarMaterialIRDebugDumpLevel.GetValueOnGameThread() >= 1)
	{
		FString FilePath = FPaths::Combine(FPaths::ProjectSavedDir(), "Materials", TEXT("IRDump.txt"));
		FFileHelper::SaveStringToFile(T.Params.TargetInsights->IRString, *FilePath);
	}
}

// Analyzes the IR graph built for the material with the MIR module analyzer, and completes the module with the material
// data derived from it: the compilation output, the environment defines and the per entry point ordered instruction
// lists a backend can lower. Returns whether the module is still valid.
static bool AnalyzeMaterialModule(FTranslation& T)
{
	FMemMark MemMark { FMemStack::Get() };
	const UMaterial* Material = T.Params.MaterialInterface->GetMaterial();
	T.bDefaultUniformsHalf = Material && Material->FloatPrecisionMode == EMaterialFloatPrecisionMode::MFPM_Half_WithShaderParameters;

	const MIR::FModuleAnalyzerSettings Settings{
		.ShaderPlatform = T.Params.ShaderPlatform,
		.Frontend = &T.Frontend,
		.BuildUserData = &T.BuildUserData,
		.bDefaultUniformsHalf = T.bDefaultUniformsHalf,
		.NumVertexInterpolatorSlotsPerPage = FMaterialIRToHLSLTranslation::NumVertexInterpolatorSlotsPerPage,
		.MaxNumVertexInterpolatorPages = FMaterialIRToHLSLTranslation::MaxNumVertexInterpolatorPages,
		.MaxLoopIterations = (int32)FShaderPlatformConfig::GetMaxMaterialLoopIterations(T.Params.ShaderPlatform),
	};

	MIR::FModuleAnalysisResult Result;
	if (!MIR::AnalyzeModule(*T.Module, Settings, Result))
	{
		return false;
	}

	RegisterMaterialUniforms(*T.Module, Result, T.Frontend);

	CheckRootOutputs(T);
	if (!T.Module->IsValid())
	{
		return false;
	}

	if (!CompleteMaterialData(T, Result))
	{
		return false;
	}

	RecordPreshaderLayout(T, Result);
	GenerateDebugInsights(T, Result);
	return true;
}

// Appends a "Called from: outer -> ... -> inner" trail tracing Subgraph back to root.
static void AppendSubgraphCallstack(const FMaterialSubgraphContext* Subgraph, FString& OutString)
{
	if (!Subgraph || !Subgraph->SubgraphExpression)
	{
		return;
	}
	OutString.Append(TEXT("\n  Called from: "));
	OutString.Append(FormatSubgraphCallChain(Subgraph));
}

// Formats a module error for presentation, prefixing the class of the source expression and appending the subgraph
// callstack it was built in. Also returns the source expression, if any.
static FString FormatMaterialError(const MIR::FModule::FError& Error, UMaterialExpression*& OutExpression)
{
	const FMaterialValueSource* Source = static_cast<const FMaterialValueSource*>(Error.Source);
	OutExpression = Source ? Source->Expression : nullptr;

	FString Message = Error.Message;

	// Prepend a "(Node Type)" hint when the source expression is known. ChopCount strips the
	// "MaterialExpression" prefix so the displayed name is the short, user-recognizable class name.
	if (OutExpression)
	{
		const int32 ChopCount = FCString::Strlen(TEXT("MaterialExpression"));
		const FString& ClassName = OutExpression->GetClass()->GetName();
		Message = FString::Printf(TEXT("(Node %s) %s"), *ClassName + ChopCount, *Message);
	}

	// Append the subgraph callstack when the source isn't at root, so users can navigate from the
	// reported error to the outermost function/layer call that led to it.
	AppendSubgraphCallstack(Source ? Source->Subgraph : nullptr, Message);
	return Message;
}

// Forwards the errors of a failed module generation to the Out* arrays of Params, and to the expressions they come from.
static void ForwardModuleErrors(const FTranslateMaterialParams& Params, const MIR::FModule& OutModule)
{
	struct FFormattedError
	{
		UMaterialExpression* Expression;
		FString Message;
		uint32 ReportIndex;
	};

	TArray<FFormattedError> FormattedErrors;
	FormattedErrors.Reserve(OutModule.GetErrors().Num());
	for (const MIR::FModule::FError& Error : OutModule.GetErrors())
	{
		FFormattedError& Formatted = FormattedErrors.AddDefaulted_GetRef();
		Formatted.Message = FormatMaterialError(Error, Formatted.Expression);
		Formatted.ReportIndex = Error.ReportIndex;
	}

	// Order diagnostics by report index, then by case-sensitive message text.
	FormattedErrors.StableSort([](const FFormattedError& A, const FFormattedError& B)
	{
		return A.ReportIndex != B.ReportIndex ? A.ReportIndex < B.ReportIndex : A.Message.Compare(B.Message, ESearchCase::CaseSensitive) < 0;
	});

	for (FFormattedError& Error : FormattedErrors)
	{
		// The material editor shows it on the node, as the legacy translator does.
		if (Error.Expression)
		{
			Error.Expression->LastErrorText = Error.Message;
		}
		if (Params.OutErrorExpressions)
		{
			Params.OutErrorExpressions->Push(Error.Expression);
		}
		if (Params.OutCompileErrors)
		{
			Params.OutCompileErrors->Push(MoveTemp(Error.Message));
		}
	}
}

// Appends a block comment to the generated HLSL encoding uniform buffer slot assignments, so they are visible when inspecting shaders in a debugger.
static void EmitDebugInfoComment(const FMaterialInsights& Insights, FString& ShaderCode)
{
	ShaderCode.Append("\n/* INSIGHTS\n");
	ShaderCode.Append("Uniform Buffer Content:\n");

	// Still close the block comment before returning even when there are no entries.
	if (Insights.UniformParameterAllocationInsights.IsEmpty())
	{
		ShaderCode.Append(TEXT("\tNo uniform parameters used by the material\n"));
		ShaderCode.Append("*/\n");
		return;
	}

	// Emit slot index, component swizzle, and parameter name for each allocated uniform so the reader can trace preshader buffer assignments.
	for (const FMaterialInsights::FUniformParameterAllocationInsight& ParamInsight : Insights.UniformParameterAllocationInsights)
	{
		ShaderCode.Appendf(TEXT(" - UniformBuffer[%d]."), ParamInsight.BufferSlotIndex);

		if (ParamInsight.ComponentType == FMaterialInsights::FUniformBufferSlotComponentType::CT_Bool)
		{
			ShaderCode.AppendChar(TEXT("xyzw")[ParamInsight.BufferSlotOffset]);
			ShaderCode.Appendf(TEXT(" (bit %d) = %s\n"), ParamInsight.BitOffset, *ParamInsight.ParameterName.ToString());
		}
		else
		{
			for (uint32 i = 0; i < ParamInsight.ComponentsCount; ++i)
			{
				check(ParamInsight.BufferSlotOffset + i < 4);
				ShaderCode.AppendChar(TEXT("xyzw")[ParamInsight.BufferSlotOffset + i]);
			}
			ShaderCode.Appendf(TEXT(" = %s."), *ParamInsight.ParameterName.ToString());
			for (uint32 i = 0; i < ParamInsight.ComponentsCount; ++i)
			{
				check(i < 4);
				ShaderCode.AppendChar(TEXT("xyzw")[i]);
			}
			ShaderCode.AppendChar('\n');
		}
	}

	ShaderCode.Append("*/\n");
}

} // namespace UE::MaterialTranslatorMIR

// The pipeline: builds the module of the material, then analyzes it.
bool TranslateMaterialToMIR(const FTranslateMaterialParams& Params, MIR::FModule& OutModule, FMaterialCompilationOutput& OutCompilationOutput)
{
	using namespace UE::MaterialTranslatorMIR;

	if (Params.OutCompileErrors) { Params.OutCompileErrors->Empty(); }
	if (Params.OutErrorExpressions) { Params.OutErrorExpressions->Empty(); }

	OutModule.Empty();
	FTranslation T{ MakeMaterialModuleParams(Params), OutModule };

	if (!BuildMaterialModule(T))
	{
		ForwardModuleErrors(Params, OutModule);
		return false;
	}

	// Values emitted from here on are not part of the material graph.
	T.Emitter.Frontend = nullptr;

	// The graph is now complete enough to visualize, whether the analysis below succeeds or fails.
	ON_SCOPE_EXIT
	{
		if (CVarMaterialIREnableDumpIRGraph.GetValueOnAnyThread())
		{
			MIR::DebugDumpIRUseGraph(T.Params.MaterialInterface->GetFullName(), OutModule, &T.Frontend);
		}
	};

	if (!AnalyzeMaterialModule(T))
	{
		ForwardModuleErrors(Params, OutModule);
		return false;
	}

	// Record virtual texture feedback and lookup counts from the analyzed graph.
	MaterialToMIR::VirtualTexture::PostAnalysis(OutModule);

	OutCompilationOutput = T.ModuleData.CompilationOutput;
	return true;
}

// Drives the MIR translation path: builds the MIR module, lowers it to HLSL snippets,
// resolves them into the material template, and registers the result for shader compilation.
bool TranslateMaterialToHLSL_MIR(FTranslateMaterialParams const& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment, bool& bOutWasCacheHit)
{
	using namespace UE::MaterialTranslatorMIR;

	bOutWasCacheHit = false;

	FMaterial* const Material = Params.Material;
	UMaterialInterface* const MaterialInterface = Material->GetMaterialInterface();
	EShaderPlatform const ShaderPlatform = Material->GetShaderPlatform();

	STAT(double TotalTime = FPlatformTime::Seconds());
	STAT(double TranslationOnlyTime = 0.0);
	STAT(double DDCRequestSerializeTime = 0.0);

	// Validation mode output differs from a normal translation under the same key.
	bool const bDisableDDC = Params.bForceDisableTranslationDDC || Params.bValidationMode || !IsMIRTranslationDDCAllowed(*Material);

	// Diagnostic translation logging, gated by the same flag as the legacy translator (HLSLMaterialTranslator.cpp:1188).
	static bool const bVerbose = FParse::Param(FCommandLine::Get(), TEXT("verbosematerialtranslation"));

	FIoHash const DDCKeyHash = FindOrComputeMIRTranslationDDCKeyHash(*Material, *Params.ShaderMapId);

	if (bVerbose)
	{
		UE_LOGF(LogMaterial, Display, "[MIR-DDC] TranslateMaterialToHLSL_MIR ENTER material=%ls bDisableDDC=%d MIR_DDCKeyHash=%ls",
			*MaterialInterface->GetName(), bDisableDDC ? 1 : 0, *LexToString(DDCKeyHash));
	}

	// Shared finalization: resolves the material template using ShaderStringParameters and registers Material.ush.
	// Runs on both DDC hit and miss because the template hash is part of the DDC key, so the resolved output
	// is deterministic given (ShaderStringParameters, template). Done after either branch fills the map.
	auto FinalizeShaderCode = [&](TMap<FString, FString>& ShaderStringParameters)
	{
		int32 LineNumber;
		FStringTemplateResolver Resolver = FMaterialSourceTemplate::Get().BeginResolve(ShaderPlatform, &LineNumber);
		ShaderStringParameters.Add({ TEXT("line_number"), FString::Printf(TEXT("%u"), LineNumber) });
		Resolver.SetParameterMap(&ShaderStringParameters);

		FString MaterialShaderCode = Resolver.Finalize();
		if (Params.TargetInsights)
		{
			EmitDebugInfoComment(*Params.TargetInsights, MaterialShaderCode);
			Params.TargetInsights->New_ShaderStringParameters = ShaderStringParameters;
		}
		OutMaterialEnvironment->IncludeVirtualPathToContentsMap.Add(TEXT("/Engine/Generated/Material.ush"), MoveTemp(MaterialShaderCode));
	};

	// ----- DDC GET -----
	if (!bDisableDDC)
	{
		FMaterialCompilationOutput DDCCompilationOutput;
		TMap<FString, FString> DDCShaderStringParameters;
		FShaderCompilerEnvironment DDCEnvironment;
		bool bPrefetched = false;
		double DeserializeSeconds = 0.0;

		const bool bDDCHit = GetMIRTranslationFromDDC(DDCKeyHash, *Material, Params.TargetPlatform, DDCCompilationOutput, DDCShaderStringParameters, DDCEnvironment, bPrefetched, DeserializeSeconds);
		STAT(DDCRequestSerializeTime = DeserializeSeconds);

		if (bVerbose)
		{
			UE_LOGF(LogMaterial, Display, "[MIR-DDC] MIR DDC %s%s for %ls", bDDCHit ? "HIT" : "MISS", bPrefetched ? " (prefetched)" : "", *MaterialInterface->GetName());
		}

		if (bDDCHit)
		{
			bOutWasCacheHit = true;
			OutCompilationOutput = MoveTemp(DDCCompilationOutput);
			OutMaterialEnvironment = new FSharedShaderCompilerEnvironment();
			OutMaterialEnvironment->TargetPlatform = Params.TargetPlatform;
			OutMaterialEnvironment->Merge(DDCEnvironment);
			FinalizeShaderCode(DDCShaderStringParameters);
#if STATS
			GShaderCompilerStats->IncrementMaterialCacheHit();
			TotalTime = FPlatformTime::Seconds() - TotalTime;
			GShaderCompilerStats->IncrementMaterialTranslated(TotalTime, 0.0, DDCRequestSerializeTime);
			INC_FLOAT_STAT_BY(STAT_ShaderCompiling_HLSLTranslation, (float)TotalTime);
#endif
			return true;
		}
	}

	// ----- DDC MISS: full MIR translation -----
	STAT(double const TranslationOnlyStart = FPlatformTime::Seconds());

	// Build MIR first. OutCompilationOutput and error arrays are populated by TranslateMaterialToMIR before we touch HLSL.
	MIR::FModule Module;
	if (!TranslateMaterialToMIR(Params, Module, OutCompilationOutput))
	{
		return false;
	}

	// Allocate the environment before translation so the HLSL translator can write platform defines and texture bindings into it.
	OutMaterialEnvironment = new FSharedShaderCompilerEnvironment(Params.Material->GetDebugGroupName());

	// Keyed HLSL snippets produced by translation, substituted into the material template to produce the final source.
	TMap<FString, FString> ShaderStringParameters;

	// Converts MIR instructions to HLSL snippets and writes platform-specific defines into OutMaterialEnvironment.
	FMaterialIRToHLSLTranslation Translation{
		.Module = &Module,
		.Material = Material,
		.StaticParameters = Params.StaticParameters,
		.TargetPlatform = Params.TargetPlatform,
		// LWC usage stats are stored to OutCompilationOutput, rather than the module's own output, as TranslateMaterialToMIR already
		// copied the latter out above, and this copy is the one serialized to DDC and read back by the material stats grid.
		.LWCUsageOutput = &OutCompilationOutput,
	};
	Translation.Run(ShaderStringParameters, *OutMaterialEnvironment);

	STAT(TranslationOnlyTime = FPlatformTime::Seconds() - TranslationOnlyStart);

	// ----- DDC PUT -----
	if (!bDisableDDC)
	{
		PutMIRTranslationToDDC(DDCKeyHash, *Material, OutCompilationOutput, ShaderStringParameters, *OutMaterialEnvironment);
	}

	// LineNumber is where material code starts in the template, needed to remap shader compiler error line numbers back to the source.
	FinalizeShaderCode(ShaderStringParameters);

#if STATS
	TotalTime = FPlatformTime::Seconds() - TotalTime;
	GShaderCompilerStats->IncrementMaterialTranslated(TotalTime, TranslationOnlyTime, 0.0);
	INC_FLOAT_STAT_BY(STAT_ShaderCompiling_HLSLTranslation, (float)TotalTime);
#endif

	return true;
}

#endif // WITH_EDITOR
