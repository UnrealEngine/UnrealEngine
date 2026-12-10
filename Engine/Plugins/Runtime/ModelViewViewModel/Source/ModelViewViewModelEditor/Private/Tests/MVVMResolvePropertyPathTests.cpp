// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Bindings/MVVMFieldPathHelper.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/WidgetSwitcher.h"
#include "Editor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMPropertyPath.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintFactory.h"

#if WITH_AUTOMATION_WORKER

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMResolvePropertyPathTest, "System.Plugins.MVVM.EditorSubsystem.ResolvePropertyPath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMVVMResolvePropertyPathTest::RunTest(const FString& Parameters)
{
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	if (Subsystem == nullptr)
	{
		AddError(TEXT("MVVM editor subsystem is not loaded."));
		return false;
	}

	UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/MVVMResolvePropertyPathTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
	Factory->ParentClass = UUserWidget::StaticClass();
	UWidgetBlueprint* WidgetBlueprint = Cast<UWidgetBlueprint>(Factory->FactoryCreateNew(UWidgetBlueprint::StaticClass(), Package, TEXT("WBP_ResolvePropertyPath"), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	if (WidgetBlueprint == nullptr)
	{
		AddError(TEXT("Failed to create the widget blueprint."));
		return false;
	}
	ON_SCOPE_EXIT
	{
		Package->SetDirtyFlag(false);
		WidgetBlueprint->ClearFlags(RF_Public | RF_Standalone);
	};

	UWidgetSwitcher* Switcher = WidgetBlueprint->WidgetTree->ConstructWidget<UWidgetSwitcher>(UWidgetSwitcher::StaticClass(), TEXT("Switcher"));
	Switcher->bIsVariable = true;
	// The factory adds a root widget when the project sets UUMGEditorProjectSettings::DefaultRootWidget; replace it
	// through the blueprint's variable tracking so the compiler doesn't find a stale or missing widget GUID.
	if (UWidget* FactoryRootWidget = WidgetBlueprint->WidgetTree->RootWidget)
	{
		WidgetBlueprint->WidgetTree->RemoveWidget(FactoryRootWidget);
		WidgetBlueprint->OnVariableRemoved(FactoryRootWidget->GetFName());
	}
	WidgetBlueprint->WidgetTree->RootWidget = Switcher;
	WidgetBlueprint->OnVariableAdded(Switcher->GetFName());
	FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection);

	auto ResolveFieldNames = [this, Subsystem, WidgetBlueprint, Switcher](const TCHAR* PropertyPath, FString& OutFieldNames)
	{
		FString Error;
		const FMVVMBlueprintPropertyPath Path = Subsystem->ResolvePropertyPath(WidgetBlueprint, Switcher, PropertyPath, Error);
		if (!Path.IsValid())
		{
			AddError(FString::Printf(TEXT("'%s' didn't resolve: %s"), PropertyPath, *Error));
			return false;
		}
		OutFieldNames = FString::JoinBy(Path.GetFieldNames(WidgetBlueprint->SkeletonGeneratedClass), TEXT("."), [](const FName& FieldName) { return FieldName.ToString(); });

		const TValueOrError<TArray<UE::MVVM::FMVVMConstFieldVariant>, FText> RuntimeFields = UE::MVVM::FieldPathHelper::GenerateFieldPathList(Path.GetCompleteFields(WidgetBlueprint), true);
		if (RuntimeFields.HasError())
		{
			AddError(FString::Printf(TEXT("'%s' resolved, but the runtime path is invalid: %s"), PropertyPath, *RuntimeFields.GetError().ToString()));
			return false;
		}
		return true;
	};

	auto ExpectResolveError = [this, Subsystem, WidgetBlueprint, Switcher](const TCHAR* PropertyPath, const TCHAR* ExpectedErrorSubstring)
	{
		FString Error;
		const FMVVMBlueprintPropertyPath Path = Subsystem->ResolvePropertyPath(WidgetBlueprint, Switcher, PropertyPath, Error);
		TestFalse(FString::Printf(TEXT("'%s' is refused"), PropertyPath), Path.IsValid());
		TestTrue(FString::Printf(TEXT("Error for '%s' mentions '%s' (got: %s)"), PropertyPath, ExpectedErrorSubstring, *Error), Error.Contains(ExpectedErrorSubstring));
	};

	FString FieldNames;

	// An object-returning getter followed by another getter.
	if (ResolveFieldNames(TEXT("GetParent.GetChildrenCount"), FieldNames))
	{
		TestEqual(TEXT("GetParent.GetChildrenCount fields"), FieldNames, FString(TEXT("GetParent.GetChildrenCount")));
	}

	// A function as the last segment still resolves.
	if (ResolveFieldNames(TEXT("GetChildrenCount"), FieldNames))
	{
		TestEqual(TEXT("GetChildrenCount fields"), FieldNames, FString(TEXT("GetChildrenCount")));
	}

	ExpectResolveError(TEXT("GetChildAt.Visibility"), TEXT("is a function that is not a getter"));
	ExpectResolveError(TEXT("GetChildrenCount.X"), TEXT("doesn't return an object"));
	// The runtime can't evaluate a field of a struct a getter returns.
	ExpectResolveError(TEXT("GetDesiredSize.X"), TEXT("doesn't return an object"));
	ExpectResolveError(TEXT("GetParent.NoSuchField"), TEXT("Cannot find field 'NoSuchField'"));

	return true;
}

#endif // WITH_AUTOMATION_WORKER
