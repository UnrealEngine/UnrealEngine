// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The Substrate translation in a process without Engine. The tests run with r.Substrate=0. The MaterialAttributes layout is
// built from that setting once per process, so the tests tagged SubstrateProcess are hidden, and one visible test runs them in a
// process that starts with Substrate on.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR

#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "MaterialShared.h"
#include "MaterialSubstrateExpressionTestTypes.h"
#include "MaterialTranslationTestHelpers.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionShadingModel.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialFunction.h"
#include "Materials/Translation/MaterialSubstrateBSDF.h"
#include "Materials/Translation/MaterialSubstrateTranslation.h"
#include "Materials/Translation/MaterialTranslator.h"
#include "MIR/MIRValues.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderUtils.h"
#include "RHIShaderPlatform.h"
#include "ShaderCore.h"
#include "StaticParameterSet.h"
#include "TestHarness.h"
#include "UObject/UnrealType.h"

namespace UE::MaterialBuild::Tests::Translation
{

namespace
{
	struct FDefinesTranslation
	{
		// The defines of the shader environment, by name.
		TMap<FString, FString> Defines;
		// The generated Material.ush.
		FString MaterialSource;
	};

	// Translates the material, which must succeed.
	FDefinesTranslation TranslateWithDefines(UMaterial& Material, EShaderPlatform Platform = SP_PCD3D_SM6, ERHIFeatureLevel::Type FeatureLevel = ERHIFeatureLevel::SM6)
	{
		Material.UpdateCachedExpressionData();

		FMaterialResource Resource;
		Resource.SetMaterial(&Material, nullptr, Platform, EMaterialQualityLevel::High);
		FStaticParameterSet StaticParameters;
		Resource.GetStaticParameterSet(StaticParameters);
		FMaterialShaderMapId ShaderMapId;
		Resource.BuildShaderMapId(ShaderMapId, nullptr);
		ShaderMapId.bUsingNewHLSLGenerator = true;

		TArray<FString> Errors;
		FTranslateMaterialParams Params;
		Params.Material = &Resource;
		Params.FeatureLevel = FeatureLevel;
		Params.QualityLevel = EMaterialQualityLevel::High;
		Params.StaticParameters = &StaticParameters;
		Params.ShaderMapId = &ShaderMapId;
		Params.OutCompileErrors = &Errors;
		Params.bForceDisableTranslationDDC = true;
		FMaterialCompilationOutput CompilationOutput;
		TRefCountPtr<FSharedShaderCompilerEnvironment> Environment;
		const bool bSucceeded = MaterialTranslation::TranslateMaterialToHLSL(Params, CompilationOutput, Environment) == MaterialTranslation::EMaterialTranslationResult::Succeeded;
		INFO(FString::Join(Errors, TEXT(" | ")));
		REQUIRE(bSucceeded);
		REQUIRE(Environment.IsValid());

		FDefinesTranslation Result;
		if (const FString* Source = Environment->IncludeVirtualPathToContentsMap.Find(TEXT("/Engine/Generated/Material.ush")))
		{
			Result.MaterialSource = *Source;
		}

		// The environment has no accessor for define values, so read them back from its CSV dump: "Name","Type","Value" rows.
		const FString CsvPath = FPaths::CreateTempFilename(*FPaths::AutomationTransientDir(), TEXT("SubstrateDefines"), TEXT(".csv"));
		Environment->DumpDefinitionsAsCsv(CsvPath);
		TArray<FString> Lines;
		const bool bRead = FFileHelper::LoadFileToStringArray(Lines, *CsvPath);
		IFileManager::Get().Delete(*CsvPath);
		REQUIRE(bRead);
		for (const FString& Line : Lines)
		{
			TArray<FString> Columns;
			Line.ParseIntoArray(Columns, TEXT(","), false);
			if (Columns.Num() >= 3)
			{
				Result.Defines.Add(Columns[0].TrimStartAndEnd().TrimQuotes(), Columns[2].TrimStartAndEnd().TrimQuotes());
			}
		}
		return Result;
	}

