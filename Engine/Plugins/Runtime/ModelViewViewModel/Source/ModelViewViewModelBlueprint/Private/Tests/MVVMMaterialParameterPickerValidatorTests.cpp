// Copyright Epic Games, Inc. All Rights Reserved.

/**
 * Editor-automation tests for the Material Parameter Validator.
 *
 * Two test strategies are used here:
 *
 * 1. Fixture-based (existing tests): Drives FMVVMViewBlueprintCompiler::ValidateMaterialParameterBindings
 *    indirectly by calling FKismetEditorUtilities::CompileBlueprint on a fixture WBP, then
 *    captures the compile log and asserts on error and warning counts.
 *    Fixture WBPs live under /Engine/Test/MVVMValidatorFixture/ (on disk:
 *    Engine/Content/Test/MVVMValidatorFixture/). When a fixture is missing the test logs a
 *    warning and returns true.
 *
 * 2. Programmatic (NestedUserWidgetPath test): Constructs the fixture entirely in C++ to
 *    regression-test cross-widget-boundary material path resolution. No binary
 *    assets required.
 *
 * GlobalMode is configured per-test by mutating
 * UMVVMDeveloperProjectSettings::MaterialParameterValidationMode on the CDO
 * via TGuardValue. The guard restores the prior value when the test exits.
 */

#include "MaterialDomain.h"
#include "Misc/AutomationTest.h"

#include "Animation/WidgetMaterialTrackUtilities.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "MVVMDeveloperProjectSettings.h"
#include "Styling/SlateBrush.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintFactory.h"

#if WITH_AUTOMATION_WORKER

namespace UE::MVVM
{

namespace Private
{
	// Mutate the project setting's MaterialParameterValidationMode on the CDO
	// for the duration of a test. The guard restores the prior value on
	// destruction so subsequent tests run with the ambient mode.
	using FScopedValidationMode = TGuardValue<EMVVMMaterialParameterValidationMode>;

	UWidgetBlueprint* TryLoadFixture(const TCHAR* PackagePath)
	{
		return Cast<UWidgetBlueprint>(StaticLoadObject(UWidgetBlueprint::StaticClass(), nullptr, PackagePath));
	}

	// Compile a WBP and return its error/warning counts. Failing to load the
	// fixture returns a default-constructed FCompileResults (zero counts) so
	// tests can short-circuit gracefully.
	struct FCompileResults
	{
		int32 NumErrors   = 0;
		int32 NumWarnings = 0;
	};

