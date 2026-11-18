// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/Tests/MaterialTranslationTestHarness.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionVectorParameter.h"

// BaseColor = float3 constant + vector parameter.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialTranslationConstantPlusVectorParameterTest,
	"System.Engine.Materials.Translation.Basic.ConstantPlusVectorParameter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialTranslationConstantPlusVectorParameterTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialTranslationTests;

	const TStrongObjectPtr<UMaterial> Material = NewTestMaterial();

	UMaterialExpressionConstant3Vector* Constant = AddExpression<UMaterialExpressionConstant3Vector>(*Material);
	Constant->Constant = FLinearColor(0.25f, 0.5f, 0.75f);

	UMaterialExpressionVectorParameter* Parameter = AddExpression<UMaterialExpressionVectorParameter>(*Material);
	Parameter->ParameterName = TEXT("Tint");
	Parameter->DefaultValue = FLinearColor(0.1f, 0.2f, 0.3f, 1.0f);

	UMaterialExpressionAdd* Add = AddExpression<UMaterialExpressionAdd>(*Material);
	Add->A.Connect(0, Constant);
	Add->B.Connect(0, Parameter); // The RGB output.

	Material->GetEditorOnlyData()->BaseColor.Connect(0, Add);
	Material->UpdateCachedExpressionData();

	FTranslation Translation;
	if (!Translation.TranslateOrError(*this, *Material))
	{
		return false;
	}
	Translation.TranslateToHLSL();

	// The sum is uniform, so it is computed by the preshader and BaseColor reads it from the uniform buffer. The other
	// attributes keep their defaults, EmissiveColor shows the editor selection color and FrontMaterial is the default
	// Substrate data.
	TestShaderParameter(*this, Translation, TEXT("calc_pixel_material_inputs_other_inputs"),
		TEXT("PixelMaterialInputs.AmbientOcclusion = 1.0000000f;\n")
		TEXT("\tPixelMaterialInputs.Anisotropy = 0.0000000f;\n")
		TEXT("\tPixelMaterialInputs.BaseColor = __Material_UB__.PreshaderBuffer[0].xyz;\n")
		TEXT("\tPixelMaterialInputs.CustomData0 = 1.0000000f;\n")
		TEXT("\tPixelMaterialInputs.CustomData1 = 0.10000000f;\n")
		TEXT("\tPixelMaterialInputs.Displacement = -1.0000000f;\n")
		TEXT("\t\n")
		TEXT("\tfloat3 _0 = __Material_UB__.PreshaderBuffer[1].xyz;\n")
		TEXT("\tfloat3 _1 = (float3)__Material_UB__.PreshaderBuffer[1].w;\n")
		TEXT("\tMaterialFloat3 _2 = lerp((float3)0.0000000f, _0, _1);\n")
		TEXT("\tPixelMaterialInputs.EmissiveColor = _2;\n")
		TEXT("\t\n")
		TEXT("\tFSubstrateData _3 = GetInitialisedSubstrateData();\n")
		TEXT("\tPixelMaterialInputs.FrontMaterial = _3;\n")
		TEXT("\tPixelMaterialInputs.Metallic = 0.0000000f;\n")
		TEXT("\tPixelMaterialInputs.Opacity = 1.0000000f;\n")
		TEXT("\tPixelMaterialInputs.OpacityMask = 1.0000000f;\n")
		TEXT("\tPixelMaterialInputs.PixelDepthOffset = 0.0000000f;\n")
		TEXT("\tPixelMaterialInputs.Refraction = (float3)0.0000000f;\n")
		TEXT("\tPixelMaterialInputs.Roughness = 0.50000000f;\n")
		TEXT("\tPixelMaterialInputs.ShadingModel = 1;\n")
		TEXT("\tPixelMaterialInputs.Specular = 0.50000000f;\n")
		TEXT("\tPixelMaterialInputs.Subsurface = (float4)0.0000000f;\n")
		TEXT("\tPixelMaterialInputs.SurfaceThickness = 0.0099999998f;\n")
		TEXT("\tPixelMaterialInputs.Tangent = float3(1.0000000f, 0.0000000f, 0.0000000f);\n")
		TEXT("\t"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
