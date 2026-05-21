// Copyright Epic Games, Inc. All Rights Reserved.
#include "MaterialTranslator.h"
#include "MaterialSharedPrivate.h"
#include "Materials/Material.h"

#if WITH_EDITOR

#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRModuleBuilder.h"
#include "Materials/MIRToHLSLTranslator.h"
#include "MaterialSourceTemplate.h"
#include "Materials/MaterialInsights.h"
#include "Materials/MaterialInterface.h"
#include "Materials/HLSLMaterialTranslator.h"
#include "MaterialShaderType.h"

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

bool UE::MaterialInterface::Private::ShouldUseNewTranslator(bool bOverridden, bool bIsEnabled)
{
	const int32 Mode = CVarUsingUseNewMaterialTranslatorPrototype.GetValueOnAnyThread();
	if (bEnableRestrictiveMaterialMode || Mode == 0)
	{
		return false;
	}
	return bOverridden ? bIsEnabled : (Mode == 2);
}

static void OnNewMaterialTranslatorCVarChanged()
{
	static TOptional<int32> PreviousMode;
	const int32 CurrentMode = CVarUsingUseNewMaterialTranslatorPrototype.GetValueOnGameThread();
	if (PreviousMode.Get(CurrentMode) != CurrentMode)
	{
		UMaterial::AllMaterialsCacheResourceShadersForRendering();
	}
	PreviousMode = CurrentMode;
}

static FAutoConsoleVariableSink CNewMaterialTranslatorSink(FConsoleCommandDelegate::CreateStatic(&OnNewMaterialTranslatorCVarChanged));

#if WITH_EDITOR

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

bool TranslateMaterialToMIR(const FTranslateMaterialParams& Params, MIR::FModule& OutModule, FMaterialCompilationOutput& OutCompilationOutput)
{
	if (Params.OutCompileErrors) { Params.OutCompileErrors->Empty(); }
	if (Params.OutErrorExpressions) { Params.OutErrorExpressions->Empty(); }

	UMaterialInterface* MaterialInterface = Params.Material->GetMaterialInterface();

	MIR::FModuleBuildParams BuildParams = {
		.MaterialInterface = MaterialInterface,
		.ShaderPlatform = Params.Material->GetShaderPlatform(),
		.TargetPlatform = Params.TargetPlatform,
		.FeatureLevel = Params.FeatureLevel,
		.QualityLevel = Params.QualityLevel,
		.BlendMode = Params.Material->GetBlendMode(),
		.StaticParameters = Params.StaticParameters,
		.PreviewExpression = Params.PreviewExpression,
		.Profile = MaterialInterface->GetTranslatorProfile(),
		.bDefaultParametersHalf = MaterialInterface->GetMaterial() != nullptr && MaterialInterface->GetMaterial()->FloatPrecisionMode == EMaterialFloatPrecisionMode::MFPM_Half_WithShaderParameters
	};

	BuildParams.TargetInsights = Params.TargetInsights;

	// Errors produced here end up in OutModule and are forwarded to the Out* arrays above; the caller sees false and inspects them.
	MIR::FModuleBuilder Builder { BuildParams };
	if (!Builder.Build(&OutModule))
	{
		for (const MIR::FModule::FError& Error : OutModule.GetErrors())
		{
			if (Params.OutErrorExpressions)
			{
				Params.OutErrorExpressions->Push(Error.Expression);
			}
			if (Params.OutCompileErrors)
			{
				Params.OutCompileErrors->Push(Error.Message);
			}
		}
		return false;
	}

	OutCompilationOutput = OutModule.GetCompilationOutput();
	return true;
}

static bool TranslateMaterialToHLSL_Legacy(const FTranslateMaterialParams& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment);

