// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/Tests/MaterialTranslationTestHarness.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionClip.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionUtils.h"
#include "MIR/MIRValues.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialBuildData.h"

// How the errors of a translation are attributed to the expressions and inputs they come from. The material editor
// prefixes them with "(Node <Class>)" and shows them on that expression.
namespace UE::MaterialTranslationErrorTests
{
	using namespace UE::MaterialTranslationTests;

	// Returns the index of the first error starting with Prefix, INDEX_NONE if none.
	static int32 FindErrorStartingWith(const FTranslation& Translation, const TCHAR* Prefix)
	{
		return Translation.Errors.IndexOfByPredicate([Prefix](const FString& Error)
		{
			return Error.StartsWith(Prefix, ESearchCase::CaseSensitive);
		});
	}
}

// An extern reporting an error from its analysis, where the frontend is no longer building expressions, has it attributed
// to the expression it was emitted for. Clip is not allowed in opaque surfaces, nor in the vertex stage.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialTranslationExternErrorAttributionTest,
	"System.Engine.Materials.Translation.Errors.ExternAttribution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialTranslationExternErrorAttributionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialTranslationErrorTests;

	struct FCase
	{
		const TCHAR* Name;
		EBlendMode BlendMode;
		EMaterialProperty Property;
		const TCHAR* ExpectedError;
	};
	const FCase Cases[] = {
		{ TEXT("Opaque"), BLEND_Opaque, MP_AmbientOcclusion, TEXT("(Node Clip) Clip cannot be used in Opaque surface materials") },
		{ TEXT("Vertex stage"), BLEND_Masked, MP_WorldPositionOffset, TEXT("(Node Clip) MaterialExpressionClip is not valid in the Vertex stage.") },
	};

	for (const FCase& Case : Cases)
	{
		const TStrongObjectPtr<UMaterial> Material = NewTestMaterial();
		Material->BlendMode = Case.BlendMode;

		UMaterialExpressionConstant* Value = AddExpression<UMaterialExpressionConstant>(*Material);
		Value->R = 0.5f;
		UMaterialExpressionClip* Clip = AddExpression<UMaterialExpressionClip>(*Material);
		Clip->Value.Connect(0, Value);
		Material->GetPartial<FMaterialBuildData>().GetExpressionInputForProperty(Case.Property)->Connect(0, Clip);
		Material->UpdateCachedExpressionData();

		FTranslation Translation;
		UTEST_FALSE(*FString::Printf(TEXT("%s: the translation fails"), Case.Name), Translation.Translate(*Material));

		const int32 ErrorIndex = FindErrorStartingWith(Translation, Case.ExpectedError);
		UTEST_TRUE(*FString::Printf(TEXT("%s: the error names the Clip node (%s)"), Case.Name, *FString::Join(Translation.Errors, TEXT(" | "))), ErrorIndex != INDEX_NONE);
		UTEST_TRUE(*FString::Printf(TEXT("%s: the error is attributed to the Clip node"), Case.Name), Translation.ErrorExpressions[ErrorIndex] == Clip);
		UTEST_TRUE(*FString::Printf(TEXT("%s: the error is shown on the Clip node"), Case.Name), Clip->LastErrorText.StartsWith(Case.ExpectedError, ESearchCase::CaseSensitive));
	}

	return true;
}

// A type error on the value of an input names that input, here a texture where AppendVector takes scalars and vectors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialTranslationInputNameErrorTest,
	"System.Engine.Materials.Translation.Errors.InputName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialTranslationInputNameErrorTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialTranslationErrorTests;

	const TStrongObjectPtr<UMaterial> Material = NewTestMaterial();

	UMaterialExpressionTextureObject* Texture = AddExpression<UMaterialExpressionTextureObject>(*Material);
	Texture->Texture = GEngine->DefaultTexture;
	UMaterialExpressionAppendVector* Append = AddExpression<UMaterialExpressionAppendVector>(*Material);
	Append->A.Connect(0, Texture);
	Material->GetEditorOnlyData()->AmbientOcclusion.Connect(0, Append);
	Material->UpdateCachedExpressionData();

	FTranslation Translation;
	UTEST_FALSE(TEXT("The translation fails"), Translation.Translate(*Material));

	const TCHAR* ExpectedError = TEXT("(Node AppendVector) From expression input 'A': ");
	const int32 ErrorIndex = FindErrorStartingWith(Translation, ExpectedError);
	UTEST_TRUE(*FString::Printf(TEXT("The error names the input (%s)"), *FString::Join(Translation.Errors, TEXT(" | "))), ErrorIndex != INDEX_NONE);
	UTEST_TRUE(TEXT("The error is attributed to the AppendVector node"), Translation.ErrorExpressions[ErrorIndex] == Append);
	return true;
}

