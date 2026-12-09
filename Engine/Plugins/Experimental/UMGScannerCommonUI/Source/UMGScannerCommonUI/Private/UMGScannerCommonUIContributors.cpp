// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGScannerCommonUIContributors.h"

#include "CommonActionWidget.h"
#include "CommonActivatableWidget.h"
#include "CommonButtonBase.h"
#include "CommonInputSubsystem.h"
#include "CommonRotator.h"
#include "CommonTabListWidgetBase.h"
#include "CommonUITypes.h"
#include "CommonUserWidget.h"
#include "Components/Widget.h"
#include "Engine/DataTable.h"
#include "Engine/LocalPlayer.h"
#include "Input/CommonBoundActionButtonInterface.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Input/UIActionBinding.h"
#include "InputAction.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UMGScannerExtensions.h"
#include "UObject/Class.h"

namespace UE::UMGScanner::CommonUI
{
const FName OnButtonBaseClickedName("OnButtonBaseClicked");
const FName OnButtonBaseLockClickedName("OnButtonBaseLockClicked");
const FName BPOnClickedName("BP_OnClicked");
const FName BPOnLockClickedName("BP_OnLockClicked");

namespace
{
	/** What every binding in one scan is checked against, read once from the scan's root. */
	struct FCommonUIScanState : FScanState
	{
		bool bIsRead = false;

		/** The local player's current input type. Unset when the root has no local player or input subsystem. */
		TOptional<ECommonInputType> CurrentInputType;

		/**
		 * The bindings the router processes now: persistent ones and those of the active root and active action domain roots.
		 * Unset when the root has no router.
		 */
		TOptional<TArray<FUIActionBindingHandle>> ActiveBindings;
	};

	FCommonUIScanState& GetScanState(FScanContext& Context)
	{
		FCommonUIScanState& State = Context.GetOrAdd<FCommonUIScanState>();
		if (!State.bIsRead)
		{
			State.bIsRead = true;
			const UWidget& Root = Context.GetRoot();
			if (const UCommonInputSubsystem* InputSubsystem = UCommonInputSubsystem::Get(Root.GetOwningLocalPlayer()))
			{
				State.CurrentInputType = InputSubsystem->GetCurrentInputType();
			}
			if (const UCommonUIActionRouterBase* Router = UCommonUIActionRouterBase::Get(Root))
			{
				State.ActiveBindings = Router->GatherActiveBindings();
			}
		}
		return State;
	}

	/** Whether the router would run the binding's keys now, given whether the widget that registered it is available. */
	bool AreKeysRouted(
		const FCommonUIScanState& State,
		const FUIActionBindingHandle& Handle,
		const FUIActionBinding& Binding,
		const bool bOwnerAvailable)
	{
		if (State.ActiveBindings && !State.ActiveBindings->Contains(Handle))
		{
			return false;
		}
		// FActionRouterBindingCollection::ProcessNormalInput skips the reachability check for a displayed persistent binding.
		return (Binding.bIsPersistent && Binding.bDisplayInActionBar) || bOwnerAvailable;
	}

	void AddKeyTrigger(
		TArray<FUMGScannerActionTrigger>& Triggers,
		const FCommonUIScanState& State,
		const FKey& Key,
		const TOptional<float> HoldTime,
		const bool bKeysAvailable)
	{
		if (!Key.IsValid())
		{
			return;
		}
		const FString KeyName = Key.ToString();
		const bool bExists = Triggers.ContainsByPredicate([&KeyName, &HoldTime](const FUMGScannerActionTrigger& Existing)
		{
			return Existing.Key == KeyName && Existing.HoldTime == HoldTime;
		});
		if (!bExists)
		{
			FUMGScannerActionTrigger& Trigger = Triggers.AddDefaulted_GetRef();
			Trigger.Key = KeyName;
			Trigger.HoldTime = HoldTime;
			Trigger.bAvailable = bKeysAvailable && (!State.CurrentInputType || ::CommonUI::IsKeyValidForInputType(Key, *State.CurrentInputType));
		}
	}

	/** The function a binding's handler is bound to, where the build can read it. */
	FName ReadBindingFunction(const FUIActionBinding& Binding)
	{
#if USE_DELEGATE_TRYGETBOUNDFUNCTIONNAME
		return Binding.OnExecuteAction.TryGetBoundFunctionName();
#else
		return NAME_None;
#endif
	}

