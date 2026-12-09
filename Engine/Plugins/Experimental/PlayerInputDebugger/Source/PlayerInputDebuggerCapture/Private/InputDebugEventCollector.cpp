// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputDebugEventCollector.h"

#include "Blueprint/UserWidget.h"
#include "Components/InputComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GenericPlatform/InputDeviceRegistry.h"
#include "Input/CursorReply.h"
#include "Input/Events.h"
#include "Input/NavigationReply.h"
#include "InputAction.h"
#include "InputTriggers.h"
#include "Layout/WidgetPath.h"
#include "PlayerInputDebuggerMessages.h"
#include "Slate/SObjectWidget.h"
#include "Types/ISlateMetaData.h"
#include "Types/SlateEnums.h"
#include "UObject/Stack.h"
#include "Widgets/SWindow.h"

namespace UE::PlayerInputDebugger::Private
{
	// Trigger event values travel as a mirrored enum so the Messages/UI modules
	// avoid an EnhancedInput dependency; keep the mirror honest.
	static_assert(static_cast<uint8>(EInputDebugTriggerEvent::None) == static_cast<uint8>(ETriggerEvent::None)
		&& static_cast<uint8>(EInputDebugTriggerEvent::Triggered) == static_cast<uint8>(ETriggerEvent::Triggered)
		&& static_cast<uint8>(EInputDebugTriggerEvent::Started) == static_cast<uint8>(ETriggerEvent::Started)
		&& static_cast<uint8>(EInputDebugTriggerEvent::Ongoing) == static_cast<uint8>(ETriggerEvent::Ongoing)
		&& static_cast<uint8>(EInputDebugTriggerEvent::Canceled) == static_cast<uint8>(ETriggerEvent::Canceled)
		&& static_cast<uint8>(EInputDebugTriggerEvent::Completed) == static_cast<uint8>(ETriggerEvent::Completed),
		"EInputDebugTriggerEvent must mirror ETriggerEvent");

	// Class path of an object's class. In the editor a tool can resolve this back
	// to the generating Blueprint asset for navigation; cooked builds have no
	// ClassGeneratedBy, so the class path is the portable representation.
	static FSoftObjectPath GetClassAssetPath(const UObject* Object)
	{
		return Object ? FSoftObjectPath(Object->GetClass()) : FSoftObjectPath();
	}

#if WITH_SLATE_DEBUGGING
	static FString GetSlateEventTypeText(ESlateDebuggingInputEvent Type)
	{
		if (const UEnum* Enum = StaticEnum<ESlateDebuggingInputEvent>())
		{
			return Enum->GetDisplayNameTextByValue(static_cast<int64>(Type)).ToString();
		}
		return FString::FromInt(static_cast<int32>(Type));
	}

	// Key and analog value extraction shared by the input-event and pre-process hooks.
	static void ExtractKeyAndValue(ESlateDebuggingInputEvent EventType, const FInputEvent* InputEvent, FInputDebugEventRecord& Record)
	{
		if (!InputEvent)
		{
			return;
		}

		switch (EventType)
		{
		case ESlateDebuggingInputEvent::PreviewKeyDown:
		case ESlateDebuggingInputEvent::KeyDown:
		case ESlateDebuggingInputEvent::KeyUp:
			{
				const FKeyEvent* KeyEvent = static_cast<const FKeyEvent*>(InputEvent);
				Record.Key      = KeyEvent->GetKey();
				Record.RawValue = (EventType == ESlateDebuggingInputEvent::KeyUp) ? 0.f : 1.f;
			}
			break;

		case ESlateDebuggingInputEvent::AnalogInput:
			{
				const FAnalogInputEvent* AnalogEvent = static_cast<const FAnalogInputEvent*>(InputEvent);
				Record.Key      = AnalogEvent->GetKey();
				Record.RawValue = AnalogEvent->GetAnalogValue();
			}
			break;

		case ESlateDebuggingInputEvent::PreviewMouseButtonDown:
		case ESlateDebuggingInputEvent::MouseButtonDown:
		case ESlateDebuggingInputEvent::MouseButtonUp:
		case ESlateDebuggingInputEvent::MouseButtonDoubleClick:
			{
				const FPointerEvent* PointerEvent = static_cast<const FPointerEvent*>(InputEvent);
				Record.Key      = PointerEvent->GetEffectingButton();
				Record.RawValue = (EventType == ESlateDebuggingInputEvent::MouseButtonUp) ? 0.f : 1.f;
			}
			break;

		case ESlateDebuggingInputEvent::MouseWheel:
			{
				const FPointerEvent* PointerEvent = static_cast<const FPointerEvent*>(InputEvent);
				Record.RawValue = PointerEvent->GetWheelDelta();
			}
			break;

		case ESlateDebuggingInputEvent::KeyChar:
			{
				const FCharacterEvent* CharacterEvent = static_cast<const FCharacterEvent*>(InputEvent);
				const TCHAR Character = CharacterEvent->GetCharacter();
				Record.AdditionalContent = FString::ConstructFromPtrSize(&Character, 1);
			}
			break;

		default:
			break;
		}
	}

