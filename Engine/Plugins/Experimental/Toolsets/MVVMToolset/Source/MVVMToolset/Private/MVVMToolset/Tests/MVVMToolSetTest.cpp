// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Editor.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMTestFlags.h"
#include "MVVMTestFixtures.h"
#include "MVVMToolset/MVVMToolset.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"

#include "Kismet2/BlueprintEditorUtils.h"

#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

BEGIN_DEFINE_SPEC(FMVVMTest_WorkingPath,
	"AIAssistant.Toolsets.MVVM.WorkingPath", MVVMToolSetTest::Flags)
	UWidgetBlueprint* WidgetBlueprint = nullptr;
	UBlueprint* ViewModel = nullptr;
	int32 TestCounter = 0;
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> Handler;
END_DEFINE_SPEC(FMVVMTest_WorkingPath)

void FMVVMTest_WorkingPath::Define()
{
	BeforeEach([this]()
	{
		MVVMToolSetTest::RegisterTestMountPoint();
		FString ViewModelName = FString::Printf(TEXT("VM_WorkingPath_%d"), TestCounter);
		ViewModel = UMVVMToolset::CreateViewModel(ViewModelName, MVVMToolSetTest::TestMountPoint, nullptr);
		FString WidgetBlueprintName = FString::Printf(TEXT("WWidgetBlueprint_WorkingPath_%d"), TestCounter++);
		WidgetBlueprint = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(WidgetBlueprintName);
		Handler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		
		if (IsValid(WidgetBlueprint) && IsValid(ViewModel))
		{
			UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel->SkeletonGeneratedClass);
		}

		if (IsValid(ViewModel))
		{
			//Assumed ViewModel variables 
			UMVVMToolset::AddViewModelProperty(ViewModel, TEXT("Health"), TEXT("float"), TEXT(""));
		}
	});

	AfterEach([this]()
	{
		Handler.Reset();
		WidgetBlueprint = nullptr;
		ViewModel = nullptr;
		MVVMToolSetTest::UnregisterTestMountPoint();
	});

	// ---- CreateViewModel ----

	It("CreateViewModel returns non-null blueprint", [this]()
	{
		TestNotNull(TEXT("ViewModel created"), ViewModel);
	});

	It("CreateViewModel with native parent class succeeds", [this]()
	{
		FString Name = FString::Printf(TEXT("VM_CustomParent_%d"), TestCounter);
		UBlueprint* CustomViewModel = UMVVMToolset::CreateViewModel(Name, MVVMToolSetTest::TestMountPoint, UMVVMTestBaseViewModel::StaticClass());
		TestNotNull(TEXT("ViewModel created with custom parent"), CustomViewModel);
	});

	// ---- AddViewModelProperty ----

	It("AddViewModelProperty returns true for a valid float property", [this]()
	{
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(ViewModel))
		{
			AddInfo(TEXT("Skipped: [Invalid Test ViewModel Blueprint]"));
			return;
		}

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::AddViewModelProperty(ViewModel, TEXT("Stamina"), TEXT("float"), TEXT(""));
		});
		TestTrue(TEXT("Property added"), Handler->GetException().IsEmpty());
	});

	It("AddViewModelProperty returns true for a valid bool property with default value", [this]()
	{
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(ViewModel))
		{
			AddInfo(TEXT("Skipped: [Invalid Test ViewModel Blueprint]"));
			return;
		}

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::AddViewModelProperty(ViewModel, TEXT("bIsAlive"), TEXT("bool"), TEXT("true"));
		});
		TestTrue(TEXT("Bool property added"), Handler->GetException().IsEmpty());
	});

	It("AddViewModelProperty adds multiple distinct properties", [this]()
	{
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(ViewModel))
		{
			AddInfo(TEXT("Skipped: [Invalid Test ViewModel Blueprint]"));
			return;
		}

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::AddViewModelProperty(ViewModel, TEXT("Stamina"), TEXT("float"), TEXT(""));
			UMVVMToolset::AddViewModelProperty(ViewModel, TEXT("Shield"),  TEXT("float"), TEXT(""));
		});
		TestTrue(TEXT("Properties added"), Handler->GetException().IsEmpty());
	});

	// ---- ListViewModels ----

	It("ListViewModels includes the created ViewModel", [this]()
	{
		TArray<UClass*> ViewModels = UMVVMToolset::ListViewModels(MVVMToolSetTest::TestMountPoint);
		TestTrue(TEXT("At least one ViewModel found"), ViewModels.Num() > 0);
	});
	
	It("ListViewModels honors search path argument", [this]()
	{
		TArray<UClass*> ViewModels = UMVVMToolset::ListViewModels(TEXT("/Nonexistent/Path"));
		TestTrue(TEXT("No ViewModel found"), ViewModels.Num() == 0);
	});

	It("ListViewModels with empty search path returns all ViewModels", [this]()
	{
		TArray<UClass*> ViewModels = UMVVMToolset::ListViewModels(TEXT(""));
		TestTrue(TEXT("Non-empty result with empty search path"), ViewModels.Num() > 0);
	});

	It("ListViewModels with returns native ViewModels", [this]()
	{
		TArray<UClass*> ViewModels = UMVVMToolset::ListViewModels(TEXT(""));
		TestTrue(TEXT("Native ViewModel class in results"), ViewModels.Contains(UMVVMTestBaseViewModel::StaticClass()));
	});

	// ---- WidgetBlueprint with MVVM ----

	It("CreateTestWidgetBlueprintWithMVVM produces a valid blueprint", [this]()
	{
		TestNotNull(TEXT("Widget WidgetBlueprint created"), WidgetBlueprint);
	});

	// ---- AddViewModelToWidget ----

	It("AddViewModelToWidget makes the ViewModel visible via ListWidgetViewModels", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		// BeforeEach already called AddViewModelToWidget — verify it registered
		TArray<UClass*> ViewModels = UMVVMToolset::ListWidgetViewModels(WidgetBlueprint);
		TestTrue(TEXT("ViewModel visible on widget"), ViewModels.Num() > 0);
	});

	It("AddViewModelToWidget makes native ViewModel visible via ListWidgetViewModels", [this]()
	{
		FString FreshName = FString::Printf(TEXT("WWidgetBlueprint_NoVM_%d"), TestCounter);
		UWidgetBlueprint* FreshWidget = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(FreshName);
		TestNotNull(TEXT("Fresh widget created"), FreshWidget);
		if (!IsValid(FreshWidget))
		{
			AddInfo(TEXT("Skipped: [Could not create fresh widget]"));
			return;
		}

		UMVVMToolset::AddViewModelToWidget(FreshWidget, UMVVMTestBaseViewModel::StaticClass());

		TArray<UClass*> ViewModels = UMVVMToolset::ListWidgetViewModels(FreshWidget);
		TestTrue(TEXT("Native ViewModel on fresh widget"), ViewModels.Contains(UMVVMTestBaseViewModel::StaticClass()));
	});


	// ---- ListWidgetViewModels ----

	It("ListWidgetViewModels returns empty for widget with no ViewModels assigned", [this]()
	{
		FString FreshName = FString::Printf(TEXT("WWidgetBlueprint_NoVM_%d"), TestCounter);
		UWidgetBlueprint* FreshWidget = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(FreshName);
		TestNotNull(TEXT("Fresh widget created"), FreshWidget);
		if (!IsValid(FreshWidget))
		{
			AddInfo(TEXT("Skipped: [Could not create fresh widget]"));
			return;
		}

		TArray<UClass*> ViewModels = UMVVMToolset::ListWidgetViewModels(FreshWidget);
		TestEqual(TEXT("No ViewModels on fresh widget"), ViewModels.Num(), 0);
	});

	// ---- ListWidgetViewBindings ----

	It("ListWidgetViewBindings returns empty array on fresh blueprint", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("No bindings on fresh blueprint"), Bindings.Num(), 0);
	});

	// ---- CreateViewBinding ----

	It("CreateViewBinding returns a valid GUID", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_BindDest_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}

		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid BindingId = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);
		TestTrue(TEXT("Binding GUID is valid"), BindingId.IsValid());
	});

	It("CreateViewBinding adds a binding visible via ListWidgetViewBindings", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_BindDestList_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("One binding exists after create"), Bindings.Num(), 1);
	});

	It("CreateViewBinding ID matches what ListWidgetViewBindings reports", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_BindIdCheck_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid CreatedId = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("One binding"), Bindings.Num(), 1);
		if (Bindings.Num() > 0)
		{
			TestEqual(TEXT("Binding IDs match"), Bindings[0].BindingId, CreatedId);
		}
	});

	It("Multiple CreateViewBinding calls each produce a unique binding", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_BindUniq_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid IdA = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);
		FGuid IdB = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		TestNotEqual(TEXT("Binding IDs are unique"), IdA, IdB);

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("Two bindings exist"), Bindings.Num(), 2);
	});

	// ---- RemoveWidgetViewBinding ----

	It("RemoveWidgetViewBinding returns true and removes the binding", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_RemoveTest_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid BindingId = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::RemoveWidgetViewBinding(WidgetBlueprint, BindingId);
		});
		TestTrue(TEXT("Remove raised no error"), Handler->GetException().IsEmpty());

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("Binding list is empty after remove"), Bindings.Num(), 0);
	});

	It("RemoveWidgetViewBinding removes only the targeted binding", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_RemoveSelective_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid IdA = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);
		FGuid IdB = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		UMVVMToolset::RemoveWidgetViewBinding(WidgetBlueprint, IdA);

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("One binding remains"), Bindings.Num(), 1);
		if (Bindings.Num() > 0)
		{
			TestEqual(TEXT("Remaining binding is IdB"), Bindings[0].BindingId, IdB);
		}
	});

	// ---- SetWidgetViewBindingEnabled ----

	It("SetWidgetViewBindingEnabled returns true and disables the targeted binding", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_EnableDisable_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid BindingId = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewBindingEnabled(WidgetBlueprint, BindingId, /*bEnabled=*/false, /*bCompile=*/true);
		});
		TestTrue(TEXT("Set raised no error"), Handler->GetException().IsEmpty());

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("One binding exists"), Bindings.Num(), 1);
		if (Bindings.Num() > 0)
		{
			TestFalse(TEXT("Binding disabled"), Bindings[0].bEnabled);
			TestTrue(TEXT("Binding still compiles"), Bindings[0].bCompile);
		}
	});

	It("SetWidgetViewBindingEnabled toggles the compile flag", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_Compile_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid BindingId = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewBindingEnabled(WidgetBlueprint, BindingId, /*bEnabled=*/true, /*bCompile=*/false);
		});
		TestTrue(TEXT("Set raised no error"), Handler->GetException().IsEmpty());

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("One binding exists"), Bindings.Num(), 1);
		if (Bindings.Num() > 0)
		{
			TestTrue(TEXT("Binding still enabled"), Bindings[0].bEnabled);
			TestFalse(TEXT("Binding excluded from compilation"), Bindings[0].bCompile);
		}
	});

	It("SetWidgetViewBindingEnabled can re-enable a previously disabled binding", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_ReEnable_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid BindingId = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewBindingEnabled(WidgetBlueprint, BindingId, /*bEnabled=*/false, /*bCompile=*/false);
			UMVVMToolset::SetWidgetViewBindingEnabled(WidgetBlueprint, BindingId, /*bEnabled=*/true, /*bCompile=*/true);
		});
		TestTrue(TEXT("Re-enable raised no error"), Handler->GetException().IsEmpty());

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("One binding exists"), Bindings.Num(), 1);
		if (Bindings.Num() > 0)
		{
			TestTrue(TEXT("Binding enabled again"), Bindings[0].bEnabled);
			TestTrue(TEXT("Binding compiles again"), Bindings[0].bCompile);
		}
	});

	It("SetWidgetViewBindingEnabled only affects the targeted binding", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		FString VM2Name = FString::Printf(TEXT("VM_EnableSelective_%d"), TestCounter);
		UBlueprint* ViewModel2 = UMVVMToolset::CreateViewModel(VM2Name, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel2) || !IsValid(ViewModel2->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Could not create second ViewModel]"));
			return;
		}
		UMVVMToolset::AddViewModelProperty(ViewModel2, TEXT("Health"), TEXT("float"), TEXT(""));
		UMVVMToolset::AddViewModelToWidget(WidgetBlueprint, ViewModel2->SkeletonGeneratedClass);

		FGuid IdA = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);
		FGuid IdB = UMVVMToolset::CreateViewBinding(
			WidgetBlueprint,
			ViewModel->SkeletonGeneratedClass,  TEXT("Health"),
			ViewModel2->SkeletonGeneratedClass, TEXT("Health"),
			NAME_None);

		UMVVMToolset::SetWidgetViewBindingEnabled(WidgetBlueprint, IdA, /*bEnabled=*/false, /*bCompile=*/false);

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("Two bindings exist"), Bindings.Num(), 2);
		for (const FMVVMViewBindingDescription& Binding : Bindings)
		{
			if (Binding.BindingId == IdA)
			{
				TestFalse(TEXT("Target binding disabled"), Binding.bEnabled);
				TestFalse(TEXT("Target binding compile cleared"), Binding.bCompile);
			}
			else if (Binding.BindingId == IdB)
			{
				TestTrue(TEXT("Other binding still enabled"), Binding.bEnabled);
				TestTrue(TEXT("Other binding still compiles"), Binding.bCompile);
			}
		}
	});

	// ---- SetBindingMode ----

	It("SetBindingMode switches a binding to TwoWay", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		TestNotNull(TEXT("ViewModel valid"), ViewModel);
		if (!IsValid(WidgetBlueprint) || !IsValid(ViewModel) || !IsValid(ViewModel->SkeletonGeneratedClass))
		{
			AddInfo(TEXT("Skipped: [Invalid test fixtures]"));
			return;
		}

		UWidget* Img = WidgetBlueprint->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Img"));
		WidgetBlueprint->WidgetTree->RootWidget = Img;

		FGuid Id = UMVVMToolset::CreateViewBinding(WidgetBlueprint, ViewModel->SkeletonGeneratedClass, TEXT("Health"), Img, TEXT("RenderOpacity"), NAME_None);
		TestTrue(TEXT("binding created"), Id.IsValid());

		Handler->CaptureErrorsIn([&]()
		{
			TestTrue(TEXT("mode set"), UMVVMToolset::SetBindingMode(WidgetBlueprint, Id, EMVVMBindingMode::TwoWay));
		});
		TestTrue(TEXT("Set raised no error"), Handler->GetException().IsEmpty());

		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(WidgetBlueprint);
		TestEqual(TEXT("One binding exists"), Bindings.Num(), 1);
		if (Bindings.Num() > 0)
		{
			TestEqual(TEXT("Binding mode is TwoWay"), Bindings[0].BindingType, EMVVMBindingMode::TwoWay);
		}
	});

	// ---- ListBindableWidgetProperties ----

	It("ListBindableWidgetProperties lists a known property on a widget", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		UWidget* Img = WidgetBlueprint->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Img"));
		WidgetBlueprint->WidgetTree->RootWidget = Img;

		TArray<FString> Properties;
		Handler->CaptureErrorsIn([&]()
		{
			Properties = UMVVMToolset::ListBindableWidgetProperties(WidgetBlueprint, Img);
		});
		TestTrue(TEXT("List raised no error"), Handler->GetException().IsEmpty());
		TestTrue(TEXT("RenderOpacity is a bindable property"), Properties.Contains(TEXT("RenderOpacity")));
	});

	// ---- GetWidgetViewConfig / SetWidgetViewConfig ----

	It("GetWidgetViewConfig returns defaults on a fresh widget", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		FMVVMViewConfig Config;
		Handler->CaptureErrorsIn([&]()
		{
			Config = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
		});
		TestTrue(TEXT("Get raised no error"), Handler->GetException().IsEmpty());
		TestTrue(TEXT("bInitializeSourcesOnConstruct defaults to true"), Config.bInitializeSourcesOnConstruct);
		TestTrue(TEXT("bInitializeBindingsOnConstruct defaults to true"), Config.bInitializeBindingsOnConstruct);
		TestTrue(TEXT("bInitializeEventsOnConstruct defaults to true"), Config.bInitializeEventsOnConstruct);
		TestFalse(TEXT("bCreateViewWithoutBindings defaults to false"), Config.bCreateViewWithoutBindings);
	});

	It("SetWidgetViewConfig returns true on a valid widget", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		FMVVMViewConfig Config;
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewConfig(WidgetBlueprint, Config);
		});
		TestTrue(TEXT("Set raised no error"), Handler->GetException().IsEmpty());
	});

	It("SetWidgetViewConfig round-trips all fields through GetWidgetViewConfig", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		FMVVMViewConfig NewConfig;
		NewConfig.bInitializeSourcesOnConstruct = false;
		NewConfig.bInitializeBindingsOnConstruct = false;
		NewConfig.bInitializeEventsOnConstruct = false;
		NewConfig.bCreateViewWithoutBindings = true;

		FMVVMViewConfig ReadBack;
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewConfig(WidgetBlueprint, NewConfig);
			ReadBack = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
		});
		TestTrue(TEXT("Set/Get raised no error"), Handler->GetException().IsEmpty());
		TestEqual(TEXT("bInitializeSourcesOnConstruct round-trips"), ReadBack.bInitializeSourcesOnConstruct, NewConfig.bInitializeSourcesOnConstruct);
		TestEqual(TEXT("bInitializeBindingsOnConstruct round-trips"), ReadBack.bInitializeBindingsOnConstruct, NewConfig.bInitializeBindingsOnConstruct);
		TestEqual(TEXT("bInitializeEventsOnConstruct round-trips"), ReadBack.bInitializeEventsOnConstruct, NewConfig.bInitializeEventsOnConstruct);
		TestEqual(TEXT("bCreateViewWithoutBindings round-trips"), ReadBack.bCreateViewWithoutBindings, NewConfig.bCreateViewWithoutBindings);
	});

	It("SetWidgetViewConfig can flip a single field independently", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		FMVVMViewConfig Config;
		FMVVMViewConfig ReadBack;
		Handler->CaptureErrorsIn([&]()
		{
			Config = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
			Config.bCreateViewWithoutBindings = true;
			UMVVMToolset::SetWidgetViewConfig(WidgetBlueprint, Config);
			ReadBack = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
		});
		TestTrue(TEXT("Config round-trip raised no error"), Handler->GetException().IsEmpty());
		TestTrue(TEXT("bCreateViewWithoutBindings flipped to true"), ReadBack.bCreateViewWithoutBindings);
		TestTrue(TEXT("Other defaults preserved (Sources)"), ReadBack.bInitializeSourcesOnConstruct);
		TestTrue(TEXT("Other defaults preserved (Bindings)"), ReadBack.bInitializeBindingsOnConstruct);
		TestTrue(TEXT("Other defaults preserved (Events)"), ReadBack.bInitializeEventsOnConstruct);
	});

	It("SetWidgetViewConfig persists across successive GetWidgetViewConfig calls", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		FMVVMViewConfig First;
		First.bInitializeSourcesOnConstruct = false;
		First.bInitializeBindingsOnConstruct = false;
		First.bInitializeEventsOnConstruct = true;
		First.bCreateViewWithoutBindings = true;
		FMVVMViewConfig ReadA;
		FMVVMViewConfig ReadB;
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewConfig(WidgetBlueprint, First);
			ReadA = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
			ReadB = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
		});
		TestTrue(TEXT("Config persistence raised no error"), Handler->GetException().IsEmpty());
		TestEqual(TEXT("Sources stable across reads"), ReadA.bInitializeSourcesOnConstruct, ReadB.bInitializeSourcesOnConstruct);
		TestEqual(TEXT("Bindings stable across reads"), ReadA.bInitializeBindingsOnConstruct, ReadB.bInitializeBindingsOnConstruct);
		TestEqual(TEXT("Events stable across reads"), ReadA.bInitializeEventsOnConstruct, ReadB.bInitializeEventsOnConstruct);
		TestEqual(TEXT("CreateWithoutBindings stable across reads"), ReadA.bCreateViewWithoutBindings, ReadB.bCreateViewWithoutBindings);
	});

	It("SetWidgetViewConfig dirties the WidgetBlueprint package", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		if (UPackage* Package = WidgetBlueprint->GetPackage())
		{
			Package->SetDirtyFlag(false);

			FMVVMViewConfig NewConfig;
			NewConfig.bCreateViewWithoutBindings = true;
			UMVVMToolset::SetWidgetViewConfig(WidgetBlueprint, NewConfig);

			TestTrue(TEXT("Package dirty after Set"), Package->IsDirty());
		}
	});

	It("SetWidgetViewConfig clamps bInitializeBindingsOnConstruct when Sources is false (EditCondition)", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [Invalid Test Widget Blueprint]"));
			return;
		}

		FMVVMViewConfig Inconsistent;
		Inconsistent.bInitializeSourcesOnConstruct = false;
		Inconsistent.bInitializeBindingsOnConstruct = true;
		FMVVMViewConfig ReadBack;
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewConfig(WidgetBlueprint, Inconsistent);
			ReadBack = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
		});
		TestTrue(TEXT("Config clamp raised no error"), Handler->GetException().IsEmpty());
		TestFalse(TEXT("Sources stays false"), ReadBack.bInitializeSourcesOnConstruct);
		TestFalse(TEXT("Bindings clamped to false because Sources is false"), ReadBack.bInitializeBindingsOnConstruct);
	});

	It("SetWidgetViewConfig is undoable through the transaction system", [this]()
	{
		TestNotNull(TEXT("WidgetBlueprint valid"), WidgetBlueprint);
		if (!IsValid(GEditor) || !IsValid(WidgetBlueprint))
		{
			AddInfo(TEXT("Skipped: [No GEditor or invalid Widget Blueprint]"));
			return;
		}

		FMVVMViewConfig Initial = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);

		{
			FScopedTransaction Transaction(NSLOCTEXT("MVVMToolsetTest", "SetConfig", "Set MVVM View Config"));
			FMVVMViewConfig NewConfig = Initial;
			NewConfig.bCreateViewWithoutBindings = !Initial.bCreateViewWithoutBindings;
			UMVVMToolset::SetWidgetViewConfig(WidgetBlueprint, NewConfig);
		}

		FMVVMViewConfig AfterSet = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
		TestNotEqual(TEXT("Value changed after Set"), AfterSet.bCreateViewWithoutBindings, Initial.bCreateViewWithoutBindings);

		GEditor->UndoTransaction();

		FMVVMViewConfig AfterUndo = UMVVMToolset::GetWidgetViewConfig(WidgetBlueprint);
		TestEqual(TEXT("Undo restored bCreateViewWithoutBindings"), AfterUndo.bCreateViewWithoutBindings, Initial.bCreateViewWithoutBindings);
	});
}

