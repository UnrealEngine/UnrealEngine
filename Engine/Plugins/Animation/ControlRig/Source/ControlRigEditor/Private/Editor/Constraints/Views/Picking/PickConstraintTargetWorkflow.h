// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Editor/Constraints/Data/Constrainable.h"
#include "IActorPickerMode.h"
#include "Templates/SharedPointer.h"

class AActor;

/** Delegate fired whenever the picked target (actor / object / socket) changes. */
DECLARE_DELEGATE_OneParam(FOnConstrainableChanged, const FConstrainable& /*InConstrainable*/)

namespace UE::ControlRigEditor
{
/**
 * FPickConstraintTargetWorkflow drives the "pick a constrainable target" interaction: entering viewport actor-picking
 * mode, setting the target from an actor, refining it down to a component/socket via a chooser popup, and reporting the
 * result through OnConstrainableChanged.
 *
 * It is widget-free, so the workflow can be started without any UI (e.g. directly from a viewport pick or a drop). The
 * workflow is stateless about where the value is stored: it reads the current target through OnGetConstrainable and
 * reports changes through OnConstrainableChanged.
 */
class FPickConstraintTargetWorkflow
{
public:
	
	FPickConstraintTargetWorkflow(FOnConstrainableChanged InOnConstrainableChanged);
	~FPickConstraintTargetWorkflow();

	/** Enters viewport actor-picking mode; the picked actor becomes the target. */
	void BeginActorPicking();
	
	/** True while a pick is in progress - either the viewport actor picker or the socket chooser (drives the eyedropper highlight). */
	bool IsPicking() const { return OwnsActorPick() || ActorPickingSocketsFor.IsSet(); }

#if WITH_DEV_AUTOMATION_TESTS
	/** The callback BeginActorPicking hands to the actor picker, which tests run in place of a viewport click (the picker mode is private to its module). */
	FOnActorSelected GetActorSelectedDelegateForTesting() const { return MakeActorSelectedDelegate(ActorPickToken); }
#endif

private:

	/** Captured by the picker's callback; a stale callback does nothing once Workflow is cleared. */
	struct FActorPickToken
	{
		FPickConstraintTargetWorkflow* Workflow = nullptr;
	};

	/** Fired whenever the target changes. */
	FOnConstrainableChanged OnConstrainableChanged;

	/** True while the viewport actor-picker mode is active. */
	bool bIsActorPickerActive = false;
	/**
	 * Strongly referenced by the callback this workflow hands to the actor picker, so a use count above 1 means the picker
	 * still holds that callback. Another tool's BeginActorPickingMode or BeginElementPickingMode releases the callback
	 * (dropping the reference) without any mode change broadcast. When the pick ends, the reference is only dropped by the
	 * picker mode's Exit, which the mode manager defers to its next tick.
	 */
	const TSharedRef<FActorPickToken> ActorPickToken;
	/** Set, for the duration of socket picking, to the actor whose sockets are being chosen. Unset otherwise. */
	TOptional<AActor*> ActorPickingSocketsFor;
	/** Subscription to editor-mode changes, held only while picking. */
	FDelegateHandle ActorPickerModeChangedHandle;

	/**
	 * True while the actor picker still holds this workflow's callback, i.e. a viewport click would come back here. The use
	 * count catches another tool taking the picker over; bIsActorPickerActive catches the pick having ended before the
	 * deferred Exit releases the callback.
	 */
	bool OwnsActorPick() const { return bIsActorPickerActive && ActorPickToken.GetSharedReferenceCount() > 1; }

	/** The picker callback: forwards to the token's workflow, and does nothing once that workflow is destroyed. */
	static FOnActorSelected MakeActorSelectedDelegate(const TSharedRef<FActorPickToken>& InToken);

	/** Clears the picking highlight once the viewport actor-picker mode ends (picked or cancelled). InModeID is an FEditorModeID. */
	void OnEditorModeChanged(const FName& InModeID, bool bIsEntering);

	/** Sets the target to the given actor, then notifies. Opens a component/socket chooser if the actor has sockets. */
	void SetAndPickSocketFromActor(AActor* InActor);

	/** Reports the socket-refined target and ends socket picking. Bound as the socket chooser's result handler. */
	void OnSocketPicked(const FConstrainable& InTarget);

	/** Broadcasts InTarget through OnConstrainableChanged. */
	void NotifyChanged(const FConstrainable& InTarget) const;
};
}