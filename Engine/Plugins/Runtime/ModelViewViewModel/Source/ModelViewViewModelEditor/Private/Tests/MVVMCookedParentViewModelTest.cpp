// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Editor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewModelContext.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMFieldValueChangedTest.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintFactory.h"

#if WITH_AUTOMATION_WORKER

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMCookedParentViewModelTest, "System.Plugins.MVVM.CookedParentViewModel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMVVMCookedParentViewModelTest::RunTest(const FString& Parameters)
{
	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("MVVM editor subsystem"), Subsystem))
	{
		return false;
	}

	auto CreateWidgetBlueprint = [](const TCHAR* Name, UClass* ParentClass) -> UWidgetBlueprint*
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/MVVMCookedParentViewModelTest_%s_%s"), Name, *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
		Factory->ParentClass = ParentClass;
		return Cast<UWidgetBlueprint>(Factory->FactoryCreateNew(UWidgetBlueprint::StaticClass(), Package, Name, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	};

	UWidgetBlueprint* ParentBlueprint = CreateWidgetBlueprint(TEXT("WBP_CookedParent"), UUserWidget::StaticClass());
	if (!TestNotNull(TEXT("Parent widget blueprint"), ParentBlueprint))
	{
		return false;
	}
	UWidgetBlueprint* ChildBlueprint = nullptr;
	ON_SCOPE_EXIT
	{
		// The undo buffer still references the blueprints, so they are left to the garbage collector.
		for (UWidgetBlueprint* Blueprint : { ChildBlueprint, ParentBlueprint })
		{
			if (Blueprint)
			{
				Blueprint->GetPackage()->SetDirtyFlag(false);
				Blueprint->ClearFlags(RF_Public | RF_Standalone);
			}
		}
	};

	UMVVMBlueprintView* ParentView = Subsystem->RequestView(ParentBlueprint);
	const FGuid ViewModelId = Subsystem->AddViewModel(ParentBlueprint, UMVVMFieldValueChangedTest::StaticClass());
	const FMVVMBlueprintViewModelContext* ParentViewModel = ParentView ? ParentView->FindViewModel(ViewModelId) : nullptr;
	if (!TestNotNull(TEXT("Parent viewmodel"), ParentViewModel))
	{
		return false;
	}
	const FName ViewModelName = ParentViewModel->GetViewModelName();
	// A parent class only keeps compiled viewmodel sources when it has a view class, which needs bindings or this setting.
	ParentView->GetSettings()->bCreateViewWithoutBindings = true;
	FKismetEditorUtilities::CompileBlueprint(ParentBlueprint, EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection);

	UWidgetBlueprintGeneratedClass* ParentClass = Cast<UWidgetBlueprintGeneratedClass>(ParentBlueprint->GeneratedClass);
	if (!TestNotNull(TEXT("Parent generated class"), ParentClass))
	{
		return false;
	}

	ChildBlueprint = CreateWidgetBlueprint(TEXT("WBP_ChildOfCooked"), ParentClass);
	if (!TestNotNull(TEXT("Child widget blueprint"), ChildBlueprint))
	{
		return false;
	}
	const UMVVMBlueprintView* ChildView = Subsystem->RequestView(ChildBlueprint);
	TestNotNull(TEXT("Uncooked parent: viewmodel found through the parent blueprint"), ChildView->FindViewModelInHierarchy(ViewModelId));

	// Simulate the cooked editor: a cooked widget class has no ClassGeneratedBy, lives in a cooked package, and answers property
	// guid lookups from its cooked guids.
	UPackage* ParentPackage = ParentClass->GetPackage();
	const bool bParentWasCooked = ParentClass->bCooked;
	ParentClass->ClassGeneratedBy = nullptr;
	ParentClass->bCooked = true;
	ParentClass->CookedPropertyGuids = ParentClass->PropertyGuids;
	ParentPackage->SetPackageFlags(PKG_Cooked);
	ON_SCOPE_EXIT
	{
		ParentPackage->ClearPackageFlags(PKG_Cooked);
		ParentClass->CookedPropertyGuids.Reset();
		ParentClass->bCooked = bParentWasCooked;
		ParentClass->ClassGeneratedBy = ParentBlueprint;
	};

	const FMVVMBlueprintViewModelContext* ById = ChildView->FindViewModelInHierarchy(ViewModelId);
	if (TestNotNull(TEXT("Cooked parent: viewmodel found by id"), ById))
	{
		TestEqual(TEXT("Cooked parent: viewmodel name"), ById->GetViewModelName(), ViewModelName);
		TestEqual(TEXT("Cooked parent: viewmodel class"), ById->GetViewModelClass(), UMVVMFieldValueChangedTest::StaticClass());
		TestFalse(TEXT("Cooked parent: viewmodel cannot be removed from the child"), ById->bCanRemove);
	}

	const FMVVMBlueprintViewModelContext* ByName = ChildView->FindViewModelInHierarchy(ViewModelName);
	if (TestNotNull(TEXT("Cooked parent: viewmodel found by name"), ByName))
	{
		TestEqual(TEXT("Cooked parent: viewmodel id by name"), ByName->GetViewModelId(), ViewModelId);
	}

	const TArray<FMVVMBlueprintViewModelContext> Inherited = ChildView->GetInheritedViewModels();
	TestTrue(TEXT("Cooked parent: viewmodel is inherited"), Inherited.ContainsByPredicate([&ViewModelId](const FMVVMBlueprintViewModelContext& Other)
		{
			return Other.GetViewModelId() == ViewModelId;
		}));

	return true;
}

#endif // WITH_AUTOMATION_WORKER