	// Device identity of the event plus the registry descriptor for that device, so
	// the tool can name the hardware without a round trip to the Input Devices tab.
	static void FillInputDeviceInfo(const FInputEvent& InputEvent, FInputDebugEventRecord& Record)
	{
		const FInputDeviceId DeviceId = InputEvent.GetInputDeviceId();
		Record.InputDeviceId  = DeviceId.GetId();
		Record.PlatformUserId = InputEvent.GetPlatformUserId().GetInternalId();
		Record.SlateUserIndex = static_cast<int32>(InputEvent.GetUserIndex());

		if (DeviceId.IsValid())
		{
			if (TOptional<FInputDeviceDescriptor> Descriptor = FInputDeviceRegistry::FindDescriptor(DeviceId))
			{
				Record.InputClassName               = Descriptor->InputDeviceName;
				Record.HardwareDeviceIdentifierName = Descriptor->HardwareDeviceIdentifier;
			}
		}
	}

	static FString GetWidgetWindowTitle(const TSharedPtr<SWidget>& Widget)
	{
		if (Widget.IsValid() && FSlateApplication::IsInitialized())
		{
			if (TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef()))
			{
				return Window->GetTitle().ToString();
			}
		}
		return FString();
	}

	// A debugger UI hosted in the captured process tags its root widgets so the
	// input it generates can be told apart from the input being debugged.
	static bool IsInsideDebuggerUI(const SWidget* Widget)
	{
		static const FName DebuggerUITag(UE::PlayerInputDebugger::DebuggerUIWidgetTag);

		for (const SWidget* Current = Widget; Current; Current = Current->GetParentWidget().Get())
		{
			for (const TSharedRef<FTagMetaData>& Tag : Current->GetAllMetaData<FTagMetaData>())
			{
				if (Tag->Tag == DebuggerUITag)
				{
					return true;
				}
			}
		}
		return false;
	}

	static bool IsInsideDebuggerUI(const TSharedPtr<const SWidget>& Widget)
	{
		return IsInsideDebuggerUI(Widget.Get());
	}

	static bool IsInsideDebuggerUI(const FWidgetPath& WidgetPath)
	{
		return WidgetPath.IsValid() && IsInsideDebuggerUI(&WidgetPath.GetLastWidget().Get());
	}

	static bool IsInsideDebuggerUI(const FWeakWidgetPath& WidgetPath)
	{
		return WidgetPath.IsValid() && IsInsideDebuggerUI(WidgetPath.GetLastWidget().Pin());
	}

	// Where an event is heading before any widget has replied: the widget path
	// under the pointer, or the focused widget for keyboard/gamepad. Fills the
	// window title and the own-UI flag so unhandled events can be filtered too.
	static void FillEventTargetInfo(const FInputEvent& InputEvent, FInputDebugEventRecord& Record)
	{
		if (!FSlateApplication::IsInitialized())
		{
			return;
		}

		FSlateApplication& SlateApp = FSlateApplication::Get();
		if (InputEvent.IsPointerEvent())
		{
			const FPointerEvent& PointerEvent = static_cast<const FPointerEvent&>(InputEvent);
			const FWidgetPath TargetPath = SlateApp.LocateWindowUnderMouse(PointerEvent.GetScreenSpacePosition(), SlateApp.GetInteractiveTopLevelWindows(), false, PointerEvent.GetUserIndex());
			if (TargetPath.IsValid())
			{
				Record.RoutedWindowTitle   = TargetPath.GetWindow()->GetTitle().ToString();
				Record.bRoutedToDebuggerUI = IsInsideDebuggerUI(TargetPath);
			}
			return;
		}

		const TSharedPtr<SWidget> FocusedWidget = SlateApp.GetUserFocusedWidget(InputEvent.GetUserIndex());
		Record.RoutedWindowTitle   = GetWidgetWindowTitle(FocusedWidget);
		Record.bRoutedToDebuggerUI = IsInsideDebuggerUI(FocusedWidget);
	}

	// Handler widget type plus the nearest UUserWidget, for the asset link.
	static void FillHandlerWidgetInfo(const TSharedPtr<SWidget>& HandlerWidget, FInputDebugEventRecord& Record)
	{
		if (!HandlerWidget.IsValid())
		{
			return;
		}

		Record.HandlerWidgetType    = HandlerWidget->GetType().ToString();
		Record.RoutedWindowTitle    = GetWidgetWindowTitle(HandlerWidget);
		Record.bRoutedToDebuggerUI |= IsInsideDebuggerUI(HandlerWidget);

		TSharedPtr<SWidget> Current = HandlerWidget;
		while (Current.IsValid())
		{
			if (Current->GetType() == TEXT("SObjectWidget"))
			{
				if (UUserWidget* UserWidget = static_cast<SObjectWidget*>(Current.Get())->GetWidgetObject())
				{
					Record.UserWidgetName      = UserWidget->GetClass()->GetName();
					Record.UserWidgetAssetPath = GetClassAssetPath(UserWidget);
				}
				break;
			}
			Current = Current->GetParentWidget();
		}
	}

	static FString GetWidgetTypeText(const TSharedPtr<const SWidget>& Widget)
	{
		return Widget.IsValid() ? Widget->GetType().ToString() : FString();
	}

	static FString GetFocusEventTypeText(ESlateDebuggingFocusEvent FocusEventType)
	{
		switch (FocusEventType)
		{
		case ESlateDebuggingFocusEvent::FocusChanging: return TEXT("Focus Changing");
		case ESlateDebuggingFocusEvent::FocusLost:     return TEXT("Focus Lost");
		case ESlateDebuggingFocusEvent::FocusReceived: return TEXT("Focus Received");
		default:                                       return TEXT("Focus");
		}
	}

	static FString GetFocusCauseText(EFocusCause Cause)
	{
		switch (Cause)
		{
		case EFocusCause::Mouse:                return TEXT("Mouse");
		case EFocusCause::Navigation:           return TEXT("Navigation");
		case EFocusCause::SetDirectly:          return TEXT("Set Directly");
		case EFocusCause::Cleared:              return TEXT("Cleared");
		case EFocusCause::OtherWidgetLostFocus: return TEXT("Other Widget Lost Focus");
		case EFocusCause::WindowActivate:       return TEXT("Window Activate");
		default:                                return TEXT("Unknown");
		}
	}

	static const SWindow* GetActiveModalWindow()
	{
		return FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetActiveModalWindow().Get() : nullptr;
	}

	static bool IsMouseFocusEvent(ESlateDebuggingInputEvent EventType)
	{
		return EventType == ESlateDebuggingInputEvent::MouseEnter || EventType == ESlateDebuggingInputEvent::MouseLeave;
	}

	// DragLeave is always broadcast as handled, so it never names a handler. Slate
	// also routes a synthetic pointer move before a drop; its DragOver reply is not
	// the drop handler. Other DragOver replies are (touch drags record TouchMoved).
	static bool IsDragNotificationForScope(ESlateDebuggingInputEvent ReplyType, ESlateDebuggingInputEvent ScopeType)
	{
		if (ReplyType == ESlateDebuggingInputEvent::DragLeave)
		{
			return true;
		}
		return ReplyType == ESlateDebuggingInputEvent::DragOver
			&& (ScopeType == ESlateDebuggingInputEvent::MouseButtonUp || ScopeType == ESlateDebuggingInputEvent::TouchEnd);
	}