	// Whether the material was converted from its root node to Substrate and the pixel shader gets the result.
	void CheckConvertedFromRootNode(const FDefinesTranslation& Translation)
	{
		CHECK(Translation.Defines.FindRef(TEXT("MATERIAL_IS_SUBSTRATE")) == TEXT("1"));
		CHECK(Translation.Defines.FindRef(TEXT("MATERIAL_IS_SUBSTRATEHIDDENCONVERSION")) == TEXT("1"));
		CHECK(Translation.MaterialSource.Contains(TEXT("PixelMaterialInputs.FrontMaterial = Parameters.SubstrateFrontMaterial0;"), ESearchCase::CaseSensitive));
	}
}

// Catches: the translator leaving out the Substrate defines when Substrate is off. The shaders read them either way.
TEST_CASE("MaterialBuild::Translation::Substrate::A material translated without Substrate gets the Substrate defines", "[MaterialBuild][Translation][Substrate]")
{
	REQUIRE_FALSE(Substrate::IsSubstrateEnabled());

	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	Material->GetEditorOnlyData()->BaseColor.Connect(0, AddExpression<UMaterialExpressionConstant3Vector>(*Material));

	const FDefinesTranslation Translation = TranslateWithDefines(*Material);
	CHECK(Translation.Defines.FindRef(TEXT("MATERIAL_IS_SUBSTRATE")) == TEXT("0"));
	CHECK(Translation.Defines.FindRef(TEXT("MATERIAL_IS_SUBSTRATEHIDDENCONVERSION")) == TEXT("0"));
	CHECK(Translation.Defines.FindRef(TEXT("MATERIAL_SUBSTRATE_OVERRIDEN_TO_DEFAULTLIT")) == TEXT("0"));
}

// Catches: an unconnected Substrate input of a function failing without Engine, or getting something else than the default slab.
TEST_CASE("MaterialBuild::Translation::Substrate::An unconnected Substrate function input is the default slab", "[MaterialBuild][Translation][Substrate]")
{
	// The probe is inside the function, so no Substrate value reaches the material.
	const TStrongObjectPtr<UMaterialFunction> Function = NewFunction(TEXT("MF_Slab"));
	UMaterialExpressionFunctionInput* In = AddExpression<UMaterialExpressionFunctionInput>(*Function);
	In->InputName = TEXT("Slab");
	In->InputType = FunctionInput_Substrate;
	In->ConditionallyGenerateId(true);

	int32 NumInspected = 0;
	UMaterialBuildTestProbeExpression* Probe = AddExpression<UMaterialBuildTestProbeExpression>(*Function);
	Probe->Input.Connect(0, In);
	Probe->Inspect = [&NumInspected](FMaterialEmitter&, MIR::FValueRef Value)
	{
		++NumInspected;
		REQUIRE(Value.IsValid());
		CHECK(MaterialTranslation::IsSubstrateData(Value->Type));
		CHECK(Value->AsExternDefinition<FSubstrateDefaultSlabExtern>() != nullptr);
	};

	UMaterialExpressionFunctionOutput* Out = AddExpression<UMaterialExpressionFunctionOutput>(*Function);
	Out->OutputName = TEXT("Out");
	Out->A.Connect(0, Probe);
	Out->ConditionallyGenerateId(true);

	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionMaterialFunctionCall* Call = AddExpression<UMaterialExpressionMaterialFunctionCall>(*Material);
	REQUIRE(Call->SetMaterialFunction(Function.Get()));
	Material->GetEditorOnlyData()->BaseColor.Connect(0, Call);

	const FTranslation Translation = Translate(*Material);
	INFO(Translation.AllErrors());
	CHECK(Translation.bSucceeded);
	CHECK(NumInspected == 1);
}

// Catches: a process without Engine translating a Front Material whose settings it can't derive, and caching the wrong shaders
// under the keys the editor uses. The translation fails before it builds the MaterialAttributes layout, so r.Substrate can change.
TEST_CASE("MaterialBuild::Translation::Substrate::Without Engine a material using the Front Material fails to translate", "[MaterialBuild][Translation][Substrate]")
{
	IConsoleVariable* SubstrateVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Substrate"));
	REQUIRE(SubstrateVariable);
	SubstrateVariable->Set(1, ECVF_SetByCode);
	ON_SCOPE_EXIT { SubstrateVariable->Unset(ECVF_SetByCode); };
	REQUIRE(Substrate::IsSubstrateEnabled());

	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	Material->GetEditorOnlyData()->FrontMaterial.Connect(0, AddExpression<UMaterialExpressionSubstrateSlabBSDF>(*Material));

	const FTranslation Translation = Translate(*Material);
	INFO(Translation.AllErrors());
	CHECK_FALSE(Translation.bSucceeded);
	CHECK(Translation.HasError(TEXT("The material uses the Front Material input")));
}

// Catches: a material authored without Substrate not being converted, or failing, in a process without Engine.
TEST_CASE("MaterialBuild::Translation::SubstrateProcess::A material using the root node is converted to Substrate", "[.SubstrateProcess]")
{
	REQUIRE(Substrate::IsSubstrateEnabled());

	const TStrongObjectPtr<UMaterial> Material = NewMaterial();
	UMaterialExpressionConstant* Roughness = AddExpression<UMaterialExpressionConstant>(*Material);
	Roughness->R = 0.375f;
	SECTION("Through its own inputs")
	{
		Material->GetEditorOnlyData()->Roughness.Connect(0, Roughness);
	}
	SECTION("Through material attributes, which have a Front Material too")
	{
		Material->bUseMaterialAttributes = true;
		UMaterialExpressionMakeMaterialAttributes* Make = AddExpression<UMaterialExpressionMakeMaterialAttributes>(*Material);
		Make->Roughness.Connect(0, Roughness);
		Material->GetEditorOnlyData()->MaterialAttributes.Connect(0, Make);
	}

	const FDefinesTranslation Translation = TranslateWithDefines(*Material);
	CheckConvertedFromRootNode(Translation);
	CHECK(Translation.MaterialSource.Contains(TEXT("0.375")));
}

// Catches: the shaders not being told that a shading model the platform doesn't compile was replaced by default lit.
TEST_CASE("MaterialBuild::Translation::SubstrateProcess::A shading model the platform masks out is recorded as replaced", "[.SubstrateProcess]")
{
	const uint32 Mask = GetPlatformShadingModelsMask(SP_PCD3D_ES3_1);
	REQUIRE((Mask & (1u << MSM_DefaultLit)) != 0);
	REQUIRE((Mask & (1u << MSM_ClearCoat)) == 0);

	for (const EMaterialShadingModel ShadingModel : { MSM_DefaultLit, MSM_ClearCoat })
	{
		const TStrongObjectPtr<UMaterial> Material = NewMaterial();
		// Only Engine sets these from the graph, and there is no setter for both.
		const FProperty* ShadingModelProperty = UMaterial::StaticClass()->FindPropertyByName(TEXT("ShadingModel"));
		const FProperty* ShadingModelsProperty = UMaterial::StaticClass()->FindPropertyByName(TEXT("ShadingModels"));
		REQUIRE(ShadingModelProperty);
		REQUIRE(ShadingModelsProperty);
		*ShadingModelProperty->ContainerPtrToValuePtr<TEnumAsByte<EMaterialShadingModel>>(Material.Get()) = MSM_FromMaterialExpression;
		*ShadingModelsProperty->ContainerPtrToValuePtr<FMaterialShadingModelField>(Material.Get()) = FMaterialShadingModelField(ShadingModel);
		UMaterialExpressionShadingModel* Expression = AddExpression<UMaterialExpressionShadingModel>(*Material);
		Expression->ShadingModel = ShadingModel;
		Material->GetEditorOnlyData()->ShadingModelFromMaterialExpression.Connect(0, Expression);

		const FDefinesTranslation Translation = TranslateWithDefines(*Material, SP_PCD3D_ES3_1, ERHIFeatureLevel::ES3_1);
		CHECK(Translation.Defines.FindRef(TEXT("MATERIAL_SUBSTRATE_OVERRIDEN_TO_DEFAULTLIT")) == (ShadingModel == MSM_ClearCoat ? TEXT("1") : TEXT("0")));
	}
}

// Runs the tests above in a process that starts with Substrate on, and with only the unlit and default lit shading models on mobile.
TEST_CASE("MaterialBuild::Translation::Substrate::The tests that need Substrate at startup pass in a process that has it", "[MaterialBuild][Translation][Substrate]")
{
	int32 ReturnCode = -1;
	FString Output;
	FString Errors;
	REQUIRE(FPlatformProcess::ExecProcess(FPlatformProcess::ExecutablePath(),
		TEXT("[SubstrateProcess] --extra-args -ini:Engine:[ConsoleVariables]:r.Substrate=1,[ConsoleVariables]:r.Mobile.ShadingModelsMask=3"),
		&ReturnCode, &Output, &Errors));
	INFO(Output);
	INFO(Errors);
	CHECK(ReturnCode == 0);
	// Catch2 also succeeds when every test was skipped.
	CHECK(Output.Contains(TEXT("All tests passed")));
}

} // namespace UE::MaterialBuild::Tests::Translation

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION && WITH_EDITOR