	/** The binding's action: its name, display name, keys (available only if bKeysAvailable) and handler. */
	FWidgetAction MakeBindingAction(
		const FCommonUIScanState& State,
		const FUIActionBindingHandle& Handle,
		const FUIActionBinding& Binding,
		const bool bKeysAvailable)
	{
		FWidgetAction Action;
		Action.Name = Handle.GetActionName();
		const FText DisplayName = Handle.GetDisplayName();
		if (!DisplayName.IsEmpty())
		{
			Action.Label = DisplayName;
		}
		for (const FUIActionKeyMapping& Mapping : Binding.NormalMappings)
		{
			AddKeyTrigger(Action.Triggers, State, Mapping.Key, {}, bKeysAvailable);
		}
		for (const FUIActionKeyMapping& Mapping : Binding.HoldMappings)
		{
			AddKeyTrigger(Action.Triggers, State, Mapping.Key, Mapping.HoldTime, bKeysAvailable);
		}
		const UInputAction* InputAction = Binding.InputAction.Get();
		const ULocalPlayer* LocalPlayer = InputAction ? Handle.GetBoundLocalPlayer() : nullptr;
		if (LocalPlayer)
		{
			TArray<FKey> Keys;
			::CommonUI::GetEnhancedInputActionKeys(LocalPlayer, InputAction, Keys);
			for (const FKey& Key : Keys)
			{
				AddKeyTrigger(Action.Triggers, State, Key, {}, bKeysAvailable);
			}
		}
		Action.HandlerObject = Binding.OnExecuteAction.GetUObject();
		Action.HandlerFunction = ReadBindingFunction(Binding);
		return Action;
	}

	/** True if a common button's own triggering input action is the one Binding registers. */
	bool IsTriggeringBinding(const UCommonButtonBase& Button, const FUIActionBinding& Binding)
	{
		const UInputAction* InputAction = Button.GetEnhancedInputAction();
		if (InputAction && Binding.InputAction.Get() == InputAction)
		{
			return true;
		}
		FDataTableRowHandle Row;
		return Button.GetInputAction(Row) && !Row.IsNull() && Row == Binding.LegacyActionTableRow;
	}

	/** The id of the tab that Button selects, or none if it isn't a tab button. */
	FName FindTabId(const UCommonButtonBase& Button)
	{
		for (const UWidget* Current = GetParentWidget(Button); Current; Current = GetParentWidget(*Current))
		{
			if (const UCommonTabListWidgetBase* TabList = Cast<UCommonTabListWidgetBase>(Current))
			{
				for (int32 Index = 0; Index < TabList->GetTabCount(); ++Index)
				{
					const FName TabId = TabList->GetTabIdAtIndex(Index);
					if (TabList->GetTabButtonBaseByID(TabId) == &Button)
					{
						return TabId;
					}
				}
				return NAME_None;
			}
		}
		return NAME_None;
	}

	void ReadButtonStates(const UWidget& Widget, FScanContext&, TArray<FUMGScannerWidgetState>& OutStates)
	{
		const UCommonButtonBase& Button = static_cast<const UCommonButtonBase&>(Widget);
		const bool bInteractionEnabled = Button.IsInteractionEnabled();
		OutStates.Add({ GET_FUNCTION_NAME_CHECKED(UCommonButtonBase, IsInteractionEnabled), bInteractionEnabled, !bInteractionEnabled });
		const bool bLocked = Button.GetLocked();
		// A locked rotator still shifts: ShiftTextLeft/Right only check IsInteractionEnabled.
		OutStates.Add({ GET_FUNCTION_NAME_CHECKED(UCommonButtonBase, GetLocked), bLocked, bLocked && !Widget.IsA<UCommonRotator>() });
	}

