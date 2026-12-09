// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Blueprint/UserWidget.h"
#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMEditorSubsystem.h"
#include "Tests/MVVMBindingHelperTest.h"
#include "Tests/MVVMFieldValueChangedTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintFactory.h"

#if WITH_AUTOMATION_WORKER

namespace UE::MVVM::Tests::EditorSubsystemUndo
{
	/** Creates a transient, transactional Widget Blueprint with an MVVM view. The caller clears it with ReleaseWidgetBlueprint. */
	UWidgetBlueprint* MakeWidgetBlueprint(FAutomationTestBase& Test, UMVVMEditorSubsystem* Subsystem, const TCHAR* Name)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/MVVMEditorSubsystemUndoTest_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
		Factory->ParentClass = UUserWidget::StaticClass();
		UWidgetBlueprint* WidgetBlueprint = Cast<UWidgetBlueprint>(Factory->FactoryCreateNew(UWidgetBlueprint::StaticClass(), Package, Name, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
		if (!Test.TestNotNull(TEXT("Widget blueprint"), WidgetBlueprint) || !Test.TestNotNull(TEXT("MVVM view"), Subsystem->RequestView(WidgetBlueprint)))
		{
			return nullptr;
		}
		return WidgetBlueprint;
	}

	void ReleaseWidgetBlueprint(UWidgetBlueprint* WidgetBlueprint)
	{
		// The undo buffer still references the blueprint, so it is left to the garbage collector.
		WidgetBlueprint->GetPackage()->SetDirtyFlag(false);
		WidgetBlueprint->ClearFlags(RF_Public | RF_Standalone);
	}

	/** Undo entries that are not already undone (GetQueueLength also counts redo entries). */
	int32 NumUndoable()
	{
		return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount();
	}

	/** The undo buffer can only be swapped while no transaction is open: GUndo would point at the test buffer and the open transaction would stop recording. */
	bool CanSwapUndoBuffer(FAutomationTestBase& Test)
	{
		if (GIsTransacting || (GEditor->Trans && GEditor->Trans->IsActive()))
		{
			Test.AddError(TEXT("An editor transaction is open, so the test cannot run on its own undo buffer."));
			return false;
		}
		return true;
	}

	/** Runs the test on its own undo buffer, so the user's undo and redo history is left untouched. */
	struct FScopedUndoBuffer
	{
		FScopedUndoBuffer()
			: OriginalBuffer(GEditor->Trans.Get())
			, TestBuffer(MakeBuffer())
			, BufferGuard(GEditor->Trans, TestBuffer.Get())
		{
		}

		static UTransBuffer* MakeBuffer()
		{
			UTransBuffer* Buffer = NewObject<UTransBuffer>(GetTransientPackage());
			Buffer->Initialize(1024 * 1024);
			return Buffer;
		}

		// Keeps the original undo buffer referenced while the guard swaps it out.
		TStrongObjectPtr<UTransactor> OriginalBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
		TGuardValue<TObjectPtr<UTransactor>> BufferGuard;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMEditorSubsystemViewModelUndoTest, "System.Plugins.MVVM.EditorSubsystem.ViewModelUndo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMVVMEditorSubsystemViewModelUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Tests::EditorSubsystemUndo;

	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	if (Subsystem == nullptr)
	{
		AddError(TEXT("MVVM editor subsystem is not available."));
		return false;
	}
	if (!CanSwapUndoBuffer(*this))
	{
		return false;
	}
	const FScopedUndoBuffer UndoBuffer;

	// Structural edits compile the blueprint, which reports the binding as having no source path.
	AddExpectedErrorPlain(TEXT("A source path is required, but not set."), EAutomationExpectedErrorFlags::Contains, 0);

	UWidgetBlueprint* WidgetBlueprint = MakeWidgetBlueprint(*this, Subsystem, TEXT("WBP_ViewModelUndo"));
	if (WidgetBlueprint == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { ReleaseWidgetBlueprint(WidgetBlueprint); };

	UClass* ClassA = UMVVMFieldValueChangedTest::StaticClass();
	UClass* ClassB = UMVVMViewModelBindingHelperTest::StaticClass();

	const FGuid ViewModelId = Subsystem->AddViewModel(WidgetBlueprint, ClassA);
	if (!TestTrue(TEXT("Viewmodel added"), ViewModelId.IsValid()))
	{
		return false;
	}
	// Undo restores the view's arrays, so the context is looked up again after each edit.
	auto FindContext = [Subsystem, WidgetBlueprint, ViewModelId]() { return Subsystem->GetView(WidgetBlueprint)->FindViewModel(ViewModelId); };
	auto NumBindings = [Subsystem, WidgetBlueprint]() { return Subsystem->GetView(WidgetBlueprint)->GetNumBindings(); };
	const FName ViewModelName = FindContext()->GetViewModelName();

	Subsystem->AddBinding(WidgetBlueprint);
	TestEqual(TEXT("One binding"), NumBindings(), 1);

	// Reparent is its own undo entry, and undoing it leaves the previous edit (Add Binding) alone.
	{
		const int32 Before = NumUndoable();
		FText Error;
		TestTrue(TEXT("Reparent succeeded"), Subsystem->ReparentViewModel(WidgetBlueprint, ViewModelName, ClassB, Error));
		TestEqual(TEXT("Reparent adds one undo entry"), NumUndoable(), Before + 1);
		TestEqual(TEXT("Reparent undo title"), GEditor->Trans->GetUndoContext().Title.ToString(), NSLOCTEXT("MVVMEditorSubsystem", "ReparentViewmodel", "Reparent Viewmodel").ToString());
		TestTrue(TEXT("Class is B"), FindContext() && FindContext()->GetViewModelClass() == ClassB);

		TestTrue(TEXT("Undo reparent"), GEditor->UndoTransaction());
		TestTrue(TEXT("Class is back to A"), FindContext() && FindContext()->GetViewModelClass() == ClassA);
		TestEqual(TEXT("Undoing reparent keeps the binding"), NumBindings(), 1);
	}

	// A reparent that is refused records nothing.
	{
		const int32 Before = NumUndoable();
		FText Error;
		TestFalse(TEXT("Reparent to a non-viewmodel class is refused"), Subsystem->ReparentViewModel(WidgetBlueprint, ViewModelName, UObject::StaticClass(), Error));
		TestFalse(TEXT("Refused reparent reports an error"), Error.IsEmpty());
		TestEqual(TEXT("Refused reparent adds no undo entry"), NumUndoable(), Before);
	}

	// Remove is its own undo entry, and undo brings the viewmodel back without touching the binding.
	{
		const int32 Before = NumUndoable();
		Subsystem->RemoveViewModel(WidgetBlueprint, ViewModelName);
		TestNull(TEXT("Viewmodel removed"), FindContext());
		TestEqual(TEXT("Remove adds one undo entry"), NumUndoable(), Before + 1);
		TestEqual(TEXT("Remove undo title"), GEditor->Trans->GetUndoContext().Title.ToString(), NSLOCTEXT("MVVMEditorSubsystem", "RemoveViewModel", "Remove viewmodel").ToString());

		TestTrue(TEXT("Undo remove"), GEditor->UndoTransaction());
		TestTrue(TEXT("Viewmodel restored as A"), FindContext() && FindContext()->GetViewModelClass() == ClassA);
		TestEqual(TEXT("Undoing remove keeps the binding"), NumBindings(), 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMEditorSubsystemRemoveBindingTest, "System.Plugins.MVVM.EditorSubsystem.RemoveBinding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMVVMEditorSubsystemRemoveBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::MVVM::Tests::EditorSubsystemUndo;

	UMVVMEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
	if (Subsystem == nullptr)
	{
		AddError(TEXT("MVVM editor subsystem is not available."));
		return false;
	}
	if (!CanSwapUndoBuffer(*this))
	{
		return false;
	}
	const FScopedUndoBuffer UndoBuffer;

	UWidgetBlueprint* WidgetBlueprint = MakeWidgetBlueprint(*this, Subsystem, TEXT("WBP_RemoveBinding"));
	if (WidgetBlueprint == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { ReleaseWidgetBlueprint(WidgetBlueprint); };

	const FGuid BindingId = Subsystem->AddBinding(WidgetBlueprint).BindingId;
	// Undo restores the view's binding array, so the binding is looked up again after each edit.
	auto GetBinding = [Subsystem, WidgetBlueprint, BindingId]() { return Subsystem->GetView(WidgetBlueprint)->GetBinding(BindingId); };
	if (!TestNotNull(TEXT("Added binding"), GetBinding()))
	{
		return false;
	}

	// Python and Blueprint hand the subsystem a copy of the binding, never the element stored in the view.
	const FMVVMBlueprintViewBinding BindingCopy = *GetBinding();

	// A binding that is not in the view is refused without an undo entry.
	const int32 Before = NumUndoable();
	FMVVMBlueprintViewBinding UnknownBinding = BindingCopy;
	UnknownBinding.BindingId = FGuid::NewGuid();
	Subsystem->RemoveBinding(WidgetBlueprint, UnknownBinding);
	TestNotNull(TEXT("Unknown binding leaves the binding in place"), GetBinding());
	TestEqual(TEXT("Unknown binding adds no undo entry"), NumUndoable(), Before);

	// Removing through a copy removes the binding in one undo entry.
	Subsystem->RemoveBinding(WidgetBlueprint, BindingCopy);
	TestNull(TEXT("Binding removed through a copy"), GetBinding());
	TestEqual(TEXT("One undo entry"), NumUndoable(), Before + 1);

	TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
	TestNotNull(TEXT("Binding restored by undo"), GetBinding());
	TestTrue(TEXT("Redo"), GEditor->RedoTransaction());
	TestNull(TEXT("Binding removed again by redo"), GetBinding());

	return true;
}

#endif // WITH_AUTOMATION_WORKER