	FCompileResults CompileAndCapture(UWidgetBlueprint* WBP)
	{
		FCompileResults Results;
		if (!WBP)
		{
			return Results;
		}
		FCompilerResultsLog Log;
		FKismetEditorUtilities::CompileBlueprint(WBP, EBlueprintCompileOptions::None, &Log);
		Results.NumErrors   = Log.NumErrors;
		Results.NumWarnings = Log.NumWarnings;
		return Results;
	}
}

// Valid binding compiles clean.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterValidatorValidBindingTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Validator.ValidBinding",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterValidatorValidBindingTest::RunTest(const FString& /*Parameters*/)
{
	Private::FScopedValidationMode Mode(
		GetMutableDefault<UMVVMDeveloperProjectSettings>()->MaterialParameterValidationMode,
		EMVVMMaterialParameterValidationMode::Error);

	UWidgetBlueprint* WBP = Private::TryLoadFixture(TEXT("/Engine/Test/MVVMValidatorFixture/V1_Valid.V1_Valid"));
	if (!WBP)
	{
		AddWarning(TEXT("Fixture WBP /Engine/Test/MVVMValidatorFixture/V1_Valid not found; skipping V1."));
		return true;
	}

	const Private::FCompileResults R = Private::CompileAndCapture(WBP);
	TestEqual(TEXT("V1 valid binding produces zero compile errors"), R.NumErrors, 0);
	TestEqual(TEXT("V1 valid binding produces zero compile warnings"), R.NumWarnings, 0);
	return true;
}


// Typo'd ParameterName fails compile in Error mode.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterValidatorTypoTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Validator.Typo",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterValidatorTypoTest::RunTest(const FString& /*Parameters*/)
{
	Private::FScopedValidationMode Mode(
		GetMutableDefault<UMVVMDeveloperProjectSettings>()->MaterialParameterValidationMode,
		EMVVMMaterialParameterValidationMode::Error);

	UWidgetBlueprint* WBP = Private::TryLoadFixture(TEXT("/Engine/Test/MVVMValidatorFixture/V2_TypoFName.V2_TypoFName"));
	if (!WBP)
	{
		AddWarning(TEXT("Fixture WBP /Engine/Test/MVVMValidatorFixture/V2_TypoFName not found; skipping V2."));
		return true;
	}

	const Private::FCompileResults R = Private::CompileAndCapture(WBP);
	TestTrue(TEXT("V2 typo produces at least one compile error"), R.NumErrors >= 1);
	return true;
}


// GlobalMode=Off short-circuit (typo fixture) -- when GlobalMode=Off the
// validator must emit zero diagnostics regardless of binding state. Reuses
// the V2 typo fixture.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterValidatorOffModeTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Validator.OffMode",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterValidatorOffModeTest::RunTest(const FString& /*Parameters*/)
{
	Private::FScopedValidationMode Mode(
		GetMutableDefault<UMVVMDeveloperProjectSettings>()->MaterialParameterValidationMode,
		EMVVMMaterialParameterValidationMode::Off);

	UWidgetBlueprint* WBP = Private::TryLoadFixture(TEXT("/Engine/Test/MVVMValidatorFixture/V2_TypoFName.V2_TypoFName"));
	if (!WBP)
	{
		AddWarning(TEXT("Fixture WBP /Engine/Test/MVVMValidatorFixture/V2_TypoFName not found; skipping Off-mode test."));
		return true;
	}

	const Private::FCompileResults R = Private::CompileAndCapture(WBP);
	TestEqual(TEXT("GlobalMode=Off emits zero errors even on typo"), R.NumErrors, 0);
	TestEqual(TEXT("GlobalMode=Off emits zero warnings even on typo"), R.NumWarnings, 0);
	return true;
}


// In Warn mode an Error-class scenario must demote to a Warning, not a compile
// failure.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterValidatorWarnModeDemoteTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Validator.WarnModeDemote",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterValidatorWarnModeDemoteTest::RunTest(const FString& /*Parameters*/)
{
	Private::FScopedValidationMode Mode(
		GetMutableDefault<UMVVMDeveloperProjectSettings>()->MaterialParameterValidationMode,
		EMVVMMaterialParameterValidationMode::Warn);

	UWidgetBlueprint* WBP = Private::TryLoadFixture(TEXT("/Engine/Test/MVVMValidatorFixture/V2_TypoFName.V2_TypoFName"));
	if (!WBP)
	{
		AddWarning(TEXT("Fixture WBP /Engine/Test/MVVMValidatorFixture/V2_TypoFName not found; skipping Warn-mode demote test."));
		return true;
	}

	const Private::FCompileResults R = Private::CompileAndCapture(WBP);
	TestEqual(TEXT("Warn mode demotes Error to Warning -- zero errors"), R.NumErrors, 0);
	TestTrue(TEXT("Warn mode produces at least one warning on typo"), R.NumWarnings >= 1);
	return true;
}


// Unset ParameterName (pin literal default empty, shows <select parameter> in the picker)
// against a cleanly-resolving material must fail compile in Error mode. The conversion
// would silently no-op at runtime because UMaterialInstanceDynamic::SetScalarParameterValue
// against NAME_None is a no-op.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterValidatorUnsetNameErrorTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Validator.UnsetNameError",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterValidatorUnsetNameErrorTest::RunTest(const FString& /*Parameters*/)
{
	Private::FScopedValidationMode Mode(
		GetMutableDefault<UMVVMDeveloperProjectSettings>()->MaterialParameterValidationMode,
		EMVVMMaterialParameterValidationMode::Error);

	UWidgetBlueprint* WBP = Private::TryLoadFixture(TEXT("/Engine/Test/MVVMValidatorFixture/V_UnsetName.V_UnsetName"));
	if (!WBP)
	{
		AddWarning(TEXT("Fixture WBP /Engine/Test/MVVMValidatorFixture/V_UnsetName not found; skipping unset-name Error test."));
		return true;
	}

	const Private::FCompileResults R = Private::CompileAndCapture(WBP);
	TestTrue(TEXT("Unset ParameterName produces at least one compile error in Error mode"), R.NumErrors >= 1);
	return true;
}


// In Warn mode the unset-name Error must demote to a Warning, not a compile failure.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterValidatorUnsetNameWarnTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Validator.UnsetNameWarn",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterValidatorUnsetNameWarnTest::RunTest(const FString& /*Parameters*/)
{
	Private::FScopedValidationMode Mode(
		GetMutableDefault<UMVVMDeveloperProjectSettings>()->MaterialParameterValidationMode,
		EMVVMMaterialParameterValidationMode::Warn);

	UWidgetBlueprint* WBP = Private::TryLoadFixture(TEXT("/Engine/Test/MVVMValidatorFixture/V_UnsetName.V_UnsetName"));
	if (!WBP)
	{
		AddWarning(TEXT("Fixture WBP /Engine/Test/MVVMValidatorFixture/V_UnsetName not found; skipping unset-name Warn test."));
		return true;
	}

	const Private::FCompileResults R = Private::CompileAndCapture(WBP);
	TestEqual(TEXT("Warn mode demotes unset-name Error to Warning -- zero errors"), R.NumErrors, 0);
	TestTrue(TEXT("Warn mode produces at least one warning on unset name"), R.NumWarnings >= 1);
	return true;
}


// GlobalMode=Off short-circuits the validator entirely, including for unset names.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterValidatorUnsetNameOffTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Validator.UnsetNameOff",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterValidatorUnsetNameOffTest::RunTest(const FString& /*Parameters*/)
{
	Private::FScopedValidationMode Mode(
		GetMutableDefault<UMVVMDeveloperProjectSettings>()->MaterialParameterValidationMode,
		EMVVMMaterialParameterValidationMode::Off);

	UWidgetBlueprint* WBP = Private::TryLoadFixture(TEXT("/Engine/Test/MVVMValidatorFixture/V_UnsetName.V_UnsetName"));
	if (!WBP)
	{
		AddWarning(TEXT("Fixture WBP /Engine/Test/MVVMValidatorFixture/V_UnsetName not found; skipping unset-name Off test."));
		return true;
	}

	const Private::FCompileResults R = Private::CompileAndCapture(WBP);
	TestEqual(TEXT("GlobalMode=Off emits zero errors on unset name"), R.NumErrors, 0);
	TestEqual(TEXT("GlobalMode=Off emits zero warnings on unset name"), R.NumWarnings, 0);
	return true;
}

// Regression: GetMaterialHandle must resolve a 3-segment path that crosses a
// nested UserWidget boundary (Outer.Inner.Brush) at design/compile time.  The
// outer widget's FObjectProperty pointing at the inner UserWidget is null on
// PreCompile template instances because Initialize() has not run.  Without the
// WITH_EDITOR archetype-tree fallback in GetPropertyValueByPath, any valid MVVM
// binding of this form silently emits a "no resolvable design-time material"
// false-positive at compile time.
//
// Fixture topology: inner WBP (UImage "Img", bIsVariable) nested inside outer
// WBP as child widget "Inner" (bIsVariable).  Path: ["Inner", "Img", "Brush"].
//
// Precondition B (Inner null on uninitialized outer template) is asserted:
// if it fails the fixture doesn't reproduce the regression and a PASS means nothing.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterValidator_NestedUserWidgetPath,
	"System.Plugins.MVVM.MaterialParameterPicker.Validator.NestedUserWidgetPath",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterValidator_NestedUserWidgetPath::RunTest(const FString& /*Parameters*/)
{
	auto MakeTransientWBP = [&](const FString& Suffix) -> UWidgetBlueprint*
	{
		const FString PkgName = FString::Printf(TEXT("/Temp/MVVMNestedPathFixture_%s_%s"),
			*Suffix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));

		UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
		Factory->ParentClass               = UUserWidget::StaticClass();

		UPackage* Pkg = CreatePackage(*PkgName);
		Pkg->SetFlags(RF_Transient);

		return Cast<UWidgetBlueprint>(Factory->FactoryCreateNew(
			UWidgetBlueprint::StaticClass(), Pkg,
			*FPaths::GetBaseFilename(PkgName),
			RF_Transient | RF_Public, nullptr, GWarn));
	};

