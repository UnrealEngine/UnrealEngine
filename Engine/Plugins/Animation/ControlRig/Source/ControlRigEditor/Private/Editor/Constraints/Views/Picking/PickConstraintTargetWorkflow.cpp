// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PickConstraintTargetWorkflow.h"

#include "ActorPickerMode.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "PickingUtils.h"
#include "Modules/ModuleManager.h"

namespace UE::ControlRigEditor
{
FPickConstraintTargetWorkflow::FPickConstraintTargetWorkflow(FOnConstrainableChanged InOnConstrainableChanged)
	: OnConstrainableChanged(MoveTemp(InOnConstrainableChanged))
	, ActorPickToken(MakeShared<FActorPickToken>())
{
	ActorPickToken->Workflow = this;
}

FPickConstraintTargetWorkflow::~FPickConstraintTargetWorkflow()
{
	if (ActorPickerModeChangedHandle.IsValid())
	{
		GLevelEditorModeTools().OnEditorModeIDChanged().Remove(ActorPickerModeChangedHandle);
		ActorPickerModeChangedHandle.Reset();
	}

	// Only end a pick this workflow still owns: once another tool has taken the picker over, ending it would cancel that tool's pick.
	ActorPickToken->Workflow = nullptr;
	if (OwnsActorPick())
	{
		if (const FActorPickerModeModule* ActorPickerMode = FModuleManager::GetModulePtr<FActorPickerModeModule>("ActorPickerMode"))
		{
			ActorPickerMode->EndActorPickingMode();
		}
	}
}
void FPickConstraintTargetWorkflow::BeginActorPicking()
{
	const FActorPickerModeModule& ActorPickerMode = FModuleManager::Get().GetModuleChecked<FActorPickerModeModule>("ActorPickerMode");

	// Starting a fresh pick clears any socket-picking left over from a previously dismissed chooser.
	ActorPickingSocketsFor.Reset();
	bIsActorPickerActive = true;

	// Listen for the actor-picker editor mode ending so we can drop the highlight (covers both picking and cancelling).
	if (!ActorPickerModeChangedHandle.IsValid())
	{
		ActorPickerModeChangedHandle = GLevelEditorModeTools().OnEditorModeIDChanged().AddRaw(this, &FPickConstraintTargetWorkflow::OnEditorModeChanged);
	}

	ActorPickerMode.BeginActorPickingMode(
		FOnGetAllowedClasses(),
		FOnShouldFilterActor(),
		MakeActorSelectedDelegate(ActorPickToken));
}

FOnActorSelected FPickConstraintTargetWorkflow::MakeActorSelectedDelegate(const TSharedRef<FActorPickToken>& InToken)
{
	return FOnActorSelected::CreateLambda([Token = InToken](AActor* InActor)
	{
		if (Token->Workflow)
		{
			Token->Workflow->SetAndPickSocketFromActor(InActor);
		}
	});
}

void FPickConstraintTargetWorkflow::OnEditorModeChanged(const FName& InModeID, bool bIsEntering)
{
	if (InModeID == FBuiltinEditorModes::EM_ActorPicker && !bIsEntering)
	{
		bIsActorPickerActive = false;

		GLevelEditorModeTools().OnEditorModeIDChanged().Remove(ActorPickerModeChangedHandle);
		ActorPickerModeChangedHandle.Reset();
	}
}

void FPickConstraintTargetWorkflow::SetAndPickSocketFromActor(AActor* InActor)
{
	// if the actor exposes sockets, let the user refine the target down to a component/socket; OnSocketPicked notifies on selection
	if (PickingUtils::OpenSocketChooserIfActorHasSockets(InActor, FOnConstrainableChanged::CreateRaw(this, &FPickConstraintTargetWorkflow::OnSocketPicked)))
	{
		// socket picking is now active for InActor (keeps IsPicking() true until a socket is chosen)
		ActorPickingSocketsFor = InActor;
		return;
	}

	// no sockets: the actor itself is the target
	FConstrainable NewTarget;
	if (InActor)
	{
		NewTarget.Actor = InActor;
		NewTarget.Object = InActor;
	}
	NotifyChanged(NewTarget);
}

void FPickConstraintTargetWorkflow::OnSocketPicked(const FConstrainable& InTarget)
{
	// socket picking is finished
	ActorPickingSocketsFor.Reset();
	NotifyChanged(InTarget);
}

void FPickConstraintTargetWorkflow::NotifyChanged(const FConstrainable& InTarget) const
{
	OnConstrainableChanged.ExecuteIfBound(InTarget);
}
}