#endif // WITH_SLATE_DEBUGGING
}

FInputDebugEventCollector::FInputDebugEventCollector(FOnEventRecord InOnEventRecord)
	: OnEventRecord(MoveTemp(InOnEventRecord))
{
#if WITH_SLATE_DEBUGGING
	SlateInputEventHandle   = FSlateDebugging::InputEvent.AddRaw(this, &FInputDebugEventCollector::OnSlateInputEvent);
	SlateMouseCaptureHandle = FSlateDebugging::MouseCaptureEvent.AddRaw(this, &FInputDebugEventCollector::OnSlateMouseCaptureEvent);
	SlatePreProcessHandle   = FSlateDebugging::PreProcessInputEvent.AddRaw(this, &FInputDebugEventCollector::OnSlatePreProcessInputEvent);
	SlateFocusHandle        = FSlateDebugging::FocusEvent.AddRaw(this, &FInputDebugEventCollector::OnSlateFocusEvent);
	SlateNavigationHandle   = FSlateDebugging::AttemptNavigationEvent.AddRaw(this, &FInputDebugEventCollector::OnSlateNavigationEvent);
	SlateCursorHandle       = FSlateDebugging::CursorChangedEvent.AddRaw(this, &FInputDebugEventCollector::OnSlateCursorChangedEvent);
	FSlateDebugging::RegisterWidgetInputRoutingEvent(this);
#endif

#if UE_PLAYER_INPUT_INCLUDE_DEBUG
	EventExecutedHandle = UE::Input::FPlayerInputDebugging::OnPlayerInputEventExecuted.AddRaw(
		this, &FInputDebugEventCollector::OnPlayerInputEventExecuted);
	FlushedHandle = UE::Input::FPlayerInputDebugging::OnPlayerInputFlushed.AddRaw(
		this, &FInputDebugEventCollector::OnPlayerInputFlushed);
#endif
}