bool TranslateMaterialToHLSL(const FTranslateMaterialParams& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment)
{
	const bool bUseNew = Params.ShaderMapId->bUsingNewHLSLGenerator && !bEnableRestrictiveMaterialMode;
	const int32 CvarMode = CVarUsingUseNewMaterialTranslatorPrototype.GetValueOnGameThread();
	if (bUseNew && CvarMode == 1)
	{
		UE_LOGF(LogMaterial, Display, "Overriding default material translator to use MIR for '%ls'.", *Params.Material->GetMaterialInterface()->GetFullName());
	}
	else if (!bUseNew && CvarMode == 2)
	{
		UE_LOGF(LogMaterial, Display, "Overriding default material translator to use legacy for '%ls'.", *Params.Material->GetMaterialInterface()->GetFullName());
	}

	// If using the old translator early out.
	if (!bUseNew)
	{
		return TranslateMaterialToHLSL_Legacy(Params, OutCompilationOutput, OutMaterialEnvironment);
	}

	// Build MIR first; OutCompilationOutput and error arrays are populated by TranslateMaterialToMIR before we touch HLSL.
	MIR::FModule Module;
	if (!TranslateMaterialToMIR(Params, Module, OutCompilationOutput))
	{
		return false;
	}

	// Allocate the environment before translation so the HLSL translator can write platform defines and texture bindings into it.
	OutMaterialEnvironment = new FSharedShaderCompilerEnvironment();

	// Keyed HLSL snippets produced by translation; substituted into the material template to produce the final source.
	TMap<FString, FString> ShaderStringParameters;

	// Converts MIR instructions to HLSL snippets and writes platform-specific defines into OutMaterialEnvironment.
	FMaterialIRToHLSLTranslation Translation{
		.Module = &Module,
		.Material = Params.Material,
		.StaticParameters = Params.StaticParameters,
		.TargetPlatform = Params.TargetPlatform,
	};

	Translation.Run(ShaderStringParameters, *OutMaterialEnvironment);

	// LineNumber is where material code starts in the template, needed to remap shader compiler error line numbers back to the source.
	int32 LineNumber;
	FStringTemplateResolver Resolver = FMaterialSourceTemplate::Get().BeginResolve(Params.Material->GetShaderPlatform(), &LineNumber);
	ShaderStringParameters.Add({TEXT("line_number"), FString::Printf(TEXT("%u"), LineNumber)});
	Resolver.SetParameterMap(&ShaderStringParameters);

	// Finalize substitutes all template slots and returns the complete shader source; append debug info before registering it.
	FString MaterialShaderCode = Resolver.Finalize();
	if (Params.TargetInsights)
	{
		EmitDebugInfoComment(*Params.TargetInsights, MaterialShaderCode);
		Params.TargetInsights->New_ShaderStringParameters = ShaderStringParameters;
	}

	// Register under the virtual path that .usf shaders #include; the exact path is hardcoded in the base shader files.
	OutMaterialEnvironment->IncludeVirtualPathToContentsMap.Add(TEXT("/Engine/Generated/Material.ush"), MoveTemp(MaterialShaderCode));

	return true;
}

// Drives the legacy HLSL translator for materials that do not use the MIR path.
// FHLSLMaterialTranslator is single-use: after Translate() returns RetryWithoutDDC we
// placement-new a fresh instance on the same storage to avoid a heap allocation.
static bool TranslateMaterialToHLSL_Legacy(const FTranslateMaterialParams& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment)
{
	const FMaterialShaderMapId& ShaderMapId = *Params.ShaderMapId;
	FString DDCKeyString = GetMaterialShaderMapKeyString(ShaderMapId, FConservativeShaderParameters(Params.Material), Params.Material->GetShaderPlatform(), false);
	FHLSLMaterialTranslator Translator(Params.Material, OutCompilationOutput, *Params.StaticParameters, Params.Material->GetShaderPlatform(), Params.Material->GetQualityLevel(), ShaderMapId.FeatureLevel, Params.TargetPlatform, &ShaderMapId.SubstrateCompilationConfig, DDCKeyString);
	EHLSLMaterialTranslatorResult Result = Translator.Translate(false);

	if (Result == EHLSLMaterialTranslatorResult::RetryWithoutDDC)
	{
		OutCompilationOutput = {};
		Translator.~FHLSLMaterialTranslator();
		new (&Translator) FHLSLMaterialTranslator(Params.Material, OutCompilationOutput, *Params.StaticParameters, Params.Material->GetShaderPlatform(), Params.Material->GetQualityLevel(), ShaderMapId.FeatureLevel, Params.TargetPlatform, &ShaderMapId.SubstrateCompilationConfig, DDCKeyString);
		Result = Translator.Translate(true);
	}

	if (Result != EHLSLMaterialTranslatorResult::Success)
	{
		return false;
	}

	OutMaterialEnvironment = new FSharedShaderCompilerEnvironment();
	OutMaterialEnvironment->TargetPlatform = Params.TargetPlatform;
	Translator.GetMaterialEnvironment(Params.Material->GetShaderPlatform(), *OutMaterialEnvironment);

	// Register under the virtual path that .usf shaders #include; the exact path is hardcoded in the base shader files.
	FString MaterialShaderCode = Translator.GetMaterialShaderCode();
	OutMaterialEnvironment->IncludeVirtualPathToContentsMap.Add(TEXT("/Engine/Generated/Material.ush"), MoveTemp(MaterialShaderCode));

	return true;
}

#endif // WITH_EDITOR