// ============================================================================
// Error / Negative Path Tests
// ============================================================================

BEGIN_DEFINE_SPEC(FMVVMTest_Errors,
	"AIAssistant.Toolsets.MVVM.Errors", MVVMToolSetTest::Flags)
	int32 TestCounter = 0;
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> Handler;
END_DEFINE_SPEC(FMVVMTest_Errors)

void FMVVMTest_Errors::Define()
{
	BeforeEach([this]()
	{
		MVVMToolSetTest::RegisterTestMountPoint();
		Handler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
		// Tool failures raise a script error; the logged text is ignored here and asserted via GetException().
		AddExpectedError(TEXT("Failed to"), EAutomationExpectedErrorFlags::Contains, -1);
	});

	AfterEach([this]()
	{
		Handler.Reset();
		MVVMToolSetTest::UnregisterTestMountPoint();
	});

	// ---- CreateViewModel errors ----

	It("CreateViewModel with invalid package path returns null", [this]()
	{
		UBlueprint* BadVM = UMVVMToolset::CreateViewModel(TEXT("VM_Bad"), TEXT("not_a_valid/path!"), nullptr);
		TestNull(TEXT("Null on invalid path"), BadVM);
	});

	It("CreateViewModel with non-ViewModel parent class returns null", [this]()
	{
		UBlueprint* BadVM = UMVVMToolset::CreateViewModel(TEXT("VM_BadParent"), MVVMToolSetTest::TestMountPoint, UObject::StaticClass());
		TestNull(TEXT("Null on incompatible parent"), BadVM);
	});

	// ---- AddViewModelProperty errors ----

	It("AddViewModelProperty with null ViewModel returns false", [this]()
	{
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::AddViewModelProperty(nullptr, TEXT("Prop"), TEXT("float"), TEXT(""));
		});
		TestFalse(TEXT("Exception on null ViewModel"), Handler->GetException().IsEmpty());
	});

	It("AddViewModelProperty with invalid type string returns false", [this]()
	{
		FString ViewModelName = FString::Printf(TEXT("VM_InvalidType_%d"), TestCounter++);
		UBlueprint* ViewModel = UMVVMToolset::CreateViewModel(ViewModelName, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel))
		{
			AddInfo(TEXT("Skipped: [Invalid Test ViewModel Blueprint]"));
			return;
		}

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::AddViewModelProperty(ViewModel, TEXT("Prop"), TEXT("not_a_valid_type"), TEXT(""));
		});
		TestFalse(TEXT("Exception on invalid type string"), Handler->GetException().IsEmpty());
	});

	It("AddViewModelProperty with duplicate name returns false", [this]()
	{
		FString ViewModelName = FString::Printf(TEXT("VM_Duplicate_Property_%d"), TestCounter++);
		UBlueprint* ViewModel = UMVVMToolset::CreateViewModel(ViewModelName, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel))
		{
			AddInfo(TEXT("Skipped: [Invalid Test ViewModel Blueprint]"));
			return;
		}

		UMVVMToolset::AddViewModelProperty(ViewModel, TEXT("Health"), TEXT("float"), TEXT(""));
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::AddViewModelProperty(ViewModel, TEXT("Health"), TEXT("float"), TEXT(""));
		});
		TestFalse(TEXT("Duplicate property name rejected"), Handler->GetException().IsEmpty());
	});

	// ---- AddViewModelToWidget errors ----

	It("AddViewModelToWidget with null widget does not crash", [this]()
	{
		FString ViewModelName = FString::Printf(TEXT("VM_NullWidget_%d"), TestCounter++);
		UBlueprint* ViewModel = UMVVMToolset::CreateViewModel(ViewModelName, MVVMToolSetTest::TestMountPoint, nullptr);
		if (!IsValid(ViewModel))
		{
			AddInfo(TEXT("Skipped: [Invalid Test ViewModel Blueprint]"));
			return;
		}

		UMVVMToolset::AddViewModelToWidget(nullptr, ViewModel->SkeletonGeneratedClass);
		// No assert — just verifying no crash. ListWidgetViewModels(nullptr) handled separately.
		TestTrue(TEXT("No crash on null widget"), true);
	});

	It("AddViewModelToWidget with null class does not crash", [this]()
	{
		FString WidgetBlueprintName = FString::Printf(TEXT("WWidgetBlueprint_NullClass_%d"), TestCounter++);
		UWidgetBlueprint* LocalWidgetBlueprint = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(WidgetBlueprintName);
		TestNotNull(TEXT("WidgetBlueprint created"), LocalWidgetBlueprint);
		if (!IsValid(LocalWidgetBlueprint))
		{
			return;
		}

		UMVVMToolset::AddViewModelToWidget(LocalWidgetBlueprint, nullptr);
		TArray<UClass*> ViewModels = UMVVMToolset::ListWidgetViewModels(LocalWidgetBlueprint);
		TestEqual(TEXT("No ViewModel added with null class"), ViewModels.Num(), 0);
	});

	// ---- ListWidgetViewModels errors ----

	It("ListWidgetViewModels with null widget returns empty array", [this]()
	{
		TArray<UClass*> ViewModels = UMVVMToolset::ListWidgetViewModels(nullptr);
		TestEqual(TEXT("Empty on null widget"), ViewModels.Num(), 0);
	});

	// ---- ListWidgetViewBindings errors ----

	It("ListWidgetViewBindings with null widget returns empty array", [this]()
	{
		TArray<FMVVMViewBindingDescription> Bindings = UMVVMToolset::ListWidgetViewBindings(nullptr);
		TestEqual(TEXT("Empty on null widget"), Bindings.Num(), 0);
	});

	// ---- CreateViewBinding errors ----

	It("CreateViewBinding with null widget returns invalid GUID", [this]()
	{
		FGuid BindingId = UMVVMToolset::CreateViewBinding(nullptr, nullptr, TEXT("Health"), nullptr, TEXT("Health"), NAME_None);
		TestFalse(TEXT("Invalid GUID on null widget"), BindingId.IsValid());
	});

	It("CreateViewBinding with unresolvable property path returns invalid GUID", [this]()
	{
		FString WidgetBlueprintName = FString::Printf(TEXT("WWidgetBlueprint_BadPath_%d"), TestCounter++);
		UWidgetBlueprint* LocalWidgetBlueprint = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(WidgetBlueprintName);
		TestNotNull(TEXT("WidgetBlueprint created"), LocalWidgetBlueprint);
		if (!IsValid(LocalWidgetBlueprint))
		{
			return;
		}

		FGuid BindingId = UMVVMToolset::CreateViewBinding(
			LocalWidgetBlueprint,
			nullptr, TEXT("__NoSuchProperty"),
			nullptr, TEXT("__NoSuchProperty"),
			NAME_None);
		TestFalse(TEXT("Invalid GUID on unresolvable path"), BindingId.IsValid());
	});

	// ---- RemoveWidgetViewBinding errors ----

	It("RemoveWidgetViewBinding with bogus binding ID returns false", [this]()
	{
		FString WidgetBlueprintName = FString::Printf(TEXT("WWidgetBlueprint_RemoveErr_%d"), TestCounter++);
		UWidgetBlueprint* LocalWidgetBlueprint = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(WidgetBlueprintName);
		TestNotNull(TEXT("WidgetBlueprint created"), LocalWidgetBlueprint);
		if (!IsValid(LocalWidgetBlueprint))
		{
			return;
		}

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::RemoveWidgetViewBinding(LocalWidgetBlueprint, FGuid::NewGuid());
		});
		TestFalse(TEXT("Exception on bogus binding ID"), Handler->GetException().IsEmpty());
	});

	It("RemoveWidgetViewBinding with null widget returns false", [this]()
	{
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::RemoveWidgetViewBinding(nullptr, FGuid::NewGuid());
		});
		TestFalse(TEXT("Exception on null widget"), Handler->GetException().IsEmpty());
	});

	// ---- SetWidgetViewBindingEnabled errors ----

	It("SetWidgetViewBindingEnabled with bogus binding ID returns false", [this]()
	{
		FString WidgetBlueprintName = FString::Printf(TEXT("WWidgetBlueprint_SetEnabledErr_%d"), TestCounter++);
		UWidgetBlueprint* LocalWidgetBlueprint = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(WidgetBlueprintName);
		TestNotNull(TEXT("WidgetBlueprint created"), LocalWidgetBlueprint);
		if (!IsValid(LocalWidgetBlueprint))
		{
			return;
		}

		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewBindingEnabled(LocalWidgetBlueprint, FGuid::NewGuid(), /*bEnabled=*/false, /*bCompile=*/false);
		});
		TestFalse(TEXT("Exception on bogus binding ID"), Handler->GetException().IsEmpty());
	});

	It("SetWidgetViewBindingEnabled with null widget returns false", [this]()
	{
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewBindingEnabled(nullptr, FGuid::NewGuid(), /*bEnabled=*/false, /*bCompile=*/false);
		});
		TestFalse(TEXT("Exception on null widget"), Handler->GetException().IsEmpty());
	});

	// ---- SetBindingMode errors ----

	It("SetBindingMode with bogus binding ID returns false", [this]()
	{
		FString WidgetBlueprintName = FString::Printf(TEXT("WWidgetBlueprint_SetModeErr_%d"), TestCounter++);
		UWidgetBlueprint* LocalWidgetBlueprint = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(WidgetBlueprintName);
		TestNotNull(TEXT("WidgetBlueprint created"), LocalWidgetBlueprint);
		if (!IsValid(LocalWidgetBlueprint))
		{
			return;
		}

		bool bResult = true;
		Handler->CaptureErrorsIn([&]()
		{
			bResult = UMVVMToolset::SetBindingMode(LocalWidgetBlueprint, FGuid::NewGuid(), EMVVMBindingMode::TwoWay);
		});
		TestFalse(TEXT("Exception on bogus binding ID"), Handler->GetException().IsEmpty());
		TestFalse(TEXT("Returns false on bogus binding ID"), bResult);
	});

	It("SetBindingMode with null widget returns false", [this]()
	{
		bool bResult = true;
		Handler->CaptureErrorsIn([&]()
		{
			bResult = UMVVMToolset::SetBindingMode(nullptr, FGuid::NewGuid(), EMVVMBindingMode::TwoWay);
		});
		TestFalse(TEXT("Exception on null widget"), Handler->GetException().IsEmpty());
		TestFalse(TEXT("Returns false on null widget"), bResult);
	});

	// ---- ListBindableWidgetProperties errors ----

	It("ListBindableWidgetProperties with null widget blueprint returns empty array", [this]()
	{
		FString WidgetBlueprintName = FString::Printf(TEXT("WWidgetBlueprint_ListBindablePropsErr_%d"), TestCounter++);
		UWidgetBlueprint* LocalWidgetBlueprint = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(WidgetBlueprintName);
		TestNotNull(TEXT("WidgetBlueprint created"), LocalWidgetBlueprint);
		if (!IsValid(LocalWidgetBlueprint))
		{
			return;
		}

		UWidget* Img = LocalWidgetBlueprint->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Img"));

		TArray<FString> Properties;
		Handler->CaptureErrorsIn([&]()
		{
			Properties = UMVVMToolset::ListBindableWidgetProperties(nullptr, Img);
		});
		TestFalse(TEXT("Exception on null widget blueprint"), Handler->GetException().IsEmpty());
		TestEqual(TEXT("Empty on null widget blueprint"), Properties.Num(), 0);
	});

	It("ListBindableWidgetProperties with null widget returns empty array", [this]()
	{
		FString WidgetBlueprintName = FString::Printf(TEXT("WWidgetBlueprint_ListBindablePropsErr2_%d"), TestCounter++);
		UWidgetBlueprint* LocalWidgetBlueprint = MVVMToolSetTest::CreateTestWidgetBlueprintWithMVVM(WidgetBlueprintName);
		TestNotNull(TEXT("WidgetBlueprint created"), LocalWidgetBlueprint);
		if (!IsValid(LocalWidgetBlueprint))
		{
			return;
		}

		TArray<FString> Properties;
		Handler->CaptureErrorsIn([&]()
		{
			Properties = UMVVMToolset::ListBindableWidgetProperties(LocalWidgetBlueprint, nullptr);
		});
		TestFalse(TEXT("Exception on null widget"), Handler->GetException().IsEmpty());
		TestEqual(TEXT("Empty on null widget"), Properties.Num(), 0);
	});

	// ---- GetWidgetViewConfig / SetWidgetViewConfig errors ----

	It("GetWidgetViewConfig with null widget returns false and leaves out-param untouched", [this]()
	{
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::GetWidgetViewConfig(nullptr);
		});
		TestFalse(TEXT("Exception on null widget"), Handler->GetException().IsEmpty());
	});

	It("SetWidgetViewConfig with null widget returns false", [this]()
	{
		FMVVMViewConfig Config;
		Handler->CaptureErrorsIn([&]()
		{
			UMVVMToolset::SetWidgetViewConfig(nullptr, Config);
		});
		TestFalse(TEXT("Exception on null widget"), Handler->GetException().IsEmpty());
	});
}

// ============================================================================
// Registration Test
// ============================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMTest_Registration,
	"AIAssistant.Toolsets.MVVM.Registration.ToolsetRegistered",
	MVVMToolSetTest::Flags)

bool FMVVMTest_Registration::RunTest(const FString&)
{
	FString Schemas = UToolsetRegistry::GetAllToolsetJsonSchemas();
	TestTrue(TEXT("MVVMToolset in registry"), Schemas.Contains(TEXT("MVVMToolset")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
