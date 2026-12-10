// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewportInteractions/ViewportSnapToggleInteraction.h"

#include "Editor/IEditorWorldProvider.h"
#include "EditorInteractionEditorContext.h"
#include "EditorViewportClientBase.h"
#include "Framework/Commands/UICommandInfo.h"
#include "HAL/IConsoleManager.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

namespace UE::ViewportSnapToggle
{
	TAutoConsoleVariable<bool> CVarTemporarySnapDisableAvailable(
		TEXT("Editor.Gizmo.TemporarySnapDisableAvailable"),
		false,
		TEXT("When enabled, temporary snapping held keys can also temporarily disable snapping when it is currently enabled.")
	);
} // namespace UE::ViewportSnapToggle

UViewportSnapToggleInteraction::UViewportSnapToggleInteraction()
{
	const FName UniqueName = MakeUniqueObjectName(GetTransientPackageAsObject(), UViewportSnapToggleInteraction::StaticClass(), *FString::Printf(TEXT("%s_Behavior"), *GetClass()->GetName()));
	UViewportQuickToggleInputBehavior* QuickToggleBehavior = NewObject<UViewportQuickToggleInputBehavior>(GetTransientPackageAsObject(), UniqueName);

	QuickToggleBehavior->bRequireAllKeys = false;
	QuickToggleBehavior->Initialize(this, GetKeys());
	QuickToggleBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::VIEWPORT_INTERACTIONS_DEFAULT_PRIORITY);

	QuickToggleBehavior->ModifierCheckFunc = [](const FInputDeviceState& InputDeviceState) -> bool
	{
		return !InputDeviceState.bCtrlKeyDown && !InputDeviceState.bShiftKeyDown && !InputDeviceState.bAltKeyDown && !InputDeviceState.bCmdKeyDown;
	};

	QuickToggleBehaviorWeak = QuickToggleBehavior;

	RegisterInputBehavior(QuickToggleBehavior);
}

void UViewportSnapToggleInteraction::Shutdown()
{
	if (bTRSKeyHeld)
	{
		SetTRSSnapping(bCachedTRSSnapping);
		bTRSKeyHeld = false;
	}

	if (bSurfaceKeyHeld)
	{
		SetSurfaceSnapping(bCachedSurfaceSnapping);
		bSurfaceKeyHeld = false;
	}

	Super::Shutdown();
}

void UViewportSnapToggleInteraction::OnQuickToggle(const FKey& InKey)
{
	using namespace UE::Editor::ViewportInteractions;

	IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get();
	if (!EditorAccess)
	{
		return;
	}

	const TSharedPtr<FUICommandInfo> CurrentTRSSnapToggle = EditorAccess->GetViewportCurrentTRSSnapToggleCommand();
	const TSharedPtr<FUICommandInfo> SurfaceSnapping = EditorAccess->GetViewportSurfaceSnappingCommand();

	if (CurrentTRSSnapToggle && CommandMatchesKey(CurrentTRSSnapToggle, InKey))
	{
		// bTRSKeyHeld is false: this means we are quick toggling ON --> OFF
		// while temporary disable is not available
		if (!bTRSKeyHeld)
		{
			SetTRSSnapping(false);
		}

		bTRSKeyHeld = false;
	}
	else if (SurfaceSnapping && CommandMatchesKey(SurfaceSnapping, InKey))
	{
		// bSurfaceKeyHeld is false: this means we are quick toggling ON --> OFF
		// while temporary disable is not available
		if (!bSurfaceKeyHeld)
		{
			SetSurfaceSnapping(false);
		}
		bSurfaceKeyHeld = false;
	}
}

void UViewportSnapToggleInteraction::OnKeyPressed(const FKey& InKeyID)
{
	// CVarTemporarySnapDisableAvailable: 0 (default)
	// - OFF-->ON : we can set snapping ON as soon as key is pressed. This works both for Quick Toggle and Temp Snapping
	// - ON -->OFF: we cannot know if this is going to be a quick toggle or a Temp Snapping. Skip setting snapping, and do that on Quick Toggle if needed.

	// CVarTemporarySnapDisableAvailable: 1
	// - We can always set snapping right away. Snapping will not be set on Quick Toggle.

	using namespace UE::Editor::ViewportInteractions;

	IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get();
	if (!EditorAccess)
	{
		return;
	}

	const TSharedPtr<FUICommandInfo> CurrentTRSSnapToggle = EditorAccess->GetViewportCurrentTRSSnapToggleCommand();
	const TSharedPtr<FUICommandInfo> SurfaceSnapping = EditorAccess->GetViewportSurfaceSnappingCommand();

	if (!bTRSKeyHeld && CurrentTRSSnapToggle && CommandMatchesKey(CurrentTRSSnapToggle, InKeyID))
	{
		CacheTRSSnapping();

		// When temporary disable is not available, do not set snapping on key pressed
		// ON --> OFF should only work for Quick Toggle. Leave bTRSKeyHeld set to false.
		if (bCachedTRSSnapping && !CanTemporaryDisableSnapping())
		{
			return;
		}

		SetTRSSnapping(!bCachedTRSSnapping);
		bTRSKeyHeld = true;
	}
	else if (!bSurfaceKeyHeld && SurfaceSnapping && CommandMatchesKey(SurfaceSnapping, InKeyID))
	{
		CacheSurfaceSnapping();

		if (bCachedSurfaceSnapping && !CanTemporaryDisableSnapping())
		{
			return;
		}

		SetSurfaceSnapping(!bCachedSurfaceSnapping);
		bSurfaceKeyHeld = true;
	}
}