FInputDebugEventCollector::~FInputDebugEventCollector()
{
#if WITH_SLATE_DEBUGGING
	FSlateDebugging::InputEvent.Remove(SlateInputEventHandle);
	FSlateDebugging::MouseCaptureEvent.Remove(SlateMouseCaptureHandle);
	FSlateDebugging::PreProcessInputEvent.Remove(SlatePreProcessHandle);
	FSlateDebugging::FocusEvent.Remove(SlateFocusHandle);
	FSlateDebugging::AttemptNavigationEvent.Remove(SlateNavigationHandle);
	FSlateDebugging::CursorChangedEvent.Remove(SlateCursorHandle);
	FSlateDebugging::UnregisterWidgetInputRoutingEvent(this);
#endif

#if UE_PLAYER_INPUT_INCLUDE_DEBUG
	UE::Input::FPlayerInputDebugging::OnPlayerInputEventExecuted.Remove(EventExecutedHandle);
	UE::Input::FPlayerInputDebugging::OnPlayerInputFlushed.Remove(FlushedHandle);
#endif
}

#if WITH_SLATE_DEBUGGING

FInputDebugEventCollector::FProcessScope* FInputDebugEventCollector::FindRecordingScope()
{
	for (int32 Index = ProcessScopes.Num() - 1; Index >= 0; --Index)
	{
		FProcessScope& Scope = ProcessScopes[Index];
		if (!Scope.bMergedIntoParent)
		{
			return Scope.Record.IsSet() ? &Scope : nullptr;
		}
	}
	return nullptr;
}

void FInputDebugEventCollector::EmitSlateRecord(FInputDebugEventRecord&& Record)
{
	// A modal window opened by the in-flight event ticks Slate inside its scope;
	// records raised by that loop are emitted live instead of held until it closes.
	FProcessScope* Scope = FindRecordingScope();
	if (Scope && Scope->ModalWindow == UE::PlayerInputDebugger::Private::GetActiveModalWindow())
	{
		Scope->DeferredRecords.Add(MoveTemp(Record));
	}
	else
	{
		OnEventRecord.ExecuteIfBound(MoveTemp(Record));
	}
}

