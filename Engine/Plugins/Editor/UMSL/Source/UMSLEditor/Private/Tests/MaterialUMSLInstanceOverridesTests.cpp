// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionUMSL.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/Translation/MaterialTranslationTesting.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// Tests of the overrides material instances make of the parameters of UMSL expressions, which the material editing
// library updates (see UMaterialEditingLibrary::UpdateMaterialInstance).
namespace UE::MaterialUMSLInstanceOverridesTests
{
	using namespace UE::MaterialTranslationTests;
	using FParameter = FMaterialExpressionUMSLParameter;
	using EParameterType = EMaterialExpressionUMSLParameterType;

	// A material whose emissive color is the output of a new UMSL expression.
	static UMaterialExpressionUMSL* AddUMSL(UMaterial& Material, const TCHAR* Code)
	{
		UMaterialExpressionUMSL* UMSL = AddExpression<UMaterialExpressionUMSL>(Material);
		UMSL->UpdateMaterialExpressionGuid(true, false);
		UMSL->Code = Code;
		Material.GetEditorOnlyData()->EmissiveColor.Connect(0, UMSL);
		return UMSL;
	}

	static FParameter MakeParameter(const TCHAR* Name, EParameterType Type)
	{
		FParameter Parameter;
		Parameter.Name = Name;
		Parameter.Id = FGuid::NewGuid();
		Parameter.Type = Type;
		return Parameter;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialUMSLInstanceOverridesTest,
	"System.Engine.Materials.UMSL.InstanceOverrides",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialUMSLInstanceOverridesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialUMSLInstanceOverridesTests;

	// A material instance overriding a scalar, a vector and a texture parameter of a UMSL expression.
	TStrongObjectPtr<UMaterial> Material = NewTestMaterial(EMaterialTranslatorProfile::Standard);
	UMaterialExpressionUMSL* UMSL = AddUMSL(*Material, TEXT("out = Tint * Speed * Noise.Sample(UE::TexCoord(0)).r;"));
	UMSL->Parameters.Add(MakeParameter(TEXT("Speed"), EParameterType::Float));
	UMSL->Parameters.Add(MakeParameter(TEXT("Tint"), EParameterType::Float3));
	FParameter& Noise = UMSL->Parameters.Add_GetRef(MakeParameter(TEXT("Noise"), EParameterType::Texture2D));
	Noise.ObjectValue = GEngine->DefaultTexture;
	Material->UpdateCachedExpressionData();

	TStrongObjectPtr<UMaterialInstanceConstant> Instance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	Instance->Parent = Material.Get();
	Instance->ScalarParameterValues.Emplace(FMaterialParameterInfo(TEXT("Speed")), 3.0f);
	Instance->VectorParameterValues.Emplace(FMaterialParameterInfo(TEXT("Tint")), FLinearColor::Red);
	// Another texture than the default of the parameter, which a value reverting to it would take.
	Instance->TextureParameterValues.Emplace(FMaterialParameterInfo(TEXT("Noise")), GEngine->HighFrequencyNoiseTexture.Get());

	// The values find the parameters they override by name, like those of parameter expressions, when saving or editing
	// the instance updates them.
	UMaterialEditingLibrary::UpdateMaterialInstance(Instance.Get());
	UTEST_TRUE(TEXT("A scalar value references its parameter"), Instance->ScalarParameterValues[0].ExpressionGUID == UMSL->GetParameterGuid(UMSL->Parameters[0]));
	UTEST_TRUE(TEXT("A vector value references its parameter"), Instance->VectorParameterValues[0].ExpressionGUID == UMSL->GetParameterGuid(UMSL->Parameters[1]));
	UTEST_TRUE(TEXT("A texture value references its parameter"), Instance->TextureParameterValues[0].ExpressionGUID == UMSL->GetParameterGuid(UMSL->Parameters[2]));

	// Renamed, the parameters keep their GUIDs, so the values follow them.
	UMSL->Parameters[0].Name = TEXT("Velocity");
	UMSL->Parameters[1].Name = TEXT("Color");
	UMSL->Parameters[2].Name = TEXT("Grain");
	Material->UpdateCachedExpressionData();
	UMaterialEditingLibrary::UpdateMaterialInstance(Instance.Get());
	UTEST_TRUE(TEXT("A scalar value follows its renamed parameter"), Instance->ScalarParameterValues[0].ParameterInfo.Name == TEXT("Velocity") && Instance->ScalarParameterValues[0].ParameterValue == 3.0f);
	UTEST_TRUE(TEXT("A vector value follows its renamed parameter"), Instance->VectorParameterValues[0].ParameterInfo.Name == TEXT("Color") && Instance->VectorParameterValues[0].ParameterValue == FLinearColor::Red);
	UTEST_TRUE(TEXT("A texture value follows its renamed parameter"), Instance->TextureParameterValues[0].ParameterInfo.Name == TEXT("Grain") && Instance->TextureParameterValues[0].ParameterValue.Get() == GEngine->HighFrequencyNoiseTexture.Get());

	// A value of no parameter is left alone.
	Instance->ScalarParameterValues.Emplace(FMaterialParameterInfo(TEXT("Missing")), 1.0f);
	UMaterialEditingLibrary::UpdateMaterialInstance(Instance.Get());
	UTEST_FALSE(TEXT("A value of no parameter references none"), Instance->ScalarParameterValues[1].ExpressionGUID.IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