	// --- Inner widget: UImage "Img" (bIsVariable, material on brush) ----------
	UWidgetBlueprint* InnerWBP = MakeTransientWBP(TEXT("Inner"));
	if (!TestNotNull(TEXT("Inner WBP created"), InnerWBP)) { return false; }

	UImage* Img = InnerWBP->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Img"));
	InnerWBP->WidgetTree->RootWidget = Img;
	Img->bIsVariable = true;

	// Material on the archetype brush — what the 3-segment fallback path must find.
	FSlateBrush Brush;
	Brush.SetResourceObject(UMaterial::GetDefaultMaterial(MD_Surface));
	Img->SetBrush(Brush);

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(InnerWBP);
	FKismetEditorUtilities::CompileBlueprint(InnerWBP, EBlueprintCompileOptions::SkipGarbageCollection);

	UWidgetBlueprintGeneratedClass* InnerGenClass =
		Cast<UWidgetBlueprintGeneratedClass>(InnerWBP->GeneratedClass);
	if (!TestNotNull(TEXT("Inner Blueprint compiled"), InnerGenClass)) { return false; }

	// --- Outer widget: hosts Inner as a named child widget "Inner" (bIsVariable) --
	UWidgetBlueprint* OuterWBP = MakeTransientWBP(TEXT("Outer"));
	if (!TestNotNull(TEXT("Outer WBP created"), OuterWBP)) { return false; }

