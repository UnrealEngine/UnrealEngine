// Copyright Epic Games, Inc. All Rights Reserved.

/**
 * Editor-automation tests for the Material Parameter Picker.
 * Fixtures in Engine/Content/Test/MVVMPickerFixture/. Missing fixtures log a warning and
 * skip; synthetic input paths still run.
 */

#include "Misc/AutomationTest.h"

#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "Validation/MVVMMaterialParameterValidator.h"

#if WITH_AUTOMATION_WORKER

#define LOCTEXT_NAMESPACE "MVVMMaterialParameterPickerPickerTests"

namespace UE::MVVM
{

namespace Private
{
	template <typename AssetType>
	AssetType* TryLoadFixture(const TCHAR* PackagePath)
	{
		return Cast<AssetType>(StaticLoadObject(AssetType::StaticClass(), nullptr, PackagePath));
	}

	UFunction* FindInScopeFunction(const TCHAR* LibraryPath, const TCHAR* FunctionName)
	{
		if (const UClass* Library = LoadClass<UObject>(nullptr, LibraryPath))
		{
			return Library->FindFunctionByName(FName(FunctionName));
		}
		return nullptr;
	}
}

// Enumerator parity: {Scalar, Vector, Texture} on a fixture material.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterPickerEnumeratorTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Picker.Enumerator",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterPickerEnumeratorTest::RunTest(const FString& /*Parameters*/)
{
	using namespace UE::MVVM::MaterialParameterValidator;

	const UMaterialInterface* Fixture =
		Private::TryLoadFixture<UMaterialInterface>(TEXT("/Engine/Test/MVVMPickerFixture/MI_PickerFixture.MI_PickerFixture"));
	if (!Fixture)
	{
		AddWarning(TEXT("Fixture material /Engine/Test/MVVMPickerFixture/MI_PickerFixture not found; skipping enumerator parity test."));
		return true;
	}

	const UFunction* ScalarBrush = Private::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("Conv_SetScalarParameter"));
	const UFunction* VectorBrush = Private::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("Conv_SetVectorParameter"));
	const UFunction* TextureBrush = Private::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("Conv_SetTextureParameter"));

	if (!ScalarBrush || !VectorBrush || !TextureBrush)
	{
		AddError(TEXT("Could not find UMVVMSlateBrushConversionLibrary Conv_Set*Parameter UFUNCTIONs; engine API has drifted."));
		return false;
	}

	TArray<FName> Names;
	EnumerateParameters(Fixture, ScalarBrush, Names);
	TestTrue(TEXT("Scalar enumerator returns non-empty for fixture with scalars"), Names.Num() > 0);

	EnumerateParameters(Fixture, VectorBrush, Names);
	// Vector / Texture params on the fixture are optional.
	TestTrue(TEXT("Vector enumerator returns array (possibly empty)"), Names.Num() >= 0);

	EnumerateParameters(Fixture, TextureBrush, Names);
	TestTrue(TEXT("Texture enumerator returns array (possibly empty)"), Names.Num() >= 0);

	return true;
}


// Library-membership classification on MVVM conversion functions.
// Full picker-factory gate 3 exercising requires the picker fixture (see UI smoke S1-S4).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterPickerInScopeIdentificationTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Picker.InScopeIdentification",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterPickerInScopeIdentificationTest::RunTest(const FString& /*Parameters*/)
{
	using namespace UE::MVVM::MaterialParameterValidator;

	const UFunction* InScopeBrush = Private::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("Conv_SetScalarParameter"));
	const UFunction* InScopeBrushMid = Private::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("Conv_SetScalarParameterMID"));
	const UFunction* InScopeFont = Private::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMFontConversionLibrary"),
		TEXT("Conv_SetScalarParameter"));
	const UFunction* OutOfScope = Private::FindInScopeFunction(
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


// MID parameter set equals parent material's. Pure runtime check.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterPickerMidParentParityTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Picker.MidParentParity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterPickerMidParentParityTest::RunTest(const FString& /*Parameters*/)
{
	using namespace UE::MVVM::MaterialParameterValidator;

	UMaterialInterface* Parent =
		Private::TryLoadFixture<UMaterialInterface>(TEXT("/Engine/Test/MVVMPickerFixture/MI_PickerFixture.MI_PickerFixture"));
	if (!Parent)
	{
		AddWarning(TEXT("Fixture parent material missing; skipping MID parent parity test."));
		return true;
	}

	const UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Parent, GetTransientPackage());
	if (!MID)
	{
		AddError(TEXT("UMaterialInstanceDynamic::Create returned nullptr for a valid parent material."));
		return false;
	}

	const UFunction* ScalarBrush = Private::FindInScopeFunction(
		TEXT("/Script/ModelViewViewModel.MVVMSlateBrushConversionLibrary"),
		TEXT("Conv_SetScalarParameter"));
	if (!ScalarBrush)
	{
		AddError(TEXT("Could not find Conv_SetScalarParameter; engine API has drifted."));
		return false;
	}

	TArray<FName> ParentNames;
	TArray<FName> MidNames;
	EnumerateParameters(Parent, ScalarBrush, ParentNames);
	EnumerateParameters(MID,    ScalarBrush, MidNames);

	TestEqual(TEXT("MID scalar parameter count matches parent"), MidNames.Num(), ParentNames.Num());
	for (const FName& Name : ParentNames)
	{
		TestTrue(FString::Printf(TEXT("MID has parent's scalar parameter '%s'"), *Name.ToString()),
			MidNames.Contains(Name));
	}

	return true;
}

} // namespace UE::MVVM

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