// Two expressions sampling the same texture share its uniform, yet each samples it with its own sampler type: a wrong
// one is reported whichever expression declares the texture first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialTranslationOwnSamplerTypeErrorTest,
	"System.Engine.Materials.Translation.Errors.OwnSamplerType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialTranslationOwnSamplerTypeErrorTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialTranslationErrorTests;

	UTexture2D* Texture = GEngine->DefaultTexture;
	const EMaterialSamplerType RightSamplerType = MaterialExpressionUtils::GetSamplerTypeForTexture(Texture);
	const EMaterialSamplerType WrongSamplerType = RightSamplerType == SAMPLERTYPE_LinearColor ? SAMPLERTYPE_Color : SAMPLERTYPE_LinearColor;

	struct FCase
	{
		const TCHAR* Name;
		EMaterialTranslatorProfile Profile;
		EMaterialProperty RightProperty;
		EMaterialProperty WrongProperty;
	};
	const FCase Cases[] = {
		{ TEXT("Compatibility"), EMaterialTranslatorProfile::Compatibility, MP_BaseColor, MP_EmissiveColor },
		{ TEXT("Compatibility, swapped"), EMaterialTranslatorProfile::Compatibility, MP_EmissiveColor, MP_BaseColor },
		{ TEXT("Standard"), EMaterialTranslatorProfile::Standard, MP_BaseColor, MP_EmissiveColor },
		{ TEXT("Standard, swapped"), EMaterialTranslatorProfile::Standard, MP_EmissiveColor, MP_BaseColor },
	};

	for (const FCase& Case : Cases)
	{
		const TStrongObjectPtr<UMaterial> Material = NewTestMaterial(Case.Profile);

		UMaterialExpressionTextureSample* RightSample = AddExpression<UMaterialExpressionTextureSample>(*Material);
		RightSample->Texture = Texture;
		RightSample->SamplerType = RightSamplerType;
		UMaterialExpressionTextureSample* WrongSample = AddExpression<UMaterialExpressionTextureSample>(*Material);
		WrongSample->Texture = Texture;
		WrongSample->SamplerType = WrongSamplerType;
		Material->GetPartial<FMaterialBuildData>().GetExpressionInputForProperty(Case.RightProperty)->Connect(0, RightSample);
		Material->GetPartial<FMaterialBuildData>().GetExpressionInputForProperty(Case.WrongProperty)->Connect(0, WrongSample);
		Material->UpdateCachedExpressionData();

		FTranslation Translation;
		UTEST_FALSE(*FString::Printf(TEXT("%s: the translation fails"), Case.Name), Translation.Translate(*Material));

		const int32 ErrorIndex = Translation.Errors.IndexOfByPredicate([](const FString& Error)
		{
			return Error.Contains(TEXT("Sampler type is"), ESearchCase::CaseSensitive);
		});
		UTEST_TRUE(*FString::Printf(TEXT("%s: the wrong sampler type is reported (%s)"), Case.Name, *FString::Join(Translation.Errors, TEXT(" | "))), ErrorIndex != INDEX_NONE);
		UTEST_TRUE(*FString::Printf(TEXT("%s: the error is attributed to the expression with the wrong sampler type"), Case.Name), Translation.ErrorExpressions[ErrorIndex] == WrongSample);
		UTEST_FALSE(*FString::Printf(TEXT("%s: no error is attributed to the expression with the right sampler type"), Case.Name), Translation.ErrorExpressions.Contains(RightSample));

		// By the time the compatibility profile checks the sampler type, both expressions have declared the texture.
		if (Case.Profile == EMaterialTranslatorProfile::Compatibility)
		{
			int32 NumTextureUniforms = 0;
			for (const MIR::FValue* Value : Translation.Module.GetValues())
			{
				NumTextureUniforms += Value->IsA(MIR::VK_TextureUniformRef) ? 1 : 0;
			}
			UTEST_EQUAL(*FString::Printf(TEXT("%s: the two expressions share the uniform of the texture"), Case.Name), NumTextureUniforms, 1);
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
