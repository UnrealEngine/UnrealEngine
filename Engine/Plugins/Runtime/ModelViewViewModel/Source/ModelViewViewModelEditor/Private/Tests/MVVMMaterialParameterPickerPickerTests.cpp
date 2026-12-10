// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Editor-automation tests for the Material Parameter Picker.

#include "Misc/AutomationTest.h"

#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Guid.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "Validation/MVVMMaterialParameterValidator.h"

#if WITH_EDITOR
#include "Materials/MaterialInstanceConstantBuildData.h"
#endif

#if WITH_AUTOMATION_WORKER

#define LOCTEXT_NAMESPACE "MVVMMaterialParameterPickerPickerTests"

namespace UE::MVVM
{

namespace MaterialParameterPickerTests
{
	const FName ScalarParameterName(TEXT("FixtureScalar"));
	const FName VectorParameterName(TEXT("FixtureVector"));
	const FName TextureParameterName(TEXT("FixtureTexture"));

	template <typename ExpressionType>
	static void AddParameter(UMaterial& Material, FName ParameterName)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Material, NAME_None, RF_Transient);
		Expression->Material = &Material;
		Expression->ParameterName = ParameterName;
		Expression->ExpressionGUID = FGuid::NewGuid();
		Material.GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
	}

	struct FMaterialFixture
	{
		TStrongObjectPtr<UMaterial> Material;
		TStrongObjectPtr<UMaterialInstanceConstant> Instance;

		FMaterialFixture()
			: Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient))
			, Instance(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient))
		{
			AddParameter<UMaterialExpressionScalarParameter>(*Material.Get(), ScalarParameterName);
			AddParameter<UMaterialExpressionVectorParameter>(*Material.Get(), VectorParameterName);
			AddParameter<UMaterialExpressionTextureSampleParameter2D>(*Material.Get(), TextureParameterName);
			Material->UpdateCachedExpressionData();
			Instance->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Material.Get(), /*RecacheShader*/ false);
		}
	};

	static UFunction* FindInScopeFunction(const TCHAR* LibraryPath, const TCHAR* FunctionName)
	{
		if (const UClass* Library = LoadClass<UObject>(nullptr, LibraryPath))
		{
			return Library->FindFunctionByName(FName(FunctionName));
		}
		return nullptr;
	}

	static void TestParameterNames(FAutomationTestBase& Test, const UMaterialInterface* Material)
	{
		struct FParameterCase
		{
			const TCHAR* FunctionName;
			FName ExpectedName;
		};
		const FParameterCase Cases[] =
		{
			{ TEXT("Conv_SetScalarParameter"), ScalarParameterName },
			{ TEXT("Conv_SetVectorParameter"), VectorParameterName },
			{ TEXT("Conv_SetTextureParameter"), TextureParameterName },
		};

		for (const FParameterCase& Case : Cases)
		{
			const UFunction* Function = FindInScopeFunction(
				TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"), Case.FunctionName);
			if (!Test.TestNotNull(Case.FunctionName, Function))
			{
				continue;
			}

			TArray<FName> Names;
			MaterialParameterValidator::EnumerateParameters(Material, Function, Names);
			const FString Context = FString::Printf(TEXT("%s %s"), *Material->GetClass()->GetName(), Case.FunctionName);
			Test.TestEqual(Context + TEXT(" parameter count"), Names.Num(), 1);
			Test.TestTrue(Context + TEXT(" contains the expected parameter"), Names.Contains(Case.ExpectedName));
		}
	}
}

// Enumerator parity: {Scalar, Vector, Texture} on a fixture material.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterPickerEnumeratorTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Picker.Enumerator",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterPickerEnumeratorTest::RunTest(const FString& /*Parameters*/)
{
	const MaterialParameterPickerTests::FMaterialFixture Fixture;
	MaterialParameterPickerTests::TestParameterNames(*this, Fixture.Material.Get());
	MaterialParameterPickerTests::TestParameterNames(*this, Fixture.Instance.Get());
	return true;
}


// Library-membership classification on MVVM conversion functions.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterPickerInScopeIdentificationTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Picker.InScopeIdentification",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterPickerInScopeIdentificationTest::RunTest(const FString& /*Parameters*/)
{
	using namespace UE::MVVM::MaterialParameterValidator;

	const UFunction* InScopeBrush = MaterialParameterPickerTests::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("Conv_SetScalarParameter"));
	const UFunction* InScopeBrushMid = MaterialParameterPickerTests::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("Conv_SetScalarParameterMID"));
	const UFunction* InScopeFont = MaterialParameterPickerTests::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMFontConversionLibrary"),
		TEXT("Conv_SetScalarParameter"));
	const UFunction* OutOfScope = MaterialParameterPickerTests::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("TryGetDynamicMaterial"));

	if (!InScopeBrush || !InScopeBrushMid || !InScopeFont)
	{
		AddError(TEXT("Could not find expected MVVM conversion-library UFUNCTIONs; engine API has drifted."));
		return false;
	}

	TestTrue(TEXT("Brush Conv_SetScalarParameter is in scope"),    IsInScopeConversionFunction(InScopeBrush));
	TestTrue(TEXT("Brush Conv_SetScalarParameterMID is in scope"), IsInScopeConversionFunction(InScopeBrushMid));
	TestTrue(TEXT("Font Conv_SetScalarParameter is in scope"),     IsInScopeConversionFunction(InScopeFont));

	TestTrue(TEXT("Brush Conv_SetScalarParameterMID identifies as MID variant"), IsMidVariant(InScopeBrushMid));
	TestFalse(TEXT("Brush Conv_SetScalarParameter does NOT identify as MID variant"), IsMidVariant(InScopeBrush));

	// Private helper without MVVMBindToDestination metadata; must classify as out-of-scope.
	if (OutOfScope)
	{
		TestFalse(TEXT("Private helper functions are NOT in scope"), IsInScopeConversionFunction(OutOfScope));
	}

	TestFalse(TEXT("Null function is NOT in scope"),  IsInScopeConversionFunction(nullptr));
	TestFalse(TEXT("Null function is NOT MID"),       IsMidVariant(nullptr));

	return true;
}


// MID parameter sets match the material-instance parent's known names.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterPickerMidParentParityTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Picker.MidParentParity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterPickerMidParentParityTest::RunTest(const FString& /*Parameters*/)
{
	const MaterialParameterPickerTests::FMaterialFixture Fixture;
	const TStrongObjectPtr<UMaterialInstanceDynamic> MID(
		UMaterialInstanceDynamic::Create(Fixture.Instance.Get(), GetTransientPackage()));
	if (!TestNotNull(TEXT("MID created from the material instance"), MID.Get()))
	{
		return false;
	}

	MaterialParameterPickerTests::TestParameterNames(*this, Fixture.Instance.Get());
	MaterialParameterPickerTests::TestParameterNames(*this, MID.Get());
	return true;
}

} // namespace UE::MVVM

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