void UViewportSnapToggleInteraction::OnKeyReleased(const FKey& InKeyID)
{
	using namespace UE::Editor::ViewportInteractions;

	IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get();
	if (!EditorAccess)
	{
		return;
	}

	const TSharedPtr<FUICommandInfo> CurrentTRSSnapToggle = EditorAccess->GetViewportCurrentTRSSnapToggleCommand();
	const TSharedPtr<FUICommandInfo> SurfaceSnapping = EditorAccess->GetViewportSurfaceSnappingCommand();

	// We check key(s) hold state, since OnQuickToggle could have already set the flag to false.
	// In that case, do nothing.

	if (bTRSKeyHeld && CurrentTRSSnapToggle && CommandMatchesKey(CurrentTRSSnapToggle, InKeyID))
	{
		SetTRSSnapping(bCachedTRSSnapping);
		bTRSKeyHeld = false;
	}
	else if (bSurfaceKeyHeld && SurfaceSnapping && CommandMatchesKey(SurfaceSnapping, InKeyID))
	{
		SetSurfaceSnapping(bCachedSurfaceSnapping);
		bSurfaceKeyHeld = false;
	}
}

void UViewportSnapToggleInteraction::OnForceEndCapture()
{
	if (bTRSKeyHeld)
	{
		SetTRSSnapping(bCachedTRSSnapping);
		bTRSKeyHeld = false;
	}

	if (bSurfaceKeyHeld)
	{
		SetSurfaceSnapping(bCachedSurfaceSnapping);
		bSurfaceKeyHeld = false;
	}
}

void UViewportSnapToggleInteraction::OnCommandChordChanged()
{
	if (UViewportQuickToggleInputBehavior* QuickToggleBehavior = QuickToggleBehaviorWeak.Get())
	{
		QuickToggleBehavior->Initialize(this, GetKeys());
	}
}

TArray<TSharedPtr<FUICommandInfo>> UViewportSnapToggleInteraction::GetCommands() const
{
	if (IEditorInteractionEditorAccess* const EditorAccess = IEditorInteractionEditorAccess::Get())
	{
		const TSharedPtr<FUICommandInfo> CurrentTRSSnapToggle = EditorAccess->GetViewportCurrentTRSSnapToggleCommand();
		const TSharedPtr<FUICommandInfo> SurfaceSnapping = EditorAccess->GetViewportSurfaceSnappingCommand();
		if (CurrentTRSSnapToggle && SurfaceSnapping)
		{
			return { CurrentTRSSnapToggle, SurfaceSnapping };
		}
	}

	return {};
}

TArray<FKey> UViewportSnapToggleInteraction::GetKeys() const
{
	TArray<FKey> Keys;

	for (int32 ChordIndex = 0; ChordIndex < static_cast<uint8>(EMultipleKeyBindingIndex::NumChords); ++ChordIndex)
	{
		const EMultipleKeyBindingIndex BindingIndex = static_cast<EMultipleKeyBindingIndex>(ChordIndex);

		for (const TSharedPtr<FUICommandInfo>& Command : GetCommands())
		{
			Keys.Add(Command->GetActiveChord(BindingIndex)->Key);
		}
	}

	return Keys;
}

void UViewportSnapToggleInteraction::SetTRSSnapping(bool bEnable) const
{
	using namespace UE::Widget;

	if (IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::Get())
	{
		UWorld* WorldPtr = GetEditorWorldProvider()->GetEditorWorld();

		switch (GetWidgetMode())
		{
		case WM_Translate:
		case WM_2D:
			if (EditorAccess->IsGridEnabled() != bEnable)
			{
				EditorAccess->ExecEditorCommand(WorldPtr, *FString::Printf(TEXT("MODE GRID=%d"), bEnable));
			}
			break;

		case WM_Rotate:
			if (EditorAccess->IsRotGridEnabled() != bEnable)
			{
				EditorAccess->ExecEditorCommand(WorldPtr, *FString::Printf(TEXT("MODE ROTGRID=%d"), bEnable));
			}
			break;

		case WM_Scale:
			if (EditorAccess->IsSnapScaleEnabled() != bEnable)
			{
				EditorAccess->ExecEditorCommand(WorldPtr, *FString::Printf(TEXT("MODE SCALEGRID=%d"), bEnable));
			}
			break;

		default:;
		}
	}
}

void UViewportSnapToggleInteraction::SetSurfaceSnapping(bool bEnable)
{
	IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
	if (EditorAccess->IsSnapToSurfaceEnabled() != bEnable)
	{
		EditorAccess->SetSnapToSurfaceEnabled(bEnable);
	}
}

bool UViewportSnapToggleInteraction::CanTemporaryDisableSnapping()
{
	return UE::ViewportSnapToggle::CVarTemporarySnapDisableAvailable.GetValueOnAnyThread();
}

UE::Widget::EWidgetMode UViewportSnapToggleInteraction::GetWidgetMode() const
{
	if (const FEditorViewportClientBase* Client = GetEditorViewportClient())
	{
		return Client->GetWidgetMode();
	}
	return UE::Widget::WM_None;
}

void UViewportSnapToggleInteraction::CacheTRSSnapping()
{
	IEditorInteractionEditorAccess* EditorAccess = IEditorInteractionEditorAccess::GetChecked();
	switch (GetWidgetMode())
	{
	case UE::Widget::EWidgetMode::WM_Rotate:
		bCachedTRSSnapping = EditorAccess->IsRotGridEnabled();
		break;
	case UE::Widget::EWidgetMode::WM_Scale:
		bCachedTRSSnapping = EditorAccess->IsSnapScaleEnabled();
		break;
	default:
		bCachedTRSSnapping = EditorAccess->IsGridEnabled();
		break;
	}
}

void UViewportSnapToggleInteraction::CacheSurfaceSnapping()
{
	bCachedSurfaceSnapping = IEditorInteractionEditorAccess::GetChecked()->IsSnapToSurfaceEnabled();
}

