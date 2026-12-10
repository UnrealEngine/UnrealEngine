// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorGizmos/EditorGizmoStateTarget.h"
#include "EditorGizmos/TransformGizmo.h"
#include "EditorInteractionEditorContext.h"
#include "EditorModeInteractionContext.h"
#include "GizmoEdModeInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorGizmoStateTarget)

void UEditorGizmoStateTarget::BeginUpdate()
{
	const TSharedPtr<IEditorModeInteractionContext> ModeTools = WeakModeTools.IsValid() ? WeakModeTools.Pin() : nullptr;
	if (ensure(ModeTools.IsValid()))
	{
		if (TransactionManager)
		{
			TransactionManager->BeginUndoTransaction(TransactionDescription);
		}

		FGizmoState State;
		State.TransformMode = GetTransformMode();
		(void)ModeTools->BeginTransform(State);
	}
}

void UEditorGizmoStateTarget::EndUpdate()
{
	// For compatibility with users of FSnappingUtils - previously executed in MouseDeltaTracker for legacy gizmos
	// (Get, not GetChecked: a transform can be ended by tool shutdown during editor exit, after the
	// provider is unregistered in UEditorEngine::PreExit)
	if (IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::Get())
	{
		constexpr bool bClearImmediately = true;
		EditorAccess->ClearSnappingHelpers(bClearImmediately);
	}

	const TSharedPtr<IEditorModeInteractionContext> ModeTools = WeakModeTools.IsValid() ? WeakModeTools.Pin() : nullptr;
	if (ensure(ModeTools))
	{
		FGizmoState State;
		State.TransformMode = GetTransformMode();
		(void)ModeTools->EndTransform(State);

		if (TransactionManager)
		{
			TransactionManager->EndUndoTransaction();
		}
	}
}

void UEditorGizmoStateTarget::CancelUpdate()
{
	// For compatibility with users of FSnappingUtils - previously executed in MouseDeltaTracker for legacy gizmos
	// (Get, not GetChecked: a transform can be canceled by tool shutdown during editor exit, after the
	// provider is unregistered in UEditorEngine::PreExit)
	if (IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::Get())
	{
		constexpr bool bClearImmediately = true;
		EditorAccess->ClearSnappingHelpers(bClearImmediately);
	}

	const TSharedPtr<IEditorModeInteractionContext> ModeTools = WeakModeTools.IsValid() ? WeakModeTools.Pin() : nullptr;
	if (ensure(ModeTools))
	{
		FGizmoState State;
		State.TransformMode = GetTransformMode();
		(void)ModeTools->EndTransform(State);

		if (TransactionManager)
		{
			TransactionManager->CancelUndoTransaction();
		}
		
		(void)ModeTools->OnTransformCanceled(State);
	}
}

UEditorGizmoStateTarget* UEditorGizmoStateTarget::Construct(
	IEditorModeInteractionContext* InModeManager,
	const FText& InDescription,
	IToolContextTransactionProvider* TransactionManagerIn,
	UObject* Outer)
{
	UEditorGizmoStateTarget* NewTarget = NewObject<UEditorGizmoStateTarget>(Outer);
	NewTarget->WeakModeTools = InModeManager->GetWeakContext();
	NewTarget->TransactionDescription = InDescription;

	// have to explicitly configure this because we only have IToolContextTransactionProvider pointer
	NewTarget->TransactionManager.SetInterface(TransactionManagerIn);
	NewTarget->TransactionManager.SetObject(CastChecked<UObject>(TransactionManagerIn));
		
	return NewTarget;
}

void UEditorGizmoStateTarget::SetTransformGizmo(UTransformGizmo* InGizmo)
{
	TransformGizmo = InGizmo;
}

EGizmoTransformMode UEditorGizmoStateTarget::GetTransformMode() const
{
	EGizmoTransformMode TransformMode = EGizmoTransformMode::None;
	if (TransformGizmo.IsValid() && TransformGizmo->TransformGizmoSource)
	{
		TransformMode = TransformGizmo->TransformGizmoSource->GetGizmoMode();
	}

	return TransformMode;
}