	// bIsVariable=true: the compiler emits an FObjectProperty "Inner" on the
	// outer generated class; Initialize() wires it at runtime, but the
	// uninitialized template leaves it null — the exact regression condition.
	UUserWidget* InnerSlot = OuterWBP->WidgetTree->ConstructWidget<UUserWidget>(
		InnerGenClass, TEXT("Inner"));
	OuterWBP->WidgetTree->RootWidget = InnerSlot;
	InnerSlot->bIsVariable = true;

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(OuterWBP);
	FKismetEditorUtilities::CompileBlueprint(OuterWBP, EBlueprintCompileOptions::SkipGarbageCollection);

	UWidgetBlueprintGeneratedClass* OuterGenClass =
		Cast<UWidgetBlueprintGeneratedClass>(OuterWBP->GeneratedClass);
	if (!TestNotNull(TEXT("Outer Blueprint compiled"), OuterGenClass)) { return false; }

	// Uninitialized outer template: simulates the design-time PreCompile state.
	UUserWidget* Template = NewObject<UUserWidget>(
		GetTransientPackage(), OuterGenClass, NAME_None, RF_Transient);

	// Precondition A: "Inner" FObjectProperty exists on the outer generated class.
	const FObjectProperty* InnerProp = FindFProperty<FObjectProperty>(OuterGenClass, TEXT("Inner"));
	if (!TestNotNull(TEXT("'Inner' FObjectProperty exists on outer generated class"), InnerProp))
	{
		return false;
	}

	// Precondition B: "Inner" is null on the uninitialized template.
	// If this fails, the fixture doesn't reproduce the regression and a PASS means nothing.
	if (!TestNull(
		TEXT("'Inner' is null on uninitialized outer template (regression precondition)"),
		Cast<UUserWidget>(InnerProp->GetObjectPropertyValue_InContainer(Template))))
	{
		return false;
	}

	// 3-segment path crosses the widget boundary — exercises the archetype-tree fallback.
	const TArray<FName> Path = { TEXT("Inner"), TEXT("Img"), TEXT("Brush") };
	const FWidgetMaterialHandle Handle =
		WidgetMaterialTrackUtilities::GetMaterialHandleWithWidgetTraversal(Template, Path);

	TestTrue(
		TEXT("Handle resolves cross-boundary path via archetype-tree fallback"),
		Handle.IsValid());

	return true;
}

} // namespace UE::MVVM

#endif // WITH_AUTOMATION_WORKER