	void ScanButton(FWidgetScan& Scan)
	{
		const UCommonButtonBase& Button = static_cast<const UCommonButtonBase&>(Scan.GetWidget());
		// The button's own Slate widget only wraps its inner button, so it can't say whether navigation reaches it.
		Scan.SetSupportsKeyboardFocus(Button.GetIsFocusable());

		const FName TabId = FindTabId(Button);
		if (!TabId.IsNone())
		{
			FWidgetAction SelectTab;
			SelectTab.Name = GET_FUNCTION_NAME_CHECKED(UCommonTabListWidgetBase, SelectTabByID);
			SelectTab.Argument = MakeArgument(*UCommonTabListWidgetBase::StaticClass(), SelectTab.Name, TabId);
			Scan.AddAction(MoveTemp(SelectTab));
			return;
		}

		// A bound action button's click runs the binding it displays.
		// When that binding's owner is outside the list, the click is listed as the binding,
		// with its keys routed by that owner's state.
		const ICommonBoundActionButtonInterface* BoundButton = Cast<ICommonBoundActionButtonInterface>(&Button);
		const FUIActionBindingHandle Displayed = BoundButton ? BoundButton->GetRepresentedAction() : FUIActionBindingHandle();
		if (const TSharedPtr<FUIActionBinding> Binding = Displayed.IsValid() ? FUIActionBinding::FindBinding(Displayed) : nullptr)
		{
			FCommonUIScanState& State = GetScanState(Scan.GetContext());
			const UWidget* BoundWidget = Binding->BoundWidget.Get();
			const bool bOwnerAvailable = BoundWidget && Scan.GetContext().ReadAvailability(*BoundWidget).bAvailable;
			FWidgetAction Click = MakeBindingAction(State, Displayed, *Binding, AreKeysRouted(State, Displayed, *Binding, bOwnerAvailable));
			Click.SameAs = Binding.Get();
			Scan.AddAction(MoveTemp(Click));
			return;
		}

		// UCommonButtonBase::NativeOnClicked runs BP_OnClicked and broadcasts the click,
		// or BP_OnLockClicked and the lock-click delegate on a locked button.
		const bool bLocked = Button.GetLocked();
		FWidgetAction Click;
		Click.Name = GET_FUNCTION_NAME_CHECKED(UCommonButtonBase, OnClicked);
		Click.FiredDelegate = bLocked ? OnButtonBaseLockClickedName : OnButtonBaseClickedName;
		Click.bHasNativeListeners = bLocked ? Button.OnLockClicked().IsBound() : Button.OnClicked().IsBound();
		// Without a listener, the click's work is in the button Blueprint's override.
		// With one, the override is usually the button class's shared feedback
		// (many buttons of one UIKit class), and the listener is the specific handler. A native declaration is no override.
		const UFunction* Event = Button.GetClass()->FindFunctionByName(bLocked ? BPOnLockClickedName : BPOnClickedName);
		if (Event && !Event->GetOwnerClass()->HasAnyClassFlags(CLASS_Native))
		{
			Click.HandlerObject = &Button;
			Click.HandlerFunction = Event->GetFName();
		}
		// The click runs the button's own triggering binding, which CommonUI registers on the button.
		for (const FUIActionBindingHandle& Handle : Button.GetActionBindings())
		{
			const TSharedPtr<FUIActionBinding> Binding = Handle.IsValid() ? FUIActionBinding::FindBinding(Handle) : nullptr;
			if (Binding.IsValid() && IsTriggeringBinding(Button, *Binding))
			{
				Click.SameAs = Binding.Get();
				break;
			}
		}
		Scan.AddAction(MoveTemp(Click));
	}

	void ScanRotator(FWidgetScan& Scan)
	{
		const UCommonRotator& Rotator = static_cast<const UCommonRotator&>(Scan.GetWidget());
		Scan.SetSupportsKeyboardFocus(Rotator.GetIsFocusable());
		for (const FName Shift :
			{ GET_FUNCTION_NAME_CHECKED(UCommonRotator, ShiftTextLeft), GET_FUNCTION_NAME_CHECKED(UCommonRotator, ShiftTextRight) })
		{
			FWidgetAction Action;
			Action.Name = Shift;
			Action.FiredDelegate = GET_MEMBER_NAME_CHECKED(UCommonRotator, OnRotatedWithDirection);
			// The shift also broadcasts the native OnRotatedEvent.
			Action.bHasNativeListeners = Rotator.OnRotatedEvent.IsBound();
			Scan.AddAction(MoveTemp(Action));
		}
		// SetSelectedItem broadcasts no delegate.
		FWidgetAction Select;
		Select.Name = GET_FUNCTION_NAME_CHECKED(UCommonRotator, SetSelectedItem);
		Select.Argument = MakeArgument(*UCommonRotator::StaticClass(), Select.Name, Rotator.GetSelectedIndex());
		Scan.AddAction(MoveTemp(Select));
	}

	/** The bindings a common user widget registered, as keyed actions, and the widgets that display a binding, as its triggers. */
	void ScanBindings(FWidgetScan& Scan)
	{
		const UWidget& Widget = Scan.GetWidget();
		if (const UCommonUserWidget* CommonWidget = Cast<UCommonUserWidget>(&Widget))
		{
			for (const FUIActionBindingHandle& Handle : CommonWidget->GetActionBindings())
			{
				const TSharedPtr<FUIActionBinding> Binding = Handle.IsValid() ? FUIActionBinding::FindBinding(Handle) : nullptr;
				if (!Binding.IsValid())
				{
					continue;
				}
				FCommonUIScanState& State = GetScanState(Scan.GetContext());
				const bool bRouted = AreKeysRouted(State, Handle, *Binding, Scan.GetAvailability().bAvailable);
				FWidgetAction Action = MakeBindingAction(State, Handle, *Binding, bRouted);
				Action.bAvailable = bRouted;
				Action.Key = Binding.Get();
				Action.Alias = Binding->InputAction.Get();
				Scan.AddAction(MoveTemp(Action));
			}
		}

		if (const ICommonBoundActionButtonInterface* BoundButton = Cast<ICommonBoundActionButtonInterface>(&Widget))
		{
			const FUIActionBindingHandle Displayed = BoundButton->GetRepresentedAction();
			if (const TSharedPtr<FUIActionBinding> Binding = Displayed.IsValid() ? FUIActionBinding::FindBinding(Displayed) : nullptr)
			{
				Scan.AddTriggerFor(Binding.Get(), false);
			}
		}
		if (const UCommonActionWidget* ActionWidget = Cast<UCommonActionWidget>(&Widget))
		{
			if (const UInputAction* InputAction = ActionWidget->GetEnhancedInputAction())
			{
				// An action icon inside the widget that owns the binding is part of that widget, not another trigger.
				Scan.AddTriggerFor(InputAction, true);
			}
		}
	}

