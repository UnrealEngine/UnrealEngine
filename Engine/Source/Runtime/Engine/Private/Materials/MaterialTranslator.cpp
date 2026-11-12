// Copyright Epic Games, Inc. All Rights Reserved.
#include "MaterialTranslator.h"
#include "MaterialSharedPrivate.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "ComponentRecreateRenderStateContext.h"

#if WITH_EDITOR

#include "CoreGlobals.h"
#include "ShaderPlatformConfig.h"
#include "MaterialCachedData.h"
#include "MaterialCompiler.h"
#include "MaterialShader.h"
#include "MaterialShaderType.h"
#include "MaterialSourceTemplate.h"
#include "MaterialTranslatorDDC.h"
#include "Materials/HLSLMaterialTranslator.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInsights.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MIRToHLSLTranslator.h"
#include "Materials/MIR/MIRDebug.h"
#include "Materials/MIR/MIRMetadataBuilder.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRModuleGeneration.h"
#include "Materials/MIR/MIRUserData.h"
#include "Materials/MIR/MIREmitter.h"
#include "Materials/MaterialToMIR.h"
#include "Materials/MaterialToMIRVirtualTexture.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "RenderUtils.h"
#include "ShaderCompiler.h"
#include "UObject/Package.h"

#endif

ENGINE_API extern bool bEnableRestrictiveMaterialMode;