void FInputDebugEventCollector::OnProcessInput(ESlateDebuggingInputEvent InputEventType, const FInputEvent& Event)
{
	using namespace UE::PlayerInputDebugger::Private;

	// Slate re-dispatches by passing the same event object to another Process*
	// call (touch -> mouse, double-click -> mouse down under capture).
	const bool bRedispatch = !ProcessScopes.IsEmpty() && ProcessScopes.Last().Event == &Event;

	FProcessScope& Scope = ProcessScopes.Emplace_GetRef();
	Scope.Event             = &Event;
	Scope.ModalWindow       = GetActiveModalWindow();
	Scope.EventType         = InputEventType;
	Scope.bMergedIntoParent = bRedispatch;

	// MouseMove scopes never own a record, so the events nested in them
	// (drag/drop, mouse enter/leave) fall back to the handled-only delegate path.
	if (Scope.bMergedIntoParent || InputEventType == ESlateDebuggingInputEvent::MouseMove)
	{
		return;
	}

	FInputDebugEventRecord& Record = Scope.Record.Emplace();
	Record.FrameNumber           = GFrameNumber;
	Record.Source                = EInputDebugEventSource::Slate;
	Record.SlateEventTypeOrdinal = static_cast<uint8>(InputEventType);
	Record.SlateEventTypeText    = GetSlateEventTypeText(InputEventType);

	FillEventTargetInfo(Event, Record);
	ExtractKeyAndValue(InputEventType, &Event, Record);
	FillInputDeviceInfo(Event, Record);
}

void FInputDebugEventCollector::OnPreProcessInput(ESlateDebuggingInputEvent InputEventType, const TCHAR* InputPrecessorName, bool bHandled)
{
	if (!bHandled)
	{
		return;
	}
	if (FProcessScope* Scope = FindRecordingScope())
	{
		Scope->bConsumedByPreProcessor = true;
	}
}

void FInputDebugEventCollector::OnInputEvent(ESlateDebuggingInputEvent InputEventType, const FReply& InReply, const TSharedPtr<SWidget>& HandlerWidget)
{
	using namespace UE::PlayerInputDebugger::Private;

	// The first handled reply ends routing, so it is the event's handler. Mouse
	// enter/leave are notifications fired alongside the real event and always
	// arrive as "handled"; they get their own records via OnSlateInputEvent.
	FProcessScope* Scope = FindRecordingScope();
	if (!Scope || Scope->Record->bReplyHandled || !InReply.IsEventHandled() || IsMouseFocusEvent(InputEventType) || IsDragNotificationForScope(InputEventType, Scope->EventType))
	{
		return;
	}

	FInputDebugEventRecord& Record = *Scope->Record;
	Record.bReplyHandled         = true;
	Record.SlateEventTypeOrdinal = static_cast<uint8>(InputEventType);
	Record.SlateEventTypeText    = GetSlateEventTypeText(InputEventType);
	FillHandlerWidgetInfo(HandlerWidget, Record);
}

void FInputDebugEventCollector::OnInputProcessed(ESlateDebuggingInputEvent InputEventType)
{
	// Empty when the collector was created inside a scope that was already open.
	if (ProcessScopes.IsEmpty())
	{
		return;
	}

	// Emitting through EmitSlateRecord hands a nested scope's records (for example
	// the mouse click FAnalogCursor dispatches from a gamepad key down) to the
	// enclosing scope, so they follow its record instead of preceding it.
	FProcessScope Scope = ProcessScopes.Pop(EAllowShrinking::No);

	// The SlatePreProcess record stands in for Record, but Slate reports the
	// pre-processor only after it returns, i.e. after anything it dispatched.
	// Consumed mouse moves (e.g. inside a TouchMoved scope) get no SlatePreProcess
	// record, so keep Record then.
	const int32 PreProcessIndex = Scope.bConsumedByPreProcessor
		? Scope.DeferredRecords.FindLastByPredicate([](const FInputDebugEventRecord& Deferred)
			{
				return Deferred.Source == EInputDebugEventSource::SlatePreProcess;
			})
		: INDEX_NONE;
	if (PreProcessIndex != INDEX_NONE)
	{
		EmitSlateRecord(MoveTemp(Scope.DeferredRecords[PreProcessIndex]));
		Scope.DeferredRecords.RemoveAt(PreProcessIndex);
	}
	else if (Scope.Record.IsSet())
	{
		EmitSlateRecord(MoveTemp(Scope.Record.GetValue()));
	}
	for (FInputDebugEventRecord& Deferred : Scope.DeferredRecords)
	{
		EmitSlateRecord(MoveTemp(Deferred));
	}
}

