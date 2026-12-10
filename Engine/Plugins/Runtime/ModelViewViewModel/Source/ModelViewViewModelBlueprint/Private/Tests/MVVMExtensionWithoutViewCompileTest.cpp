// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "MVVMWidgetBlueprintExtension_View.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "View/MVVMViewClass.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintExtension.h"
#include "WidgetBlueprintFactory.h"

#if WITH_AUTOMATION_WORKER

// A widget Blueprint whose MVVM extension has no view compiles, and gets no view class.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMExtensionWithoutViewCompileTest,
	"System.Plugins.MVVM.Compile.ExtensionWithoutView",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMExtensionWithoutViewCompileTest::RunTest(const FString& /*Parameters*/)
{
	const FString PackageName = TEXT("/Temp/MVVMExtensionWithoutView_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Package = CreatePackage(*PackageName);
	Package->SetFlags(RF_Transient);
	UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
	Factory->ParentClass = UUserWidget::StaticClass();
	const TStrongObjectPtr<UWidgetBlueprint> Blueprint(Cast<UWidgetBlueprint>(Factory->FactoryCreateNew(
		UWidgetBlueprint::StaticClass(), Package, *FPaths::GetBaseFilename(PackageName), RF_Transient | RF_Public, nullptr, GWarn)));
	if (!TestNotNull(TEXT("Fixture Widget Blueprint"), Blueprint.Get()))
	{
		return false;
	}
	Blueprint->SetFlags(RF_Transient);
	// The factory creates the Blueprint as a standalone asset, which would keep it alive after the test.
	ON_SCOPE_EXIT
	{
		Blueprint->ClearFlags(RF_Public | RF_Standalone);
	};

	const UMVVMWidgetBlueprintExtension_View* Extension = UWidgetBlueprintExtension::RequestExtension<UMVVMWidgetBlueprintExtension_View>(Blueprint.Get());
	if (!TestNotNull(TEXT("MVVM extension"), Extension) || !TestNull(TEXT("The extension has no view"), Extension->GetBlueprintView()))
	{
		return false;
	}

	FCompilerResultsLog Log;
	Log.bSilentMode = true;
	FKismetEditorUtilities::CompileBlueprint(Blueprint.Get(), EBlueprintCompileOptions::SkipSave, &Log);

	bool bResult = TestEqual(TEXT("Compile error count"), Log.NumErrors, 0);
	bResult &= TestEqual(TEXT("Compile warning count"), Log.NumWarnings, 0);
	bResult &= TestNull(TEXT("The compile did not create a view"), Extension->GetBlueprintView());
	bResult &= TestEqual(TEXT("No generated function"), Extension->GetGeneratedFunctions().Num(), 0);

	UWidgetBlueprintGeneratedClass* GeneratedClass = Cast<UWidgetBlueprintGeneratedClass>(Blueprint->GeneratedClass);
	if (TestNotNull(TEXT("Widget Blueprint generated class"), GeneratedClass))
	{
		bResult &= TestNull(TEXT("No compiled MVVM view class"), GeneratedClass->GetExtension<UMVVMViewClass>());
	}
	else
	{
		bResult = false;
	}
	return bResult;
}

#endif // WITH_AUTOMATION_WORKER
