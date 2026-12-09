// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ControlRigSequencerEditorLibrary.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ActorPickerMode.h"
#include "ConstraintsManager.h"
#include "EditMode/ConstraintVisualization/ConstraintVisualizationManager.h"
#include "EditMode/ControlRigEditMode.h"
#include "EditMode/Models/RigSelectionViewModel.h"
#include "Editor.h"
#include "Engine/StaticMeshActor.h"
#include "Editor/Constraints/Commands/ControlRigConstraintsCommands.h"
#include "Editor/Constraints/ConstraintsApp.h"
#include "Editor/Constraints/ViewModels/Creation/ConstraintCreationViewModel.h"
#include "Editor/Constraints/Data/ConstraintCreationMainOptionsObject.h"
#include "Editor/Constraints/Views/Creation/SConstraintCreationForm.h"
#include "Editor/Constraints/Views/Picking/PickConstraintTargetWorkflow.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UICommandList.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Tests/ControlRigEditorSequencerTestUtilities.h"
#include "Templates/UniquePtr.h"
#include "Transform/TransformConstraintUtil.h"
#include "Types/SlateAttributeMetaData.h"
#include "Widgets/Input/SButton.h"

namespace UE::ControlRigEditor::Tests::ConstraintsCommands
{
	/** The active Animation Mode with the fixture's rig in it, activating the mode when needed. */
	FControlRigEditMode* EnsureAnimationMode(const FControlRigSequenceFixture& InFixture)
	{
		if (!GLevelEditorModeTools().IsModeActive(FControlRigEditMode::ModeName))
		{
			GLevelEditorModeTools().ActivateMode(FControlRigEditMode::ModeName);
		}
		FControlRigEditMode* EditMode = static_cast<FControlRigEditMode*>(GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
		if (EditMode)
		{
			EditMode->AddControlRigObject(InFixture.ControlRig, ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer());
		}
		return EditMode;
	}

	/** The first descendant of InWidget (or InWidget itself) whose type is InType, or null. */
	TSharedPtr<SWidget> FindWidgetOfType(const TSharedRef<SWidget>& InWidget, FName InType)
	{
		if (InWidget->GetType() == InType)
		{
			return InWidget;
		}
		FChildren* Children = InWidget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindWidgetOfType(Children->GetChildAt(Index), InType))
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** Whether the Add Constraint button is enabled, re-evaluating its bound IsEnabled attribute first. */
	bool IsButtonEnabled(const TSharedRef<SWidget>& InButton)
	{
		FSlateAttributeMetaData::UpdateAllAttributes(*InButton, FSlateAttributeMetaData::EInvalidationPermission::DenyInvalidation);
		return InButton->IsEnabled();
	}

	const FActorPickerModeModule& GetActorPicker()
	{
		return FModuleManager::LoadModuleChecked<FActorPickerModeModule>("ActorPickerMode");
	}

	/** The number of constraints InChild is the child of. */
	int32 NumParentConstraints(UWorld* InWorld, const AActor* InChild)
	{
		TArray<TWeakObjectPtr<UTickableConstraint>> Constraints;
		UE::TransformConstraintUtil::GetParentConstraints(InWorld, InChild, Constraints);
		return Constraints.Num();
	}

	void RemoveParentConstraints(UWorld* InWorld, const AActor* InChild)
	{
		TArray<TWeakObjectPtr<UTickableConstraint>> Constraints;
		UE::TransformConstraintUtil::GetParentConstraints(InWorld, InChild, Constraints);
		FConstraintsManagerController& Controller = FConstraintsManagerController::Get(InWorld);
		for (const TWeakObjectPtr<UTickableConstraint>& Constraint : Constraints)
		{
			if (Constraint.IsValid())
			{
				Controller.RemoveConstraint(Constraint.Get());
			}
		}
	}

	/** Presses InChord on InCommandList the way Slate routes a key down. @return Whether a command handled it (it must be bound, enabled and executed). */
	bool PressChord(const FUICommandList& InCommandList, const FInputChord& InChord)
	{
		// The chord's raw flags, not NeedsControl()/NeedsCommand(): those swap Ctrl and Cmd on Mac, while the modifier state
		// reaching ProcessCommandBindings has already been mapped to the chord's flags by the platform application.
		const FModifierKeysState Modifiers(
			InChord.bShift, false,
			InChord.bCtrl, false,
			InChord.bAlt, false,
			InChord.bCmd, false,
			false);
		constexpr bool bRepeat = false;
		return InCommandList.ProcessCommandBindings(InChord.Key, Modifiers, bRepeat);
	}

	/**
	 * Triggers InCommand through its shortcut, or through the command list when it has no active shortcut (shortcuts are user
	 * configurable). @return Whether the command was handled.
	 */
	bool TriggerCommand(const FUICommandList& InCommandList, const TSharedRef<const FUICommandInfo>& InCommand, const FInputChord& InChord)
	{
		return InChord.IsValidChord() ? PressChord(InCommandList, InChord) : InCommandList.TryExecuteAction(InCommand);
	}

	/** A movable actor without sockets (so picking it opens no socket chooser), added to the fixture's open sequence. Check IsValid() before use. */
	struct FBoundSocketlessActor
	{
		FBoundSocketlessActor(const FControlRigSequenceFixture& InFixture, const FVector& InLocation)
			: World(InFixture.World)
		{
			const TSharedPtr<ISequencer> Sequencer = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer();
			if (!World || !Sequencer)
			{
				return;
			}
			Actor = World->SpawnActor<AStaticMeshActor>(InLocation, FRotator::ZeroRotator);
			if (!Actor.IsValid())
			{
				return;
			}
			Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
			bIsBound = Sequencer->AddActors({ Actor }, false).Num() == 1;
		}

		~FBoundSocketlessActor()
		{
			if (World && Actor.IsValid())
			{
				World->DestroyActor(Actor.Get());
			}
		}

		FBoundSocketlessActor(const FBoundSocketlessActor&) = delete;
		FBoundSocketlessActor& operator=(const FBoundSocketlessActor&) = delete;

		bool IsValid() const
		{
			return Actor.IsValid() && bIsBound;
		}

		UWorld* World = nullptr;
		TWeakObjectPtr<AActor> Actor;
		bool bIsBound = false;
	};

	FControlRig_Constrainable MakeConstrainable(AActor* InActor)
	{
		FControlRig_Constrainable Constrainable;
		Constrainable.SetActor(InActor);
		Constrainable.SetObject(InActor);
		return Constrainable;
	}
}

/**
 * The Create Constraint command (Ctrl+Alt+Shift+A, shown in the Add Constraint button's tooltip) must be
 * available whenever the button is, and do what clicking the button does: start a viewport child pick when only a parent
 * is set, and create the constraint when a parent and a child are set.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigEditorConstraintsCreateCommandMatchesButtonTest,
	"AI.ControlRigEditorSequencer.ConstraintsCreateCommandMatchesButton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FControlRigEditorConstraintsCreateCommandMatchesButtonTest::RunTest(const FString& Parameters)
{
	using namespace UE::ControlRigEditor;
	using namespace UE::ControlRigEditor::Tests;
	using namespace UE::ControlRigEditor::Tests::ConstraintsCommands;

	FControlRigSequenceFixture Fixture;
	if (!TestTrue(TEXT("Fixture is open with an FK Control Rig track"), Fixture.IsValid()))
	{
		return false;
	}
	FControlRigEditMode* EditMode = EnsureAnimationMode(Fixture);
	if (!TestNotNull(TEXT("Animation Mode is active"), EditMode))
	{
		return false;
	}
	FBoundSkeletalCube Parent(Fixture, FTransform(FVector(100.0, 50.0, 25.0)));
	FBoundSkeletalCube Child(Fixture, FTransform(FVector(-100.0, 0.0, 25.0)));
	if (!TestTrue(TEXT("The parent and child actors are bound"), Parent.IsValid() && Child.IsValid()))
	{
		return false;
	}

	const TSharedRef<FRigSelectionViewModel> SelectionViewModel = MakeShared<FRigSelectionViewModel>();
	FConstraintVisualizationManager VisualizationManager;
	const FConstraintsApp App(FConstraintsAppArgs(*EditMode, SelectionViewModel, VisualizationManager));
	const FConstraintsViewModels& ViewModels = App.GetViewModels();
	const TSharedRef<FUICommandList>& CommandList = App.GetCommandBinder().GetCommandList();
	const TSharedRef<FUICommandInfo> CreateCommand = FControlRigConstraintsCommands::Get().CreateConstraint.ToSharedRef();
	TestTrue(TEXT("The Create Constraint command has a default shortcut"), CreateCommand->GetDefaultChord(EMultipleKeyBindingIndex::Primary).IsValidChord());
	const TSharedRef<const FInputChord> CreateChord = CreateCommand->GetFirstValidChord();
	if (CreateChord->IsValidChord())
	{
		AddInfo(FString::Printf(TEXT("Create Constraint shortcut: %s"), *CreateChord->GetInputText().ToString()));
	}
	else
	{
		AddWarning(TEXT("The Create Constraint command has no active shortcut (removed or reassigned in Keyboard Shortcuts): triggering it through the command list instead."));
	}

	const TSharedRef<SConstraintCreationForm> Form = SNew(SConstraintCreationForm,
		ViewModels.CreationViewModel, ViewModels.AutoModeViewModel, ViewModels.ActorPickingViewModel, ViewModels.DetailsViewModel);
	const TSharedPtr<SWidget> AddButton = FindWidgetOfType(Form, "SPositiveActionButton");
	const TSharedPtr<SWidget> AddButtonClickTarget = AddButton ? FindWidgetOfType(AddButton.ToSharedRef(), "SButton") : nullptr;
	if (!TestTrue(TEXT("The form has an Add Constraint button"), AddButton.IsValid() && AddButtonClickTarget.IsValid()))
	{
		return false;
	}

	UWorld* World = Fixture.World;
	const FActorPickerModeModule& ActorPicker = GetActorPicker();
	ON_SCOPE_EXIT
	{
		ActorPicker.EndActorPickingMode();
		RemoveParentConstraints(World, Child.Actor.Get());
	};
	UControlRig_ConstraintCreationMainOptionsObject* Options = ViewModels.OptionsObject;

	// Nothing set: neither the button nor the command is available.
	Options->SetChildrenAndParent({}, FControlRig_Constrainable());
	TestFalse(TEXT("Empty form: the button is disabled"), IsButtonEnabled(AddButton.ToSharedRef()));
	TestFalse(TEXT("Empty form: the command is disabled"), CommandList->CanExecuteAction(CreateCommand));
	TestFalse(TEXT("Empty form: the shortcut is not handled"), TriggerCommand(*CommandList, CreateCommand, *CreateChord));
	TestFalse(TEXT("Empty form: the shortcut starts no pick"), ActorPicker.IsInActorPickingMode());

	// Parent only: the button starts a viewport child pick, and so must the command.
	Options->SetChildrenAndParent({}, MakeConstrainable(Parent.Actor.Get()));
	const bool bButtonEnabledParentOnly = IsButtonEnabled(AddButton.ToSharedRef());
	TestTrue(TEXT("Parent only: the button is enabled"), bButtonEnabledParentOnly);
	TestEqual(TEXT("Parent only: the command is enabled exactly when the button is"), CommandList->CanExecuteAction(CreateCommand), bButtonEnabledParentOnly);

	ActorPicker.EndActorPickingMode();
	StaticCastSharedPtr<SButton>(AddButtonClickTarget)->SimulateClick();
	TestTrue(TEXT("Parent only: clicking the button starts the viewport child pick"), ActorPicker.IsInActorPickingMode());
	ActorPicker.EndActorPickingMode();

	TestTrue(TEXT("Parent only: the shortcut is handled"), TriggerCommand(*CommandList, CreateCommand, *CreateChord));
	TestTrue(TEXT("Parent only: the command starts the viewport child pick"), ActorPicker.IsInActorPickingMode());
	TestEqual(TEXT("Parent only: the command creates no constraint"), NumParentConstraints(World, Child.Actor.Get()), 0);
	TestFalse(TEXT("Parent only: the shortcut is not handled while the child pick runs"), TriggerCommand(*CommandList, CreateCommand, *CreateChord));
	TestTrue(TEXT("Parent only: the child pick keeps running"), ActorPicker.IsInActorPickingMode());

	// Another picker taking over the child pick (e.g. the Parent eyedropper) must not let the shortcut take it back.
	ActorPicker.BeginActorPickingMode(FOnGetAllowedClasses(), FOnShouldFilterActor(), FOnActorSelected());
	TestFalse(TEXT("Parent only, child pick taken over: the command is disabled"), CommandList->CanExecuteAction(CreateCommand));
	ActorPicker.EndActorPickingMode();

	// Parent only, while another actor pick runs (e.g. the Parent eyedropper): starting the child pick would take it over.
	ActorPicker.BeginActorPickingMode(FOnGetAllowedClasses(), FOnShouldFilterActor(), FOnActorSelected());
	TestFalse(TEXT("Parent only, other pick running: the button is disabled"), IsButtonEnabled(AddButton.ToSharedRef()));
	TestFalse(TEXT("Parent only, other pick running: the command is disabled"), CommandList->CanExecuteAction(CreateCommand));
	TestFalse(TEXT("Parent only, other pick running: the shortcut is not handled"), TriggerCommand(*CommandList, CreateCommand, *CreateChord));
	ActorPicker.EndActorPickingMode();

	// Parent only: picking a child in the viewport completes what the shortcut started and creates the constraint.
	{
		FBoundSocketlessActor PickedChild(Fixture, FVector(0.0, -100.0, 25.0));
		if (TestTrue(TEXT("Parent only, child picked: the picked actor is bound"), PickedChild.IsValid()))
		{
			ON_SCOPE_EXIT
			{
				RemoveParentConstraints(World, PickedChild.Actor.Get());
			};
			FPickConstraintTargetWorkflow& ChildPick = ViewModels.CreationViewModel->GetChildPickerWorkflowForTesting();
			TestTrue(TEXT("Parent only, child picked: the shortcut is handled"), TriggerCommand(*CommandList, CreateCommand, *CreateChord));
			TestTrue(TEXT("Parent only, child picked: the shortcut starts the view model's child pick"), ChildPick.IsPicking());
			ChildPick.GetActorSelectedDelegateForTesting().ExecuteIfBound(PickedChild.Actor.Get());
			TestEqual(TEXT("Parent only, child picked: picking the child creates the constraint"), NumParentConstraints(World, PickedChild.Actor.Get()), 1);
			TestTrue(TEXT("Parent only, child picked: the picked child is not stored in the form"), Options->GetOptions().Child.Constrainables.IsEmpty());
			ActorPicker.EndActorPickingMode();
			TestFalse(TEXT("Parent only, child picked: the child pick ends with the picker mode"), ChildPick.IsPicking());
		}
	}

	// Parent and child: the button creates the constraint, and so must the command.
	Options->SetChildrenAndParent({ MakeConstrainable(Child.Actor.Get()) }, MakeConstrainable(Parent.Actor.Get()));
	const bool bButtonEnabledParentAndChild = IsButtonEnabled(AddButton.ToSharedRef());
	TestTrue(TEXT("Parent and child: the button is enabled"), bButtonEnabledParentAndChild);
	TestEqual(TEXT("Parent and child: the command is enabled exactly when the button is"), CommandList->CanExecuteAction(CreateCommand), bButtonEnabledParentAndChild);

	StaticCastSharedPtr<SButton>(AddButtonClickTarget)->SimulateClick();
	TestEqual(TEXT("Parent and child: clicking the button creates a constraint"), NumParentConstraints(World, Child.Actor.Get()), 1);
	TestFalse(TEXT("Parent and child: clicking the button does not start a pick"), ActorPicker.IsInActorPickingMode());
	RemoveParentConstraints(World, Child.Actor.Get());

	TestTrue(TEXT("Parent and child: the shortcut is handled"), TriggerCommand(*CommandList, CreateCommand, *CreateChord));
	TestEqual(TEXT("Parent and child: the command creates a constraint"), NumParentConstraints(World, Child.Actor.Get()), 1);
	TestFalse(TEXT("Parent and child: the command does not start a pick"), ActorPicker.IsInActorPickingMode());

	// A target pick taking over a running one (e.g. the Child eyedropper during the form's child pick) must leave only the
	// new pick running, and destroying the previous workflow must not cancel the new pick.
	{
		TUniquePtr<FPickConstraintTargetWorkflow> PreviousPick = MakeUnique<FPickConstraintTargetWorkflow>(FOnConstrainableChanged());
		FPickConstraintTargetWorkflow NewPick((FOnConstrainableChanged()));
		PreviousPick->BeginActorPicking();
		NewPick.BeginActorPicking();
		TestFalse(TEXT("Pick takeover: the previous workflow is no longer picking"), PreviousPick->IsPicking());
		TestTrue(TEXT("Pick takeover: the new workflow is picking"), NewPick.IsPicking());
		PreviousPick.Reset();
		TestTrue(TEXT("Pick takeover: destroying the previous workflow keeps the new pick running"), ActorPicker.IsInActorPickingMode());
		ActorPicker.EndActorPickingMode();
	}

	// Another tool (e.g. Attach Actor Interactive) taking the picker over swaps its callback without leaving the picker mode:
	// destroying the workflow afterwards must not cancel that tool's pick.
	{
		TUniquePtr<FPickConstraintTargetWorkflow> ConstraintPick = MakeUnique<FPickConstraintTargetWorkflow>(FOnConstrainableChanged());
		ConstraintPick->BeginActorPicking();
		TestTrue(TEXT("Foreign takeover: the workflow is picking"), ConstraintPick->IsPicking());
		ActorPicker.BeginActorPickingMode(FOnGetAllowedClasses(), FOnShouldFilterActor(), FOnActorSelected());
		TestFalse(TEXT("Foreign takeover: the workflow is no longer picking"), ConstraintPick->IsPicking());
		ConstraintPick.Reset();
		TestTrue(TEXT("Foreign takeover: destroying the workflow keeps the other tool's pick running"), ActorPicker.IsInActorPickingMode());
		ActorPicker.EndActorPickingMode();
	}

	// Same for another tool's element pick (e.g. Align Grid to Actor), which also takes the picker over without leaving the mode.
	{
		TUniquePtr<FPickConstraintTargetWorkflow> ConstraintPick = MakeUnique<FPickConstraintTargetWorkflow>(FOnConstrainableChanged());
		ConstraintPick->BeginActorPicking();
		ActorPicker.BeginElementPickingMode(FOnShouldFilterElement(), FOnElementSelected::CreateLambda([](const FTypedElementHandle&) {}));
		TestFalse(TEXT("Foreign element takeover: the workflow is no longer picking"), ConstraintPick->IsPicking());
		ConstraintPick.Reset();
		TestTrue(TEXT("Foreign element takeover: destroying the workflow keeps the other tool's pick running"), ActorPicker.IsInActorPickingMode());
		ActorPicker.EndActorPickingMode();
	}

	// Destroying a workflow that still owns the pick ends it, since nothing could complete it anymore.
	{
		TUniquePtr<FPickConstraintTargetWorkflow> ConstraintPick = MakeUnique<FPickConstraintTargetWorkflow>(FOnConstrainableChanged());
		ConstraintPick->BeginActorPicking();
		ConstraintPick.Reset();
		TestFalse(TEXT("Owned pick: destroying the workflow ends its pick"), ActorPicker.IsInActorPickingMode());
	}

	// The picker may still hold the callback after the workflow is gone (its Exit is deferred): calling it must do nothing.
	{
		int32 NumTargetsPicked = 0;
		TUniquePtr<FPickConstraintTargetWorkflow> ConstraintPick = MakeUnique<FPickConstraintTargetWorkflow>(
			FOnConstrainableChanged::CreateLambda([&NumTargetsPicked](const FConstrainable&)
			{
				++NumTargetsPicked;
			}));
		const FOnActorSelected PickerCallback = ConstraintPick->GetActorSelectedDelegateForTesting();
		PickerCallback.ExecuteIfBound(nullptr);
		TestEqual(TEXT("Stale callback: the callback reaches the live workflow"), NumTargetsPicked, 1);
		ConstraintPick.Reset();
		PickerCallback.ExecuteIfBound(nullptr);
		TestEqual(TEXT("Stale callback: the callback does nothing once the workflow is destroyed"), NumTargetsPicked, 1);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
