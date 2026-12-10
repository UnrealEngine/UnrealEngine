// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Materials/Material.h"
#include "Materials/Translation/MaterialEmitter.h"
#include "Materials/Translation/Tests/MaterialTranslationTestHarness.h"
#include "MIR/MIREmitter.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRValues.h"
#include "MIR/Tests/MIRTestUtils.h"
#include "RHIShaderPlatform.h"
#include "UObject/StrongObjectPtr.h"

// Graph functions through the material translator: printed as HLSL functions, declared before they are defined, kept
// only when called, and reading the material's uniforms from their body.
namespace UE::MaterialGraphFunctionTests
{
	using namespace UE::MaterialTranslationTests;
	using namespace UE::MIRTests;
	using MIR::FValueRef;

	static constexpr EShaderPlatform TestShaderPlatform = SP_PCD3D_SM6;

	struct FTestFunctionOptions
	{
		// Whether the body multiplies its parameter by a named material uniform instead of a constant.
		bool bReadsUniform = false;

		// Whether the material output calls the function.
		bool bCalled = true;
	};

	// Declares "float3 TestTwice(float3 A) { return A * 2; }" and outputs a call to it, as the options say.
	static void BuildTestTwice(FMaterialEmitter& InOutEm, FTestFunctionOptions const& InOptions)
	{
		MIR::FFunctionGraphDesc Desc;
		Desc.Name = TEXTVIEW("TestTwice");
		Desc.ReturnType = Float(3);
		Desc.PushInputOnlyParameter(FName("A"), Float(3));

		MIR::FFunction* Function = InOutEm.BeginFunctionGraph(Desc);
		if (!Function)
		{
			return;
		}

		const FValueRef Factor = InOptions.bReadsUniform
			? InOutEm.NamedPrimitiveUniform(TEXT("LayerGain"), InOutEm.ConstantFloat(0.5f))
			: InOutEm.ConstantFloat(2.0f);
		(void)InOutEm.EndFunctionGraph(Function, InOutEm.Multiply(InOutEm.FunctionParameter(Function, 0), Factor));

		if (!InOptions.bCalled)
		{
			return;
		}

		const FValueRef UV = InOutEm.TexCoord(0);
		const FValueRef Argument = InOutEm.Vector3(InOutEm.Subscript(UV, 0), InOutEm.Subscript(UV, 1), InOutEm.Subscript(UV, 0));
		// A body is called only from the stage it is built for. An ordinary custom output is evaluated in the compute stage
		// too, so the call goes through an output with its own pixel stage entry point.
		const FValueRef Outputs[] = { InOutEm.Call(Function, { Argument }) };
		const bool DedicatedEntryPointFlags[] = { true };
		InOutEm.SetCustomOutputs(TEXTVIEW("GraphFunctionOutput"), Outputs, EMaterialOutputFrequency::PerPixel, DedicatedEntryPointFlags);
	}

	// Translates a material using the function, and lowers it to HLSL.
	static bool TranslateTestTwice(FAutomationTestBase& InOutTest, FTranslation& OutTranslation, TStrongObjectPtr<UMaterial>& OutMaterial, FTestFunctionOptions const& InOptions, FString& OutFunctions, FString& OutAll)
	{
		OutMaterial = NewTestMaterial(EMaterialTranslatorProfile::Standard);
		AddTestOutput(*OutMaterial, [InOptions](FMaterialEmitter& Em)
		{
			BuildTestTwice(Em, InOptions);
		});

		if (!OutTranslation.TranslateOrError(InOutTest, *OutMaterial))
		{
			return false;
		}

		OutAll = OutTranslation.TranslateToHLSL();
		FString const* Functions = OutTranslation.ShaderParameters.Find(TEXT("custom_functions"));
		if (!Functions)
		{
			InOutTest.AddError(TEXT("No custom_functions shader parameter was generated."));
			return false;
		}
		OutFunctions = *Functions;
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialGraphFunctionPrintTest, "System.Engine.Materials.GraphFunctions.Print", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialGraphFunctionPrintTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialGraphFunctionTests;

	FTranslation Translation{ TestShaderPlatform };
	TStrongObjectPtr<UMaterial> Material;
	FString Functions;
	FString All;
	if (!TranslateTestTwice(*this, Translation, Material, {}, Functions, All))
	{
		return false;
	}

	UTEST_TRUE("declared, then defined", ContainsInOrder(Functions, { TEXT("C1_TestTwice(inout FMaterialPixelParameters Parameters, "), TEXT("3 A);"), TEXT("C1_TestTwice(inout FMaterialPixelParameters Parameters, "), TEXT("3 A)"), TEXT("return ") }));
	UTEST_EQUAL("one declaration and one definition", CountOccurrences(Functions, TEXT("C1_TestTwice(")), 2);
	UTEST_TRUE("the body multiplies its parameter", Functions.Contains(TEXT("A * ")) || Functions.Contains(TEXT("* A")));
	UTEST_TRUE("the material calls it", All.Contains(TEXT("C1_TestTwice(Parameters, ")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialGraphFunctionUnreferencedTest, "System.Engine.Materials.GraphFunctions.Unreferenced", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialGraphFunctionUnreferencedTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialGraphFunctionTests;

	{
		FTestFunctionOptions Options;
		Options.bCalled = false;

		FTranslation Translation{ TestShaderPlatform };
		TStrongObjectPtr<UMaterial> Material;
		FString Functions;
		FString All;
		if (!TranslateTestTwice(*this, Translation, Material, Options, Functions, All))
		{
			return false;
		}
		UTEST_FALSE("a function nothing calls is not printed", Functions.Contains(TEXT("TestTwice")));
	}
	return true;
}

// The body of a graph function reads a uniform from the material's buffer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialGraphFunctionUniformInBodyTest, "System.Engine.Materials.GraphFunctions.UniformInBody", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMaterialGraphFunctionUniformInBodyTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialGraphFunctionTests;

	FTestFunctionOptions Options;
	Options.bReadsUniform = true;

	FTranslation Translation{ TestShaderPlatform };
	TStrongObjectPtr<UMaterial> Material;
	FString Functions;
	FString All;
	if (!TranslateTestTwice(*this, Translation, Material, Options, Functions, All))
	{
		return false;
	}

	const FString BufferRead = FString(MaterialTranslation::GetMaterialUBName(MIR::Stage_Pixel)) + TEXT(".PreshaderBuffer[");
	UTEST_TRUE("the body reads the material buffer", ContainsInOrder(Functions, { TEXT("C1_TestTwice("), TEXT("{"), *BufferRead, TEXT("return ") }));
	UTEST_TRUE("the uniform is the material's", HasNumericParameter(Translation.CompilationOutput.UniformTable, EMaterialParameterType::Scalar, TEXT("LayerGain")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
