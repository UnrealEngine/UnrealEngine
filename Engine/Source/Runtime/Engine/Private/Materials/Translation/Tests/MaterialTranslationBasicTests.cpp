// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/Tests/MaterialTranslationTestHarness.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionRecordTextureStreamingInfo.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureProperty.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionUtils.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInsights.h"
#include "MIR/MIRValues.h"
#include "UObject/UObjectGlobals.h"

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

// A texture reaching a sample through a side effect is read with the sampler type it was declared with.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialTranslationGivenTextureSamplerTypeTest,
	"System.Engine.Materials.Translation.Basic.GivenTextureSamplerType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialTranslationGivenTextureSamplerTypeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialTranslationTests;

	UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineMaterials/DefaultNormal.DefaultNormal"));
	UTEST_NOT_NULL(TEXT("The engine normal map loads"), Texture);
	const EMaterialSamplerType SamplerType = MaterialExpressionUtils::GetSamplerTypeForTexture(Texture);
	UTEST_TRUE(TEXT("The texture is not read as a color"), SamplerType != SAMPLERTYPE_Color);

	for (const EMaterialTranslatorProfile Profile : { EMaterialTranslatorProfile::Compatibility, EMaterialTranslatorProfile::Standard })
	{
		const TCHAR* ProfileName = Profile == EMaterialTranslatorProfile::Compatibility ? TEXT("Compatibility") : TEXT("Standard");
		const TStrongObjectPtr<UMaterial> Material = NewTestMaterial(Profile);

		UMaterialExpressionTextureObject* TextureObject = AddExpression<UMaterialExpressionTextureObject>(*Material);
		TextureObject->Texture = Texture;
		TextureObject->SamplerType = SamplerType;

		UMaterialExpressionTextureCoordinate* Coordinates = AddExpression<UMaterialExpressionTextureCoordinate>(*Material);

		UMaterialExpressionRecordTextureStreamingInfo* StreamingInfo = AddExpression<UMaterialExpressionRecordTextureStreamingInfo>(*Material);
		StreamingInfo->TextureObject.Connect(0, TextureObject);
		StreamingInfo->Coordinates.Connect(0, Coordinates);

		UMaterialExpressionTextureSample* Sample = AddExpression<UMaterialExpressionTextureSample>(*Material);
		Sample->TextureObject.Connect(0, StreamingInfo);

		Material->GetEditorOnlyData()->Normal.Connect(0, Sample);
		Material->UpdateCachedExpressionData();

		FTranslation Translation;
		if (!Translation.TranslateOrError(*this, *Material))
		{
			return false;
		}

		int32 NumReads = 0;
		for (const MIR::FValue* Value : Translation.Module.GetValues())
		{
			if (const MIR::FTextureRead* Read = MIR::As<MIR::FTextureRead>(Value))
			{
				++NumReads;
				UTEST_EQUAL(*FString::Printf(TEXT("%s: the texture is read with the sampler type it was declared with"), ProfileName), (int32)Read->SamplerType, (int32)SamplerType);
			}
		}
		UTEST_TRUE(*FString::Printf(TEXT("%s: the texture is read"), ProfileName), NumReads > 0);
	}

	return true;
}

// One component of a uniform, in a composite with constants, is read where it lives in the preshader buffer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialTranslationPartialUniformInCompositeTest,
	"System.Engine.Materials.Translation.Basic.PartialUniformInComposite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialTranslationPartialUniformInCompositeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialTranslationTests;

	for (const bool bTextureSize : { false, true })
	{
		const TCHAR* Variant = bTextureSize ? TEXT("Texture size") : TEXT("Vector parameter");
		const TStrongObjectPtr<UMaterial> Material = NewTestMaterial();

		// The first component of the size of a texture, or of a vector parameter.
		UMaterialExpression* FirstComponent = nullptr;
		int32 FirstComponentOutput = 0;
		if (bTextureSize)
		{
			UMaterialExpressionTextureObject* TextureObject = AddExpression<UMaterialExpressionTextureObject>(*Material);
			TextureObject->Texture = GEngine->DefaultTexture;
			TextureObject->AutoSetSampleType();

			UMaterialExpressionTextureProperty* TextureSize = AddExpression<UMaterialExpressionTextureProperty>(*Material);
			TextureSize->TextureObject.Connect(0, TextureObject);
			TextureSize->Property = TMTM_TextureSize;

			UMaterialExpressionComponentMask* Mask = AddExpression<UMaterialExpressionComponentMask>(*Material);
			Mask->Input.Connect(0, TextureSize);
			Mask->R = true;
			Mask->G = false;
			Mask->B = false;
			Mask->A = false;
			FirstComponent = Mask;
		}
		else
		{
			UMaterialExpressionVectorParameter* Parameter = AddExpression<UMaterialExpressionVectorParameter>(*Material);
			Parameter->ParameterName = TEXT("Tint");
			FirstComponent = Parameter;
			FirstComponentOutput = 1; // The R output.
		}

		UMaterialExpressionConstant2Vector* Constants = AddExpression<UMaterialExpressionConstant2Vector>(*Material);
		Constants->R = 1.0f;
		Constants->G = 0.0f;

		UMaterialExpressionAppendVector* Append = AddExpression<UMaterialExpressionAppendVector>(*Material);
		Append->A.Connect(FirstComponentOutput, FirstComponent);
		Append->B.Connect(0, Constants);

		Material->GetEditorOnlyData()->BaseColor.Connect(0, Append);
		Material->UpdateCachedExpressionData();

		FMaterialInsights Insights;
		FTranslation Translation;
		Translation.Insights = &Insights;
		if (!Translation.TranslateOrError(*this, *Material))
		{
			return false;
		}

		// The IR dump shows the preshader instruction reading the texture size.
		if (bTextureSize)
		{
			UTEST_TRUE(TEXT("Texture size: the IR dump shows the instruction reading it"), Insights.IRString.Contains(TEXT("TextureSize("), ESearchCase::CaseSensitive));
		}

		// The uniform read in part is the vector one with a single component in the buffer.
		const MIR::FPrimitiveUniform* Uniform = nullptr;
		for (const MIR::FValue* Value : Translation.Module.GetValues())
		{
			const MIR::FPrimitiveUniform* PrimitiveUniform = MIR::As<MIR::FPrimitiveUniform>(Value);
			if (PrimitiveUniform && PrimitiveUniform->Type.IsVector() && PrimitiveUniform->Analysis_PreshaderOffset && PrimitiveUniform->Analysis_NumAllocatedComponents() == 1)
			{
				Uniform = PrimitiveUniform;
			}
		}
		UTEST_NOT_NULL(*FString::Printf(TEXT("%s: one component of the uniform is in the buffer"), Variant), Uniform);

		// A read of the start of the slot would go unnoticed if the component was there.
		const int32 Offset = Uniform->Analysis_PreshaderOffset - 1;
		UTEST_TRUE(*FString::Printf(TEXT("%s: the component is not at the start of its float4 slot"), Variant), Offset % 4 != 0);

		Translation.TranslateToHLSL();
		const FString Expected = FString::Printf(TEXT(".PreshaderBuffer[%d].%c.x, 1.0000000f, 0.0000000f)"), Offset / 4, TEXT("xyzw")[Offset % 4]);
		const FString* PixelInputs = Translation.ShaderParameters.Find(TEXT("calc_pixel_material_inputs_other_inputs"));
		UTEST_TRUE(*FString::Printf(TEXT("%s: the pixel inputs read the component where it is in the buffer, as '%s'"), Variant, *Expected), PixelInputs && PixelInputs->Contains(Expected, ESearchCase::CaseSensitive));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