void FInputDebugEventCollector::OnSlateInputEvent(const FSlateDebuggingInputEventArgs& EventArgs)
{
	using namespace UE::PlayerInputDebugger::Private;

	// Always skip high-frequency mouse move events.
	if (EventArgs.InputEventType == ESlateDebuggingInputEvent::MouseMove)
	{
		return;
	}

	// Inside a process scope the routing hooks build the record; only mouse
	// enter/leave still go through here so they can be shown as their own rows.
	if (FindRecordingScope() && !IsMouseFocusEvent(EventArgs.InputEventType))
	{
		return;
	}

	FInputDebugEventRecord Record;
	Record.FrameNumber          = GFrameNumber;
	Record.Source               = EInputDebugEventSource::Slate;
	Record.SlateEventTypeOrdinal = static_cast<uint8>(EventArgs.InputEventType);
	Record.SlateEventTypeText   = GetSlateEventTypeText(EventArgs.InputEventType);
	Record.bReplyHandled        = EventArgs.Reply.IsEventHandled();
	Record.AdditionalContent    = EventArgs.AdditionalContent;

	ExtractKeyAndValue(EventArgs.InputEventType, EventArgs.InputEvent, Record);
	if (EventArgs.InputEvent)
	{
		FillInputDeviceInfo(*EventArgs.InputEvent, Record);
	}
	FillHandlerWidgetInfo(EventArgs.HandlerWidget, Record);

	EmitSlateRecord(MoveTemp(Record));
}

void FInputDebugEventCollector::OnSlateMouseCaptureEvent(const FSlateDebuggingMouseCaptureEventArgs& EventArgs)
{
	using namespace UE::PlayerInputDebugger::Private;

	FInputDebugEventRecord Record;
	Record.FrameNumber   = GFrameNumber;
	Record.Source        = EInputDebugEventSource::SlateMouseCapture;
	Record.bReplyHandled = EventArgs.Captured; // true = captured, false = lost
	Record.SlateUserIndex = static_cast<int32>(EventArgs.UserIndex);

	if (EventArgs.CaptureWidget.IsValid())
	{
		Record.HandlerWidgetType   = EventArgs.CaptureWidget->GetType().ToString();
		Record.RoutedWindowTitle   = GetWidgetWindowTitle(ConstCastSharedPtr<SWidget>(EventArgs.CaptureWidget));
		Record.bRoutedToDebuggerUI = IsInsideDebuggerUI(EventArgs.CaptureWidget);
	}

	EmitSlateRecord(MoveTemp(Record));
}

void FInputDebugEventCollector::OnSlateFocusEvent(const FSlateDebuggingFocusEventArgs& EventArgs)
{
	using namespace UE::PlayerInputDebugger::Private;

	FInputDebugEventRecord Record;
	Record.FrameNumber           = GFrameNumber;
	Record.Source                = EInputDebugEventSource::SlateFocus;
	Record.SlateEventTypeOrdinal = static_cast<uint8>(EventArgs.FocusEventType);
	Record.SlateEventTypeText    = FString::Printf(TEXT("%s (%s)"), *GetFocusEventTypeText(EventArgs.FocusEventType), *GetFocusCauseText(EventArgs.FocusEvent.GetCause()));
	Record.SlateUserIndex        = static_cast<int32>(EventArgs.FocusEvent.GetUser());
	Record.SourceWidgetType      = GetWidgetTypeText(EventArgs.OldFocusedWidget);
	Record.HandlerWidgetType     = GetWidgetTypeText(EventArgs.NewFocusedWidget);
	Record.RoutedWindowTitle     = GetWidgetWindowTitle(EventArgs.NewFocusedWidget.IsValid() ? EventArgs.NewFocusedWidget : EventArgs.OldFocusedWidget);
	Record.bRoutedToDebuggerUI   = IsInsideDebuggerUI(EventArgs.OldFocusedWidgetPath) || IsInsideDebuggerUI(EventArgs.NewFocusedWidgetPath);
	Record.bReplyHandled         = true;
	Record.AdditionalContent     = EventArgs.ToText().ToString();

	EmitSlateRecord(MoveTemp(Record));
}

