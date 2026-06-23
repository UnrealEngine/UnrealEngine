// Copyright Epic Games, Inc. All Rights Reserved.

#include "InputDebugEventCollector.h"

#include "Blueprint/UserWidget.h"
#include "Components/InputComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Input/Events.h"
#include "InputAction.h"
#include "InputTriggers.h"
#include "Slate/SObjectWidget.h"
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

		default:
			break;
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
#endif // WITH_SLATE_DEBUGGING

	// Class path of an object's class. In the editor a tool can resolve this back
	// to the generating Blueprint asset for navigation; cooked builds have no
	// ClassGeneratedBy, so the class path is the portable representation.
	static FSoftObjectPath GetClassAssetPath(const UObject* Object)
	{
		return Object ? FSoftObjectPath(Object->GetClass()) : FSoftObjectPath();
	}
}

FInputDebugEventCollector::FInputDebugEventCollector(FOnEventRecord InOnEventRecord)
	: OnEventRecord(MoveTemp(InOnEventRecord))
{
#if WITH_SLATE_DEBUGGING
	SlateInputEventHandle   = FSlateDebugging::InputEvent.AddRaw(this, &FInputDebugEventCollector::OnSlateInputEvent);
	SlateMouseCaptureHandle = FSlateDebugging::MouseCaptureEvent.AddRaw(this, &FInputDebugEventCollector::OnSlateMouseCaptureEvent);
	SlatePreProcessHandle   = FSlateDebugging::PreProcessInputEvent.AddRaw(this, &FInputDebugEventCollector::OnSlatePreProcessInputEvent);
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
#endif

#if UE_PLAYER_INPUT_INCLUDE_DEBUG
	UE::Input::FPlayerInputDebugging::OnPlayerInputEventExecuted.Remove(EventExecutedHandle);
	UE::Input::FPlayerInputDebugging::OnPlayerInputFlushed.Remove(FlushedHandle);
#endif
}

#if WITH_SLATE_DEBUGGING

void FInputDebugEventCollector::OnSlateInputEvent(const FSlateDebuggingInputEventArgs& EventArgs)
{
	using namespace UE::PlayerInputDebugger::Private;

	// Always skip high-frequency mouse move events.
	if (EventArgs.InputEventType == ESlateDebuggingInputEvent::MouseMove)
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

	// Handler widget info: type name + walk up to find the nearest UUserWidget.
	if (EventArgs.HandlerWidget.IsValid())
	{
		Record.HandlerWidgetType  = EventArgs.HandlerWidget->GetType().ToString();
		Record.RoutedWindowTitle  = GetWidgetWindowTitle(EventArgs.HandlerWidget);

		TSharedPtr<SWidget> Current = EventArgs.HandlerWidget;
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

	OnEventRecord.ExecuteIfBound(MoveTemp(Record));
}

void FInputDebugEventCollector::OnSlateMouseCaptureEvent(const FSlateDebuggingMouseCaptureEventArgs& EventArgs)
{
	using namespace UE::PlayerInputDebugger::Private;

	FInputDebugEventRecord Record;
	Record.FrameNumber   = GFrameNumber;
	Record.Source        = EInputDebugEventSource::SlateMouseCapture;
	Record.bReplyHandled = EventArgs.Captured; // true = captured, false = lost

	if (EventArgs.CaptureWidget.IsValid())
	{
		Record.HandlerWidgetType = EventArgs.CaptureWidget->GetType().ToString();
		Record.RoutedWindowTitle = GetWidgetWindowTitle(ConstCastSharedPtr<SWidget>(EventArgs.CaptureWidget));
	}

	OnEventRecord.ExecuteIfBound(MoveTemp(Record));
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

	OnEventRecord.ExecuteIfBound(MoveTemp(Record));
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