	/**
	 * Whether the router processes the bindings of the nearest activatable widget at or above Widget.
	 * Nothing when there is no router or no activatable widget.
	 */
	void ReadActiveRootState(const UWidget& Widget, FScanContext&, TArray<FUMGScannerWidgetState>& OutStates)
	{
		for (const UWidget* Current = &Widget; Current; Current = GetParentWidget(*Current))
		{
			if (const UCommonActivatableWidget* Activatable = Cast<UCommonActivatableWidget>(Current))
			{
				if (const UCommonUIActionRouterBase* Router = UCommonUIActionRouterBase::Get(Widget))
				{
					OutStates.Add({ GET_FUNCTION_NAME_CHECKED(UCommonUIActionRouterBase, IsWidgetInActiveRoot),
						Router->IsWidgetInActiveRoot(Activatable), false });
				}
				return;
			}
		}
	}

	/** The bindings a common user widget registered. Their handler is a native delegate, so only its owner object is read. */
	void ReadBindingConnections(const UWidget& Widget, FScanContext&, TArray<FUMGScannerConnection>& OutConnections)
	{
		const UCommonUserWidget* CommonWidget = Cast<UCommonUserWidget>(&Widget);
		if (!CommonWidget)
		{
			return;
		}
		for (const FUIActionBindingHandle& Handle : CommonWidget->GetActionBindings())
		{
			if (!Handle.IsValid())
			{
				continue;
			}
			FUMGScannerConnection& Connection = OutConnections.AddDefaulted_GetRef();
			Connection.Kind = EUMGScannerConnectionKind::Delegate;
			Connection.Name = Handle.GetActionName();
			const TSharedPtr<FUIActionBinding> Binding = FUIActionBinding::FindBinding(Handle);
			if (const UObject* Owner = Binding.IsValid() ? Binding->OnExecuteAction.GetUObject() : nullptr)
			{
				Connection.Handler = MakeHandlerInfo(*Owner, ReadBindingFunction(*Binding));
			}
		}
	}
}

void RegisterContributors(TArray<FScannerExtensionHandle>& OutHandles)
{
	{
		FWidgetContributor Button;
		Button.Scan = &ScanButton;
		Button.ReadStates = &ReadButtonStates;
		Button.bLabelledByTexts = true;
		Button.bExcludedFromParentLabel = true;
		OutHandles.Add(RegisterWidgetContributor(*UCommonButtonBase::StaticClass(), MoveTemp(Button)));
	}
	{
		FWidgetContributor Rotator;
		Rotator.Scan = &ScanRotator;
		Rotator.ReadStates = &ReadButtonStates;
		// The rotator's text is its value, so only its accessible text labels it.
		Rotator.ReadText = [](const UWidget&) { return FText::GetEmpty(); };
		Rotator.bExcludedFromParentLabel = true;
		OutHandles.Add(RegisterWidgetContributor(*UCommonRotator::StaticClass(), MoveTemp(Rotator)));
	}
	{
		// The tab buttons are labelled on their own.
		FWidgetContributor TabList;
		TabList.bExcludedFromParentLabel = true;
		OutHandles.Add(RegisterWidgetContributor(*UCommonTabListWidgetBase::StaticClass(), MoveTemp(TabList)));
	}
	// The UButton a common button wraps itself in; the common button's own click covers it.
	OutHandles.Add(RegisterWidgetContributor(*UCommonButtonInternalBase::StaticClass(), FWidgetContributor()));

	FScanExtension Bindings;
	Bindings.Scan = &ScanBindings;
	Bindings.ReadStates = &ReadActiveRootState;
	Bindings.ReadConnections = &ReadBindingConnections;
	OutHandles.Add(RegisterScanExtension(MoveTemp(Bindings)));
}
}