void FInputDebugEventCollector::OnSlateNavigationEvent(const FSlateDebuggingNavigationEventArgs& EventArgs)
{
	using namespace UE::PlayerInputDebugger::Private;

	const TSharedPtr<SWidget> SourceWidget = EventArgs.NavigationSource.IsValid() ? EventArgs.NavigationSource.GetLastWidget().ToSharedPtr() : TSharedPtr<SWidget>();

	FInputDebugEventRecord Record;
	Record.FrameNumber           = GFrameNumber;
	Record.Source                = EInputDebugEventSource::SlateNavigation;
	Record.SlateEventTypeOrdinal = static_cast<uint8>(EventArgs.NavigationEvent.GetNavigationType());
	Record.SlateEventTypeText    = FString::Printf(TEXT("Navigate %s"), *StaticEnum<EUINavigation>()->GetDisplayNameTextByValue(static_cast<int64>(EventArgs.NavigationEvent.GetNavigationType())).ToString());
	Record.SlateUserIndex        = static_cast<int32>(EventArgs.NavigationEvent.GetUserIndex());
	Record.SourceWidgetType      = GetWidgetTypeText(SourceWidget);
	Record.HandlerWidgetType     = GetWidgetTypeText(EventArgs.DestinationWidget);
	Record.RoutedWindowTitle     = GetWidgetWindowTitle(EventArgs.DestinationWidget.IsValid() ? EventArgs.DestinationWidget : SourceWidget);
	Record.bRoutedToDebuggerUI   = IsInsideDebuggerUI(EventArgs.NavigationSource) || IsInsideDebuggerUI(EventArgs.DestinationWidget);
	Record.bReplyHandled         = EventArgs.DestinationWidget.IsValid();
	Record.AdditionalContent     = EventArgs.ToText().ToString();

	EmitSlateRecord(MoveTemp(Record));
}

void FInputDebugEventCollector::OnSlateCursorChangedEvent(const FSlateDebuggingCursorQueryEventArgs& EventArgs)
{
	using namespace UE::PlayerInputDebugger::Private;

	FInputDebugEventRecord Record;
	Record.FrameNumber           = GFrameNumber;
	Record.Source                = EInputDebugEventSource::SlateCursor;
	Record.SlateEventTypeOrdinal = static_cast<uint8>(EventArgs.Reply.GetCursorType());
	Record.SlateEventTypeText    = EventArgs.Reply.GetCursorWidget().IsValid()
		? FString::Printf(TEXT("Cursor Widget: %s"), *GetWidgetTypeText(EventArgs.Reply.GetCursorWidget()))
		: FString::Printf(TEXT("Cursor: %s"), *StaticEnum<EMouseCursor::Type>()->GetNameStringByValue(static_cast<int64>(EventArgs.Reply.GetCursorType())));
	Record.HandlerWidgetType     = GetWidgetTypeText(EventArgs.WidgetOverridingCursor);
	Record.bReplyHandled         = true;
	Record.AdditionalContent     = EventArgs.ToText().ToString();
	if (EventArgs.WidgetOverridingCursor.IsValid())
	{
		Record.RoutedWindowTitle   = GetWidgetWindowTitle(ConstCastSharedPtr<SWidget>(EventArgs.WidgetOverridingCursor));
		Record.bRoutedToDebuggerUI = IsInsideDebuggerUI(EventArgs.WidgetOverridingCursor);
	}
	else if (FSlateApplication::IsInitialized())
	{
		// No widget answered the query (default cursor); attribute the record to the
		// captor or whatever is under the cursor so the own-UI filter still applies.
		// The query does not say which user it ran for, so assume the cursor user.
		FSlateApplication& SlateApp = FSlateApplication::Get();
		FWidgetPath PathUnderCursor;
		if (const TSharedPtr<FSlateUser> CursorUser = SlateApp.GetCursorUser())
		{
			if (CursorUser->HasCursorCapture())
			{
				PathUnderCursor = CursorUser->GetCaptorPath(FSlateApplication::CursorPointerIndex);
			}
			if (!PathUnderCursor.IsValid())
			{
				PathUnderCursor = SlateApp.LocateWindowUnderMouse(CursorUser->GetCursorPosition(), SlateApp.GetInteractiveTopLevelWindows(), false, CursorUser->GetUserIndex());
			}
		}
		if (PathUnderCursor.IsValid())
		{
			Record.RoutedWindowTitle   = PathUnderCursor.GetWindow()->GetTitle().ToString();
			Record.bRoutedToDebuggerUI = IsInsideDebuggerUI(PathUnderCursor);
		}
	}

	EmitSlateRecord(MoveTemp(Record));
}

