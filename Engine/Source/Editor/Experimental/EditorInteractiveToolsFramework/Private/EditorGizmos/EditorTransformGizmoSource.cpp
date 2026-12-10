// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorGizmos/EditorTransformGizmoSource.h"
#include "ShowFlags/EditorShowFlags.h"

#include "EditorInteractionEditorContext.h"
#include "EditorInteractiveGizmoManager.h"
#include "EditorModeInteractionContext.h"
#include "EditorViewportClientBase.h"
#include "TransformGizmoEditorSettings.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "HAL/IConsoleManager.h"
#include "HAL/Platform.h"
#include "Misc/AssertionMacros.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorTransformGizmoSource)

EGizmoTransformMode FEditorTransformGizmoUtil::GetGizmoMode(UE::Widget::EWidgetMode InWidgetMode)
{
	switch (InWidgetMode)
	{
		case UE::Widget::EWidgetMode::WM_Translate: return EGizmoTransformMode::Translate;
		case UE::Widget::EWidgetMode::WM_Rotate: return EGizmoTransformMode::Rotate;
		case UE::Widget::EWidgetMode::WM_Scale: return EGizmoTransformMode::Scale;
		default: return EGizmoTransformMode::None;
	}
}

UE::Widget::EWidgetMode FEditorTransformGizmoUtil::GetWidgetMode(EGizmoTransformMode InGizmoMode)
{
	switch (InGizmoMode)
	{
		case EGizmoTransformMode::Translate: return UE::Widget::EWidgetMode::WM_Translate;
		case EGizmoTransformMode::Rotate: return UE::Widget::EWidgetMode::WM_Rotate;
		case EGizmoTransformMode::Scale: return UE::Widget::EWidgetMode::WM_Scale;
		default: return UE::Widget::EWidgetMode::WM_None;
	}
}

EGizmoTransformMode UEditorTransformGizmoSource::GetGizmoMode() const
{
	if (const FEditorViewportClientBase* ViewportClient = GetViewportClient())
	{
		const UE::Widget::EWidgetMode WidgetMode = ViewportClient->GetWidgetMode();
		return FEditorTransformGizmoUtil::GetGizmoMode(WidgetMode);
	}
	return EGizmoTransformMode::None;
}

EAxisList::Type UEditorTransformGizmoSource::GetGizmoAxisToDraw(EGizmoTransformMode InGizmoMode) const
{ 
	if (const FEditorViewportClientBase* ViewportClient = GetViewportClient())
	{
		const UE::Widget::EWidgetMode WidgetMode = ViewportClient->GetWidgetMode();
		return GetModeTools().GetWidgetAxisToDraw(WidgetMode);
	}
	return EAxisList::None;
}

EToolContextCoordinateSystem UEditorTransformGizmoSource::GetGizmoCoordSystemSpace() const
{
	const FEditorViewportClientBase* ViewportClient = GetViewportClient();
	const ECoordSystem Space = ViewportClient ? ViewportClient->GetWidgetCoordSystemSpace() : COORD_World;
	return Space == COORD_World ? EToolContextCoordinateSystem::World : EToolContextCoordinateSystem::Local;
}

float UEditorTransformGizmoSource::GetGizmoScale() const
{
	return GetModeTools().GetWidgetScale();
}

bool UEditorTransformGizmoSource::GetVisible(const EViewportContext InViewportContext) const
{
	if (const FEditorViewportClientBase* ViewportClient = GetViewportClient(InViewportContext)) 
	{
		if (!ViewportClient->GetShowWidget())
		{
			return false;
		}

		const bool bEngineShowFlagsModeWidget = ViewportClient->EngineShowFlags.As<FEditorShowFlags>().ModeWidgets;
		if (!bEngineShowFlagsModeWidget)
		{
			return false;
		}

		return CanInteract(InViewportContext);
	}
	return false;
}

bool UEditorTransformGizmoSource::CanInteract(const EViewportContext InViewportContext) const
{
	if (const FEditorViewportClientBase* ViewportClient = GetViewportClient(InViewportContext))
	{
		const IEditorModeInteractionContext& ModeTools = GetModeTools();
		if (ModeTools.GetShowWidget() && ModeTools.UsesTransformWidget())
		{
			const UE::Widget::EWidgetMode WidgetMode = ViewportClient->GetWidgetMode();
			bool bUseLegacyWidget = (WidgetMode == UE::Widget::WM_TranslateRotateZ || WidgetMode == UE::Widget::WM_2D);
			if (!bUseLegacyWidget)
			{
				bUseLegacyWidget = !UEditorInteractiveGizmoManager::AreEditorGizmosAllowed(&ModeTools);
			}
			return !bUseLegacyWidget;
		}
	}
	return false;
}

EGizmoTransformScaleType UEditorTransformGizmoSource::GetScaleType() const
{
	EGizmoTransformScaleType ResolvedScaleType = FGizmoElementScaleInteraction::GetDefaultScaleType();
	if (const UTransformGizmoEditorSettings* Settings = GetDefault<UTransformGizmoEditorSettings>())
	{
		ResolvedScaleType = Settings->GizmosParameters.ScaleType;
	}
	
	if (ResolvedScaleType != EGizmoTransformScaleType::Legacy)
	{
		return ResolvedScaleType;
	}

	IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
	if (EditorAccess->UsePercentageBasedScaling())
	{
		return EGizmoTransformScaleType::PercentageBased;
	}

	return EGizmoTransformScaleType::Default;
}

const FRotationContext& UEditorTransformGizmoSource::GetRotationContext() const
{
	static const FRotationContext DefaultContext;
	return WeakContext.IsValid() ? WeakContext->RotationContext : DefaultContext;
}

UEditorTransformGizmoSource* UEditorTransformGizmoSource::CreateNew(UObject* Outer, const UEditorTransformGizmoContextObject* InContext)
{
	UEditorTransformGizmoSource* NewSource = NewObject<UEditorTransformGizmoSource>(Outer);
	NewSource->WeakContext = InContext;
	return NewSource;
}

const IEditorModeInteractionContext& UEditorTransformGizmoSource::GetModeTools() const
{
	if (WeakContext.IsValid())
	{
		return *WeakContext->GetModeTools();
	}
	return *IEditorInteractionEditorAccess::GetChecked()->GetLevelEditorModeContext();
}

const FEditorViewportClientBase* UEditorTransformGizmoSource::GetViewportClient(const EViewportContext InViewportContext) const
{
	if (InViewportContext == EViewportContext::Hovered)
	{
		if (FEditorViewportClientBase* Hovered = GetModeTools().GetHoveredViewportClient())
		{
			return Hovered;
		}
	}
	return GetModeTools().GetFocusedViewportClient();
}