static TAutoConsoleVariable<int32> CVarUsingUseNewMaterialTranslatorPrototype(
	TEXT("r.Material.Translator.EnableNew"),
	0,
	TEXT("Controls whether to enable the new material translator prototype (WIP).\n")
	TEXT(" 0: Fully disabled\n")
	TEXT(" 1: Defaults to off unless overridden by material\n")
	TEXT(" 2: Defaults to on unless overridden by material"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarNewMaterialTranslatorUI(
	TEXT("r.Material.Translator.EnableNewUI"),
	0,
	TEXT("Controls visibility of the new material translator authoring UI.\n")
	TEXT(" 0: Hide the opt-in toggle and palette nodes (default)\n")
	TEXT(" 1: Show so a material can opt in to the new translator"),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarValidateLegacyTranslatorCompatibility(
	TEXT("r.Material.Translator.EnableLegacyValidation"),
	0,
	TEXT("When enabled, the editor translates a material with the legacy translator before the new one,\n")
	TEXT("and fails the translation with legacy's own errors if legacy rejects it.\n")
	TEXT(" 0: Disabled\n")
	TEXT(" 1: Only for data validation, material editor previews, and materials with unsaved edits\n")
	TEXT(" 2: For every editor translation\n")
	TEXT(" 3: For every editor and cook translations"),
	ECVF_Default);

bool UE::MaterialInterface::Private::ShouldUseNewTranslator(bool bOverridden, bool bIsEnabled)
{
	const int32 Mode = CVarUsingUseNewMaterialTranslatorPrototype.GetValueOnAnyThread();
	if (Mode == 0)
	{
		return false;
	}
	return bOverridden ? bIsEnabled : (Mode == 2);
}

#if WITH_EDITOR

static TAutoConsoleVariable<bool> CVarMaterialIREnableDumpIRGraph(
	TEXT("r.Material.Translator.EnableDumpIRGraph"),
	false,
	TEXT("If true, the material IR translator emits a self-contained interactive HTML use-graph ")
	TEXT("visualization to '{SavedDir}/Materials/IRDumpUseGraph.html' every time a material is built."),
	ECVF_RenderThreadSafe);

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

// Selects the Substrate data the base pass exports for material baking and Lightmass, matching what FExportMaterialProxy
// and FLightmassMaterialProxy request from the legacy translator.
static void GetSubstrateMaterialExport(EMaterialShaderMapUsage::Type Usage, const UMaterialInterface& MaterialInterface, ESubstrateMaterialExport& OutType, ESubstrateMaterialExportContext& OutContext, uint8& OutLegacyBlendMode)
{
	OutType = SME_None;
	OutContext = SMEC_Opaque;
	OutLegacyBlendMode = BLEND_Opaque;

	switch (Usage)
	{
		case EMaterialShaderMapUsage::MaterialExportEmissive:			OutType = SME_Emissive; return;
		case EMaterialShaderMapUsage::MaterialExportBaseColor:			OutType = SME_BaseColor; return;
		case EMaterialShaderMapUsage::MaterialExportSpecular:			OutType = SME_Specular; return;
		case EMaterialShaderMapUsage::MaterialExportRoughness:			OutType = SME_Roughness; return;
		case EMaterialShaderMapUsage::MaterialExportAnisotropy:			OutType = SME_Anisotropy; return;
		case EMaterialShaderMapUsage::MaterialExportMetallic:			OutType = SME_Metallic; return;
		case EMaterialShaderMapUsage::MaterialExportOpacity:			OutType = SME_Opacity; return;
		case EMaterialShaderMapUsage::MaterialExportOpacityMask:		OutType = SME_OpacityMask; return;
		case EMaterialShaderMapUsage::MaterialExportClearCoat:			OutType = SME_CustomData0; return;
		case EMaterialShaderMapUsage::MaterialExportClearCoatRoughness:	OutType = SME_CustomData1; return;
		case EMaterialShaderMapUsage::MaterialExportSubSurfaceColor:	OutType = SME_SubsurfaceColor; return;
		case EMaterialShaderMapUsage::MaterialExportNormal:				OutType = SME_Normal; return;
		case EMaterialShaderMapUsage::MaterialExportTangent:			OutType = SME_Tangent; return;
		case EMaterialShaderMapUsage::MaterialExportShadingModel:		OutType = SME_ShadingModel; return;
		default: break;
	}

	// Lightmass only exports Substrate data from materials with their front material connected, the others go
	// through the legacy root node properties.
	const UMaterial* Material = MaterialInterface.GetMaterial();
	if (!Substrate::IsSubstrateEnabled() || !Material || !Material->HasSubstrateFrontMaterialConnected())
	{
		return;
	}

	switch (Usage)
	{
		case EMaterialShaderMapUsage::LightmassExportDiffuse:	OutType = SME_BaseColorPostCoverage; break;
		case EMaterialShaderMapUsage::LightmassExportNormal:	OutType = SME_Normal; break;
		case EMaterialShaderMapUsage::LightmassExportOpacity:	OutType = SME_Transmittance; break;
		case EMaterialShaderMapUsage::LightmassExportEmissive:	OutType = SME_Emissive; break;
		default: return;
	}
	OutContext = IsOpaqueOrMaskedBlendMode(MaterialInterface) ? SMEC_Opaque : SMEC_Translucent;
	OutLegacyBlendMode = static_cast<uint8>(MaterialInterface.GetBlendMode());
}

bool TranslateMaterialToMIR(const FTranslateMaterialParams& Params, MIR::FModule& OutModule, FMaterialCompilationOutput& OutCompilationOutput)
{
	if (Params.OutCompileErrors) { Params.OutCompileErrors->Empty(); }
	if (Params.OutErrorExpressions) { Params.OutErrorExpressions->Empty(); }

	UMaterialInterface* MaterialInterface = Params.Material->GetMaterialInterface();

	// Gather the custom output expressions from the material.
	TArray<UMaterialExpressionCustomOutput*> CustomOutputExpressions;
	Params.Material->GatherCustomOutputExpressions(CustomOutputExpressions);

	// State shared by both halves of module generation: BuildModuleGraph populates it while building the
	// graph, AnalyzeModule reads it back while analyzing it.
	FMemStackBase SharedAllocator;
	MIR::FUserData UserData { SharedAllocator };
	MIR::FMetadataBuilder MetadataBuilder;
	OutModule.Empty();
	MIR::FEmitter Emitter{ OutModule };
	Substrate::FSubstrateTranslatorData SubstrateTranslatorData;

	MaterialToMIR::DeclareMaterialAttributesAggregate(Emitter);

	// Executed immediately after the material expression is built into the MIR graph.
	auto PostBuildCallback = [&OutModule](MIR::FEmitter& PostBuildEmitter)
	{
		MaterialToMIR::VirtualTexture::PostBuild(PostBuildEmitter, OutModule);
	};

	const MIR::FMaterialSettings MaterialSettings = {
		.BlendMode = Params.Material->GetBlendMode(),
		.MaterialDomain = Params.Material->GetMaterialDomain(),
		.ShadingModels = Params.Material->GetShadingModels(),
		.bIsShadingModelFromMaterialExpression = Params.Material->IsShadingModelFromMaterialExpression(),
		.bBakeNormalsToTangentSpace = Params.Material->ShouldBakeNormalsToTangentSpace(),
	};

	MIR::FBuildModuleParams BuildParams = {
		.Emitter = &Emitter,
		.MaterialInterface = MaterialInterface,
		.ShaderPlatform = Params.Material->GetShaderPlatform(),
		.TargetPlatform = Params.TargetPlatform,
		.FeatureLevel = Params.FeatureLevel,
		.QualityLevel = Params.QualityLevel,
		.MaterialSettings = MaterialSettings,
		.StaticParameters = Params.StaticParameters,
		.ShaderMapId = Params.ShaderMapId,
		.TargetInsights = Params.TargetInsights,
		.PreviewExpression = Params.PreviewExpression,
		.PreviewOutputIndex = Params.PreviewOutputIndex,
		.bPreviewLinear = Params.bPreviewLinear,
		.Profile = MaterialInterface->GetTranslatorProfile(),
		.bIsPreviewMaterial = Params.Material->IsPreview(),
		.bDefaultParametersHalf = MaterialInterface->GetMaterial() != nullptr && MaterialInterface->GetMaterial()->FloatPrecisionMode == EMaterialFloatPrecisionMode::MFPM_Half_WithShaderParameters,
		.bValidationMode = Params.bValidationMode,
		.bBreakLoopsPerOutput = MaterialInterface->GetTranslatorProfile() == EMaterialTranslatorProfile::Compatibility,
		.CustomOutputExpressions = MoveTemp(CustomOutputExpressions),
		.Temporary_PostBuildCallback = PostBuildCallback,
		.MetadataBuilder = &MetadataBuilder,
		.SubstrateTranslatorData = &SubstrateTranslatorData,
		.UserData = &UserData,
	};

	// Errors produced by either half end up in OutModule and are forwarded to the Out* arrays above; the caller sees false and inspects them.
	auto ForwardModuleErrors = [&Params, &OutModule]
	{
		OutModule.SortErrors();
		for (const MIR::FModule::FError& Error : OutModule.GetErrors())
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
				Params.OutCompileErrors->Push(Error.Message);
			}
		}
	};

	// Build the IR graph implementing the material.
	if (!MIR::BuildModuleGraph(BuildParams))
	{
		ForwardModuleErrors();
		return false;
	}

	// The graph is now complete enough to visualize. Dump it on scope exit so we always get the
	// visualization regardless of whether the analysis below succeeds or fails.
	ON_SCOPE_EXIT
	{
		if (CVarMaterialIREnableDumpIRGraph.GetValueOnAnyThread())
		{
			MIR::DebugDumpIRUseGraph(MaterialInterface->GetFullName(), OutModule);
		}
	};

	ESubstrateMaterialExport SubstrateMaterialExportType;
	ESubstrateMaterialExportContext SubstrateMaterialExportContext;
	uint8 SubstrateMaterialExportLegacyBlendMode;
	GetSubstrateMaterialExport(Params.ShaderMapId ? Params.ShaderMapId->Usage : EMaterialShaderMapUsage::Default, *MaterialInterface, SubstrateMaterialExportType, SubstrateMaterialExportContext, SubstrateMaterialExportLegacyBlendMode);

	MIR::FAnalyzeModuleParams AnalyzeParams = {
		.MaterialInterface = MaterialInterface,
		.MaterialSettings = MaterialSettings,
		.MetadataBuilder = &MetadataBuilder,
		.SubstrateTranslatorData = &SubstrateTranslatorData,
		.BuildUserData = &UserData,
		.TargetInsights = Params.TargetInsights,
		.bDefaultParametersHalf = BuildParams.bDefaultParametersHalf,
		.SubstrateMaterialExportType = SubstrateMaterialExportType,
		.SubstrateMaterialExportContext = SubstrateMaterialExportContext,
		.SubstrateMaterialExportLegacyBlendMode = SubstrateMaterialExportLegacyBlendMode,
		.bAllowPixelDepthOffset = Params.bAllowPixelDepthOffset,
		.bIsMaterialGraphNodePreview = Params.PreviewExpression != nullptr,
		.NumVertexInterpolatorSlotsPerPage = FMaterialIRToHLSLTranslation::NumVertexInterpolatorSlotsPerPage,
		.MaxNumVertexInterpolatorPages = FMaterialIRToHLSLTranslation::MaxNumVertexInterpolatorPages,
		.MaxLoopIterations = (int32)FShaderPlatformConfig::GetMaxMaterialLoopIterations(BuildParams.ShaderPlatform),
	};

	// Analyze the graph: it is crawled backwards from the output instructions of each entry point to let
	// each live value analyze itself, then the module is completed with everything the analysis result
	// feeds: the compilation output, the environment defines and the ordered instruction lists a backend
	// can lower.
	if (!MIR::AnalyzeModule(AnalyzeParams, OutModule))
	{
		ForwardModuleErrors();
		return false;
	}

	// Record virtual texture feedback and lookup counts from the analyzed graph.
	MaterialToMIR::VirtualTexture::PostAnalysis(OutModule);

	OutCompilationOutput = OutModule.GetCompilationOutput();
	return true;
}

static bool TranslateMaterialToHLSL_Legacy(const FTranslateMaterialParams& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment, bool& bOutWasCacheHit);
static bool TranslateMaterialToHLSL_MIR(FTranslateMaterialParams const& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment, bool& bOutWasCacheHit);

static TAutoConsoleVariable<float> CVarMaterialTranslationTimeDisplayThreshold(
	TEXT("r.Material.TranslationTimeDisplayThreshold"),
	1.0f,
	TEXT("Time in seconds at or above which a material translation is logged at Display verbosity. Faster translations are logged at Verbose verbosity instead. Translations that failed or were served from the DDC are not logged."));

void RecacheAllMaterialsForTranslatorChange()
{
	check(IsInGameThread());
	FGlobalComponentRecreateRenderStateContext Recreate;
	UMaterial::AllMaterialsCacheResourceShadersForRendering();
	UMaterialInstance::AllMaterialsCacheResourceShadersForRendering();
}

static void OnNewMaterialTranslatorCVarChanged()
{
	static TOptional<int32> PreviousMode;
	const int32 CurrentMode = CVarUsingUseNewMaterialTranslatorPrototype.GetValueOnGameThread();
	if (PreviousMode.Get(CurrentMode) != CurrentMode)
	{
		RecacheAllMaterialsForTranslatorChange();
	}
	PreviousMode = CurrentMode;
}

static FAutoConsoleVariableSink CNewMaterialTranslatorSink(FConsoleCommandDelegate::CreateStatic(&OnNewMaterialTranslatorCVarChanged));

// Whether the material, any parent in its instance chain, or any function it uses has unsaved edits.
static bool HasUnsavedEdits(UMaterialInterface const* InMaterialInterface)
{
	if (InMaterialInterface == nullptr)
	{
		return false;
	}

	for (UMaterialInterface const* Current = InMaterialInterface; Current != nullptr; )
	{
		if (Current->GetPackage()->IsDirty())
		{
			return true;
		}

		UMaterialInstance const* Instance = Cast<UMaterialInstance>(Current);
		Current = Instance != nullptr ? Instance->Parent.Get() : nullptr;
	}

	// Covers nested functions and material layer and blend functions.
	for (FMaterialFunctionInfo const& FunctionInfo : InMaterialInterface->GetCachedExpressionData().FunctionInfos)
	{
		if (FunctionInfo.Function != nullptr && FunctionInfo.Function->GetPackage()->IsDirty())
		{
			return true;
		}
	}

	return false;
}

// Whether translation should be preceded by a legacy compatibility pass.
static bool ShouldRunLegacyCompatibilityValidation(FTranslateMaterialParams const& Params)
{
	const int32 Mode = CVarValidateLegacyTranslatorCompatibility.GetValueOnAnyThread();
	if (Mode == 0)
	{
		return false;
	}

	// Below level 3 the pass is only an authoring time guard, so cook skips it.
	if ((Params.TargetPlatform != nullptr || IsRunningCookCommandlet()) && Mode < 3)
	{
		return false;
	}

	// Node thumbnails translate one expression at a time and would multiply the pass per node.
	if (Params.PreviewExpression != nullptr)
	{
		return false;
	}

	// The stats panel retranslates a graph the editing resource already validated.
	if (Params.Material->IsUsedForMaterialStats())
	{
		return false;
	}

	// A non-default usage is a derived operation (bake, lightmass export, custom output query) on an already-authored material.
	if (Params.ShaderMapId->Usage != EMaterialShaderMapUsage::Default)
	{
		return false;
	}

	// Data validation sees saved, clean packages (save validation runs after the save, submit validation in a fresh process).
	if (Params.bForceLegacyCompatibilityValidation || Mode >= 2)
	{
		return true;
	}

	// Material and function editor previews live in the transient package so are never dirty, but they are what the artist is editing.
	if (Params.Material->IsPreview())
	{
		return true;
	}

	// Errors only need surfacing while authoring, an unedited asset was validated when it was saved.
	// Gating on unsaved edits keeps the pass out of editor startup, PostLoad, bulk recompiles and platform preview switches.
	UMaterialInterface const* MaterialInterface = Params.Material->GetMaterialInterface();
	if (MaterialInterface == nullptr)
	{
		return false;
	}

	// Package and instance chain reads are game thread only. Translations elsewhere keep the unconditional behaviour.
	if (!ensureMsgf(IsInGameThread(), TEXT("Legacy compatibility validation expects game thread translation.")))
	{
		return true;
	}

	return HasUnsavedEdits(MaterialInterface);
}

// Translates with the legacy translator purely to discover whether it accepts this material.
// Returns true when legacy succeeded.
// Note on errors: the legacy translator does not honour Params.OutCompileErrors. It writes
// FMaterial::CompileErrors and FMaterial::ErrorExpressions directly and clears both at the start of
// Translate, so on failure they have to be mirrored.
static bool RunLegacyCompatibilityValidation(FTranslateMaterialParams const& Params)
{
	// Copy the id with the flag cleared and the forced-dynamic switches restored, so the legacy DDC key matches the key a
	// real legacy translation of this resource would produce and the pass can hit entries already populated by legacy mode runs.
	FMaterialShaderMapId LegacyShaderMapId = *Params.ShaderMapId;
	LegacyShaderMapId.bUsingNewHLSLGenerator = false;
	UMaterial::RestoreForcedDynamicStaticSwitches(LegacyShaderMapId, *Params.StaticParameters);

	// TargetInsights is nulled so the pass cannot clobber the MIR insights payload the material editor reads.
	FTranslateMaterialParams LegacyParams = Params;
	LegacyParams.ShaderMapId = &LegacyShaderMapId;
	LegacyParams.TargetInsights = nullptr;

	FMaterialCompilationOutput DiscardedOutput;
	TRefCountPtr<FSharedShaderCompilerEnvironment> DiscardedEnvironment;
	bool bDiscardedCacheHit = false;

	double const ValidationStartTime = FPlatformTime::Seconds();
	bool const bLegacyAccepted = TranslateMaterialToHLSL_Legacy(LegacyParams, DiscardedOutput, DiscardedEnvironment, bDiscardedCacheHit);
	double const ValidationTime = FPlatformTime::Seconds() - ValidationStartTime;

	// The sampler estimates are verbose logged to help when calibrating r.Material.Translator.MIRSamplerEstimateBias.
	UE_LOGF(LogMaterial, Verbose, "Material '%ls' legacy compatibility validation took %.3f seconds (accepted=%d, cacheHit=%d, estimatedSamplersVS=%u, estimatedSamplersPS=%u).",
		*Params.Material->GetMaterialInterface()->GetFullName(), ValidationTime, bLegacyAccepted ? 1 : 0, bDiscardedCacheHit ? 1 : 0,
		DiscardedOutput.EstimatedNumTextureSamplesVS, DiscardedOutput.EstimatedNumTextureSamplesPS);

	if (!bLegacyAccepted)
	{
		UE_LOGF(LogMaterial, Display, "Material '%ls' was rejected by the legacy translator, so its legacy errors are reported and the new translator is not run, because r.Material.Translator.EnableLegacyValidation is enabled.",
			*Params.Material->GetMaterialInterface()->GetFullName());
	}

	return bLegacyAccepted;
}

void CacheMaterialsForBulkRecompile(int32 NumOwners, int32 NumLeadingOwners, TFunctionRef<void(int32 OwnerIndex)> BeginOwner, TFunctionRef<void(int32 OwnerIndex)> FinishOwner)
{
	check(IsInGameThread());
	CacheWithMaterialTranslationPrefetch(NumOwners, NumLeadingOwners, BeginOwner, FinishOwner);
}

bool TranslateMaterialToHLSL(const FTranslateMaterialParams& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment)
{
	const bool bUseNew = Params.ShaderMapId->bUsingNewHLSLGenerator;
	const int32 CvarMode = CVarUsingUseNewMaterialTranslatorPrototype.GetValueOnGameThread();

	// Diagnostic translation logging, gated by the same flag as the legacy translator (HLSLMaterialTranslator.cpp:1188).
	static bool const bVerbose = FParse::Param(FCommandLine::Get(), TEXT("verbosematerialtranslation"));
	if (bVerbose && bUseNew && CvarMode == 1)
	{
		UE_LOGF(LogMaterial, Display, "Overriding default material translator to use MIR for '%ls'.", *Params.Material->GetMaterialInterface()->GetFullName());
	}
	else if (bVerbose && !bUseNew && CvarMode == 2)
	{
		UE_LOGF(LogMaterial, Display, "Overriding default material translator to use legacy for '%ls'.", *Params.Material->GetMaterialInterface()->GetFullName());
	}

	// Legacy compatibility gate. Runs above the MIR DDC lookup deliberately.
	if (bUseNew && ShouldRunLegacyCompatibilityValidation(Params))
	{
		if (!RunLegacyCompatibilityValidation(Params))
		{
			if (Params.OutCompileErrors && Params.OutCompileErrors != &Params.Material->GetCompileErrorsMutable())
			{
				*Params.OutCompileErrors = Params.Material->GetCompileErrors();
			}
			if (Params.OutErrorExpressions && Params.OutErrorExpressions != &Params.Material->GetErrorExpressionsMutable())
			{
				*Params.OutErrorExpressions = ObjectPtrWrap(Params.Material->GetErrorExpressions());
			}
			return false;
		}
	}

	// Time the whole call so both translator paths are covered by a single measurement, including any setup cost
	// paid to reach a translation.
	const double TranslateStartTime = FPlatformTime::Seconds();

	bool bWasCacheHit = false;
	const bool bResult = bUseNew
		? TranslateMaterialToHLSL_MIR(Params, OutCompilationOutput, OutMaterialEnvironment, bWasCacheHit)
		: TranslateMaterialToHLSL_Legacy(Params, OutCompilationOutput, OutMaterialEnvironment, bWasCacheHit);

	const double TranslationTime = FPlatformTime::Seconds() - TranslateStartTime;

	// Report elapsed wall time for the call whenever a translation succeeded and its results were not populated from the
	// DDC. Slow ones surface at Display so they appear without extra logging config, the rest at Verbose.
	if (bResult && !bWasCacheHit)
	{
		if (TranslationTime >= CVarMaterialTranslationTimeDisplayThreshold.GetValueOnAnyThread())
		{
			UE_LOGF(LogMaterial, Display, "Material '%ls' %ls translation took %.3f seconds.", *Params.Material->GetMaterialInterface()->GetFullName(), bUseNew ? TEXT("MIR") : TEXT("legacy"), TranslationTime);
		}
		else
		{
			UE_LOGF(LogMaterial, Verbose, "Material '%ls' %ls translation took %.3f seconds.", *Params.Material->GetMaterialInterface()->GetFullName(), bUseNew ? TEXT("MIR") : TEXT("legacy"), TranslationTime);
		}
	}

	return bResult;
}

// Drives the legacy HLSL translator for materials that do not use the MIR path.
// FHLSLMaterialTranslator is single-use: after Translate() returns RetryWithoutDDC we
// placement-new a fresh instance on the same storage to avoid a heap allocation.
static bool TranslateMaterialToHLSL_Legacy(const FTranslateMaterialParams& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment, bool& bOutWasCacheHit)
{
	const FMaterialShaderMapId& ShaderMapId = *Params.ShaderMapId;
	FUtf8String DDCKeyString = GetMaterialShaderMapKeyString(ShaderMapId, FConservativeShaderParameters(Params.Material), Params.Material->GetShaderPlatform(), false);
	// The DDC key does not encode validation mode and validation mode translation forces DDC off.
	const bool bDisableDDC = Params.bForceDisableTranslationDDC || Params.bValidationMode;

	FHLSLMaterialTranslator Translator(Params.Material, OutCompilationOutput, *Params.StaticParameters, Params.Material->GetShaderPlatform(), Params.Material->GetQualityLevel(), ShaderMapId.FeatureLevel, Params.TargetPlatform, &ShaderMapId.SubstrateCompilationConfig, DDCKeyString);
	Translator.EnableValidationMode(Params.bValidationMode);
	EHLSLMaterialTranslatorResult Result = Translator.Translate(bDisableDDC);

	if (Result == EHLSLMaterialTranslatorResult::RetryWithoutDDC)
	{
		OutCompilationOutput = {};
		Translator.~FHLSLMaterialTranslator();
		new (&Translator) FHLSLMaterialTranslator(Params.Material, OutCompilationOutput, *Params.StaticParameters, Params.Material->GetShaderPlatform(), Params.Material->GetQualityLevel(), ShaderMapId.FeatureLevel, Params.TargetPlatform, &ShaderMapId.SubstrateCompilationConfig, DDCKeyString);
		Translator.EnableValidationMode(Params.bValidationMode);
		Result = Translator.Translate(true);
	}

	// Reflects the attempt that produced the results: a RetryWithoutDDC re-run forces DDC off, so this is false whenever
	// the material was translated.
	bOutWasCacheHit = Translator.WasResultRetrievedFromDDC();

	if (Result != EHLSLMaterialTranslatorResult::Success)
	{
		return false;
	}

	OutMaterialEnvironment = new FSharedShaderCompilerEnvironment(Params.Material->GetDebugGroupName());
	OutMaterialEnvironment->TargetPlatform = Params.TargetPlatform;
	Translator.GetMaterialEnvironment(Params.Material->GetShaderPlatform(), *OutMaterialEnvironment);

	// Register under the virtual path that .usf shaders #include; the exact path is hardcoded in the base shader files.
	FString MaterialShaderCode = Translator.GetMaterialShaderCode();
	OutMaterialEnvironment->IncludeVirtualPathToContentsMap.Add(TEXT("/Engine/Generated/Material.ush"), MoveTemp(MaterialShaderCode));

	return true;
}

// Drives the MIR translation path: builds the MIR module, lowers it to HLSL snippets,
// resolves them into the material template, and registers the result for shader compilation.
static bool TranslateMaterialToHLSL_MIR(FTranslateMaterialParams const& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment, bool& bOutWasCacheHit)
{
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