void FInputDebugEventCollector::OnSlatePreProcessInputEvent(const FSlateDebuggingPreProcessInputEventArgs& EventArgs)
{
	using namespace UE::PlayerInputDebugger::Private;

	// Only events the pre-processor actually consumed are interesting; unconsumed
	// pre-process passes happen every frame for every processor and would drown the log.
	if (!EventArgs.bHandled)
	{
		return;
	}

	if (EventArgs.InputEventType == ESlateDebuggingInputEvent::MouseMove)
	{
		return;
	}

	FInputDebugEventRecord Record;
	Record.FrameNumber           = GFrameNumber;
	Record.Source                = EInputDebugEventSource::SlatePreProcess;
	Record.SlateEventTypeOrdinal = static_cast<uint8>(EventArgs.InputEventType);
	Record.SlateEventTypeText    = GetSlateEventTypeText(EventArgs.InputEventType);
	Record.bReplyHandled         = true; // pre-processor consumed = always handled
	Record.PreprocessorName      = EventArgs.PreprocessorName ? FString(EventArgs.PreprocessorName) : FString();

	ExtractKeyAndValue(EventArgs.InputEventType, EventArgs.InputEvent, Record);
	if (EventArgs.InputEvent)
	{
		FillInputDeviceInfo(*EventArgs.InputEvent, Record);
	}

	EmitSlateRecord(MoveTemp(Record));
}

#endif // WITH_SLATE_DEBUGGING

#if UE_PLAYER_INPUT_INCLUDE_DEBUG

void FInputDebugEventCollector::OnPlayerInputEventExecuted(const UPlayerInput* PlayerInput, const UE::Input::FPlayerInputDebuggingArgs& Args)
{
	using namespace UE::PlayerInputDebugger::Private;

	FInputDebugEventRecord Record;
	Record.FrameNumber = GFrameNumber;
	Record.Source      = EInputDebugEventSource::Player;
	Record.InputValue  = Args.InputValue;

	if (const APlayerController* OwningPC = PlayerInput->GetTypedOuter<APlayerController>())
	{
		Record.PlayerControllerId   = static_cast<int32>(OwningPC->GetUniqueID());
		Record.PlayerControllerName = OwningPC->GetName();
	}

	// Resolve the action name to a UInputAction asset (only succeeds for Enhanced Input actions).
	if (const UInputAction* Action = FindObject<UInputAction>(nullptr, *Args.ActionName))
	{
		Record.ActionName      = Action->GetName();
		Record.ActionAssetPath = FSoftObjectPath(Action);
	}
	else
	{
		Record.ActionName = Args.ActionName;
	}

	if (const UInputComponent* InputComponent = Args.InputComponent.Get())
	{
		Record.InputComponentName     = InputComponent->GetName();
		Record.InputComponentPriority = InputComponent->Priority;
		if (const AActor* Owner = InputComponent->GetOwner())
		{
			Record.OwnerName      = Owner->GetActorNameOrLabel();
			Record.OwnerAssetPath = GetClassAssetPath(Owner);
		}
		else if (const UObject* Outer = InputComponent->GetOuter())
		{
			Record.OwnerName      = Outer->GetName();
			Record.OwnerAssetPath = GetClassAssetPath(Outer);
		}
	}

	if (const UObject* Listener = Args.ListeningObject.Get())
	{
		if (const AActor* ListenerActor = Cast<AActor>(Listener))
		{
			Record.ListeningObjectName = ListenerActor->GetActorNameOrLabel();
		}
		else
		{
			Record.ListeningObjectName = Listener->GetName();
		}
		Record.ListeningObjectAssetPath = GetClassAssetPath(Listener);
	}

	OnEventRecord.ExecuteIfBound(MoveTemp(Record));
}

void FInputDebugEventCollector::OnPlayerInputFlushed(const UPlayerInput* PlayerInput)
{
	FInputDebugEventRecord Record;
	Record.FrameNumber = GFrameNumber;
	Record.Source      = EInputDebugEventSource::PlayerFlush;

	if (const APlayerController* OwningPC = PlayerInput->GetTypedOuter<APlayerController>())
	{
		Record.PlayerControllerId   = static_cast<int32>(OwningPC->GetUniqueID());
		Record.PlayerControllerName = OwningPC->GetName();
	}

	// Capture the BP VM callstack so tools can show what triggered the flush.
	Record.ScriptCallstack = FFrame::GetScriptCallstack(/*bReturnEmpty*/ true);

	OnEventRecord.ExecuteIfBound(MoveTemp(Record));
}

#endif // UE_PLAYER_INPUT_INCLUDE_DEBUG
