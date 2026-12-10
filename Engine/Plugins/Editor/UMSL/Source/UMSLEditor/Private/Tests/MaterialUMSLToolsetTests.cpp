// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialUMSLToolset.h"

#include "Materials/Material.h"
#include "Materials/MaterialExpressionUMSL.h"
#include "Materials/Translation/MaterialTranslationTesting.h"
#include "Misc/AutomationTest.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

// Tests of the UMSL toolset, on an expression of a material no editor shows. The edits themselves are tested with UMaterialUMSLEditingLibrary.
namespace UE::MaterialUMSLToolsetTests
{
	// The error a tool call raised, empty if none.
	static FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	static FMaterialExpressionUMSLParameter MakeParameter(const TCHAR* Name, EMaterialExpressionUMSLParameterType Type, FName Group = NAME_None)
	{
		FMaterialExpressionUMSLParameter Parameter;
		Parameter.Name = Name;
		Parameter.Type = Type;
		Parameter.Group = Group;
		return Parameter;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialUMSLToolsetTest,
	"System.Engine.Materials.UMSL.Toolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialUMSLToolsetTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialUMSLToolsetTests;
	using EParameterType = EMaterialExpressionUMSLParameterType;

	TStrongObjectPtr<UMaterial> Material = UE::MaterialTranslationTests::NewTestMaterial();
	UMaterialExpressionUMSL* UMSL = UE::MaterialTranslationTests::AddExpression<UMaterialExpressionUMSL>(*Material);

	// The tools make the edits of the editing library, and raise why one fails.
	{
		UMaterialUMSLToolset::SetUMSLCode(UMSL, TEXT("Scale * 2.0"));
		UTEST_EQUAL(TEXT("The code is set"), UMaterialUMSLToolset::GetUMSLCode(UMSL), FString(TEXT("Scale * 2.0")));

		UTEST_EQUAL(TEXT("An input is added"), UMaterialUMSLToolset::AddUMSLInput(UMSL, TEXT("A"), EMaterialExpressionUMSLType::Float3), 0);
		UMaterialUMSLToolset::SetUMSLInput(UMSL, 0, TEXT("B"), EMaterialExpressionUMSLType::Float2);
		UTEST_TRUE(TEXT("An input is renamed and retyped"), UMSL->Inputs[0].Name == TEXT("B") && UMSL->Inputs[0].Type == EMaterialExpressionUMSLType::Float2);
		UTEST_FALSE(TEXT("A failed edit raises its error"), CaptureError([UMSL]() { UMaterialUMSLToolset::SetUMSLInput(UMSL, 3, TEXT("C"), EMaterialExpressionUMSLType::Float2); }).IsEmpty());
		UTEST_FALSE(TEXT("An edit of no expression raises an error"), CaptureError([]() { UMaterialUMSLToolset::SetUMSLCode(nullptr, TEXT("1.0")); }).IsEmpty());
	}

	// A parameter is added, or replaces the one of its name, and is renamed.
	{
		FMaterialExpressionUMSLParameter Scale = MakeParameter(TEXT("Scale"), EParameterType::Float, TEXT("Look"));
		Scale.ScalarValue = 2.0f;
		UMaterialUMSLToolset::SetUMSLParameter(UMSL, Scale);
		UMaterialUMSLToolset::SetUMSLParameter(UMSL, MakeParameter(TEXT("Tint"), EParameterType::Float3));
		Scale.ScalarValue = 3.0f;
		UMaterialUMSLToolset::SetUMSLParameter(UMSL, Scale);
		const TArray<FMaterialExpressionUMSLParameter> Added = UMaterialUMSLToolset::GetUMSLParameters(UMSL);
		UTEST_TRUE(TEXT("A parameter of the same name is replaced"), Added.Num() == 2 && Added[0].Name == TEXT("Scale") && Added[0].ScalarValue == 3.0f);

		UMaterialUMSLToolset::RenameUMSLParameter(UMSL, TEXT("Scale"), TEXT("Size"));
		UTEST_TRUE(TEXT("A parameter is renamed"), UMSL->FindParameterIndex(TEXT("Size")) == 0 && UMSL->Parameters[0].ScalarValue == 3.0f);
		UTEST_FALSE(TEXT("A parameter can't take the name of another"), CaptureError([UMSL]() { UMaterialUMSLToolset::RenameUMSLParameter(UMSL, TEXT("Size"), TEXT("Tint")); }).IsEmpty());
		UTEST_FALSE(TEXT("A parameter that isn't can't be renamed"), CaptureError([UMSL]() { UMaterialUMSLToolset::RenameUMSLParameter(UMSL, TEXT("Scale"), TEXT("Other")); }).IsEmpty());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
