// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialUMSLSubsystem.h"

#include "Internationalization/Regex.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionConstant4Vector.h"
#include "Materials/MaterialExpressionUMSL.h"
#include "Materials/MaterialInsights.h"
#include "Materials/UMSLCompiler.h"
#include "RHIShaderPlatform.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialUMSLSubsystem)


namespace MaterialUMSLSubsystem
{
	class FTransientMaterialResource : public FMaterialResource
	{
	public:
		virtual bool IsPersistent() const override
		{
			return false;
		}

		virtual bool IsUsedForMaterialStats() const override
		{
			return true;
		}

		// The insights are the result, whichever platforms the editor previews.
		virtual bool ShouldCaptureMaterialInsightsOnAnyPlatform() const override
		{
			return true;
		}
	};

	static FUMSLDiagnostic ParseDiagnostic(const FString& Error)
	{
		FUMSLDiagnostic Diagnostic;
		Diagnostic.Message = Error;
		if (!FUMSLCompiler::TryGetErrorLocation(Error, Diagnostic.Line, Diagnostic.Column))
		{
			return Diagnostic;
		}

		// An error in a function is located in its body, after the calls it comes from, which the message keeps.
		static const FRegexPattern PositionPattern(TEXT("at \\d+:\\d+: (.*)"));
		FRegexMatcher Matcher(PositionPattern, Error);
		if (Matcher.FindNext())
		{
			Diagnostic.Message = Matcher.GetCaptureGroup(1);
		}
		return Diagnostic;
	}

	static FString ReadPixelHlsl(const FMaterialInsights& Insights)
	{
		static const TCHAR* const PixelParameterNames[] = { TEXT("calc_pixel_material_inputs_normal"), TEXT("calc_pixel_material_inputs_other_inputs") };

		FString PixelHlsl;
		for (const TCHAR* ParameterName : PixelParameterNames)
		{
			const FString* Parameter = Insights.New_ShaderStringParameters.Find(ParameterName);
			if (Parameter != nullptr && !Parameter->IsEmpty())
			{
				PixelHlsl += *Parameter;
				PixelHlsl += TEXT("\n");
			}
		}
		return PixelHlsl;
	}
}

FUMSLCompileResult UMaterialUMSLSubsystem::CompileUMSL(const FString& Code, const TMap<FName, FLinearColor>& Inputs, EMaterialProperty Output)
{
	using namespace MaterialUMSLSubsystem;

	FUMSLCompileResult Result;

	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass(), TEXT("MaterialUMSL")), RF_Transient);
	Material->bMaterialTranslatorProfileOverridden = true;
	Material->MaterialTranslatorProfile = EMaterialTranslatorProfile::Compatibility;

	FExpressionInput* OutputInput = Material->GetPartial<FMaterialBuildData>().GetExpressionInputForProperty(Output);
	if (OutputInput == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Output %d is not a material input an expression can connect to."), static_cast<int32>(Output)));
		return Result;
	}
	if (!Material->IsPropertyActive(Output))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Output %d is not used by a default material, which wouldn't translate the code: compile for another output."), static_cast<int32>(Output)));
		return Result;
	}

	UMaterialExpressionUMSL* UMSL = NewObject<UMaterialExpressionUMSL>(Material);
	UMSL->Material = Material;
	UMSL->Code = Code;
	UMSL->NumOutputs = 1;
	Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(UMSL);

	for (const TPair<FName, FLinearColor>& Input : Inputs)
	{
		UMaterialExpressionConstant4Vector* Constant = NewObject<UMaterialExpressionConstant4Vector>(Material);
		Constant->Material = Material;
		Constant->Constant = Input.Value;
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Constant);

		FMaterialExpressionUMSLInput& UMSLInput = UMSL->Inputs.AddDefaulted_GetRef();
		UMSLInput.Name = Input.Key;
		UMSLInput.Input.Connect(0, Constant);
	}

	OutputInput->Connect(0, UMSL);
	Material->UpdateCachedExpressionData();

	FTransientMaterialResource Resource;
	Resource.SetMaterial(Material, nullptr, GMaxRHIShaderPlatform, EMaterialQualityLevel::High);

	FString FullHlsl;
	const bool bTranslated = Resource.GetMaterialExpressionSource(FullHlsl);
	if (!bTranslated)
	{
		for (const FString& Error : Resource.GetCompileErrors())
		{
			Result.Errors.Add(ParseDiagnostic(Error));
		}
		if (Result.Errors.IsEmpty())
		{
			Result.Errors.Add(ParseDiagnostic(TEXT("Translation failed without reporting an error.")));
		}
	}

	if (const FMaterialInsights* Insights = Resource.GetMaterialInsights())
	{
		Result.Mir = Insights->IRString;
		if (bTranslated)
		{
			Result.PixelHlsl = ReadPixelHlsl(*Insights);
		}
	}

	return Result;
}
