// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "EditorGizmos/EditorTransformGizmoDataBinder.h"

#include "EditorInteractionEditorContext.h"
#include "EditorModeInteractionContext.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorGizmos/TransformGizmo.h"

FEditorTransformGizmoDataBinder::~FEditorTransformGizmoDataBinder()
{
	const TSet<TWeakObjectPtr<UTransformGizmo>> Gizmos(BoundGizmos);
	for (const TWeakObjectPtr<UTransformGizmo> Gizmo : Gizmos)
	{
		if (Gizmo.IsValid())
		{
			UnbindFromGizmo(Gizmo.Get(), Gizmo->ActiveTarget);
			Gizmo->OnSetActiveTarget.RemoveAll(this);
			Gizmo->OnAboutToClearActiveTarget.RemoveAll(this);
		}
	}
	BoundGizmos.Empty();

	if (WeakContext.IsValid())
	{
		WeakContext->OnGizmoCreatedDelegate().RemoveAll(this);
	}
	WeakContext.Reset();
}

void FEditorTransformGizmoDataBinder::BindToGizmoContextObject(UEditorTransformGizmoContextObject* InContextObject)
{
	if (!ensure(IsValid(InContextObject)))
	{
		return;
	}

	InContextObject->OnGizmoCreatedDelegate().AddSP(this, &FEditorTransformGizmoDataBinder::BindToUninitializedGizmo);
	
	WeakContext = InContextObject;
}

void FEditorTransformGizmoDataBinder::BindToUninitializedGizmo(UTransformGizmo* InGizmo)
{
	IEditorModeInteractionContext* ModeTools = WeakContext.IsValid() ? WeakContext->GetModeTools() : nullptr;
	if (ensure(ModeTools))
	{
		ModeTools->AddUniqueWidgetModeChangedHandler(InGizmo, [InGizmo](UE::Widget::EWidgetMode InWidgetMode)
		{
			InGizmo->HandleWidgetModeChanged(InWidgetMode);
		});
	}

	const bool bSetBound = InGizmo->OnSetActiveTarget.IsBoundToObject(this);
	const bool bClearBound = InGizmo->OnAboutToClearActiveTarget.IsBoundToObject(this);
	if ( ensure(!bSetBound && !bClearBound))
	{
		InGizmo->OnSetActiveTarget.AddSP(this, &FEditorTransformGizmoDataBinder::BindToInitializedGizmo);
		if (InGizmo->ActiveTarget)
		{
			BindToInitializedGizmo(InGizmo, InGizmo->ActiveTarget);
		}
		InGizmo->OnAboutToClearActiveTarget.AddSP(this, &FEditorTransformGizmoDataBinder::UnbindFromGizmo);
	}
}

void FEditorTransformGizmoDataBinder::BindToInitializedGizmo(UTransformGizmo* InGizmo, UTransformProxy* InProxy)
{
	const bool bHaveValidInput = InGizmo && InGizmo->ActiveTarget && InGizmo->ActiveTarget == InProxy;
	if (!ensure(bHaveValidInput && !BoundGizmos.Contains(InGizmo)))
	{
		return;
	}

	// bind InProxy OnBeginTransformEdit/OnTransformChanged/OnEndTransformEdit etc here if needed
	if (!InProxy->OnBeginTransformEdit.IsBoundToObject(this))
	{
		InProxy->OnBeginTransformEdit.AddSP(this, &FEditorTransformGizmoDataBinder::OnProxyBeginTransformEdit);
	}

	if (!InProxy->OnTransformChanged.IsBoundToObject(this))
	{
		InProxy->OnTransformChanged.AddSP(this, &FEditorTransformGizmoDataBinder::OnProxyTransformChanged);
	}
	
	if (!InProxy->OnEndTransformEdit.IsBoundToObject(this))
	{
		InProxy->OnEndTransformEdit.AddSP(this, &FEditorTransformGizmoDataBinder::OnProxyEndTransformEdit);
	}
	
	if (!InProxy->OnBeginPivotEdit.IsBoundToObject(this))
	{
		InProxy->OnBeginPivotEdit.AddSP(this, &FEditorTransformGizmoDataBinder::OnProxyBeginPivotEdit);
	}
	
	if (!InProxy->OnPivotChanged.IsBoundToObject(this))
	{
		InProxy->OnPivotChanged.AddSP(this, &FEditorTransformGizmoDataBinder::OnProxyPivotChanged);
	}
	
	if (!InProxy->OnEndPivotEdit.IsBoundToObject(this))
	{
		InProxy->OnEndPivotEdit.AddSP(this, &FEditorTransformGizmoDataBinder::OnProxyEndPivotEdit);
	}
	
	BoundGizmos.Add(InGizmo);
}

void FEditorTransformGizmoDataBinder::UnbindFromGizmo(UTransformGizmo* InGizmo, UTransformProxy* InProxy)
{
	if (!InGizmo)
	{
		return;
	}

	IEditorModeInteractionContext* ModeTools = WeakContext.IsValid() ? WeakContext->GetModeTools() : nullptr;
	if (ensure(ModeTools))
	{
		ModeTools->RemoveWidgetModeChangedHandlers(InGizmo);
	}

	// unbind InProxy OnBeginTransformEdit/OnTransformChanged/OnEndTransformEdit etc here if needed
	InProxy->OnBeginTransformEdit.RemoveAll(this);
	InProxy->OnEndTransformEdit.RemoveAll(this);
	
	InProxy->OnBeginPivotEdit.RemoveAll(this);
	InProxy->OnPivotChanged.RemoveAll(this);
	InProxy->OnEndPivotEdit.RemoveAll(this);
	
	BoundGizmos.Remove(InGizmo);
}

FEditorViewportClientBase* FEditorTransformGizmoDataBinder::GetViewportClient() const
{
	if (WeakContext.IsValid() && WeakContext->GetModeTools())
	{
		return WeakContext->GetModeTools()->GetFocusedViewportClient();
	}
	return IEditorInteractionEditorAccess::GetChecked()->GetLevelEditorModeContext()->GetFocusedViewportClient();
}

void FEditorTransformGizmoDataBinder::OnProxyBeginTransformEdit(UTransformProxy* InTransformProxy)
{
	bHasTransformChanged = false;
}

void FEditorTransformGizmoDataBinder::OnProxyTransformChanged(UTransformProxy* InTransformProxy, FTransform InTransform)
{
	// TODO track if we actually did drag something to fallback to the viewport if we didn't
	bHasTransformChanged = true;
}

void FEditorTransformGizmoDataBinder::OnProxyEndTransformEdit(UTransformProxy* InTransformProxy)
{
	bHasTransformChanged = false;
}

void FEditorTransformGizmoDataBinder::OnProxyBeginPivotEdit(UTransformProxy* InTransformProxy)
{
	if (UEditorTransformGizmoContextObject* Context = WeakContext.Get())
	{
		Context->bIsManipulatingPivot = true;
	}
}

void FEditorTransformGizmoDataBinder::OnProxyPivotChanged(UTransformProxy* InTransformProxy, FTransform InTransform)
{
	
}

void FEditorTransformGizmoDataBinder::OnProxyEndPivotEdit(UTransformProxy* InTransformProxy)
{
	if (UEditorTransformGizmoContextObject* Context = WeakContext.Get())
	{
		Context->bIsManipulatingPivot = false;
	}
}
