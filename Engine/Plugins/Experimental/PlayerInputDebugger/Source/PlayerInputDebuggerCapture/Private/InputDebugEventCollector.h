// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Debugging/SlateDebugging.h"
#include "GameFramework/PlayerInputDebugging.h"
#include "PlayerInputDebuggerRecords.h"

class SWindow;
class UPlayerInput;

/**
 * Hooks the global input debugging delegates (Slate debugging and player input
 * debugging) and converts every event into a serializable FInputDebugEventRecord.
 *
 * The hooks are installed for the lifetime of this object; the capture service
 * only creates a collector while at least one subscriber is attached so a
 * dormant service has zero capture overhead.
 *
 * Slate events are collected per FSlateDebugging::FScopeProcessInputEvent scope
 * (via IWidgetInputRoutingEvent) so that every event Slate processes yields one
 * record whether or not a widget handled it; FSlateDebugging::InputEvent alone
 * only reports handled replies. The InputEvent delegate is still used for
 * mouse enter/leave and for events routed outside a process scope.
 *
 * The focus, navigation, mouse-capture and cursor-query delegates the Widget
 * Reflector's event log listens to are mirrored as their own record sources.
 *
 * View-preference filtering (mouse focus events, cursor events, zero-value
 * legacy inputs, own-UI events) is NOT applied here; records carry enough
 * context for the service and the tools to filter. Only always-noise events
 * (MouseMove) are dropped at the source.
 */
class FInputDebugEventCollector
#if WITH_SLATE_DEBUGGING
	: public FSlateDebugging::IWidgetInputRoutingEvent
#endif
{
public:
	DECLARE_DELEGATE_OneParam(FOnEventRecord, FInputDebugEventRecord&&);

	explicit FInputDebugEventCollector(FOnEventRecord InOnEventRecord);
	virtual ~FInputDebugEventCollector();

	FInputDebugEventCollector(const FInputDebugEventCollector&) = delete;
	FInputDebugEventCollector& operator=(const FInputDebugEventCollector&) = delete;

private:
#if WITH_SLATE_DEBUGGING
	//~ Begin IWidgetInputRoutingEvent interface
	virtual void OnProcessInput(ESlateDebuggingInputEvent InputEventType, const FInputEvent& Event) override;
	virtual void OnPreProcessInput(ESlateDebuggingInputEvent InputEventType, const TCHAR* InputPrecessorName, bool bHandled) override;
	virtual void OnRouteInput(ESlateDebuggingInputEvent InputEventType, const FName& RoutedType) override {}
	virtual void OnInputEvent(ESlateDebuggingInputEvent InputEventType, const FReply& InReply, const TSharedPtr<SWidget>& HandlerWidget) override;
	virtual void OnInputRouted(ESlateDebuggingInputEvent InputEventType) override {}
	virtual void OnInputProcessed(ESlateDebuggingInputEvent InputEventType) override;
	//~ End IWidgetInputRoutingEvent interface

	void OnSlateInputEvent(const FSlateDebuggingInputEventArgs& EventArgs);
	void OnSlateMouseCaptureEvent(const FSlateDebuggingMouseCaptureEventArgs& EventArgs);
	void OnSlatePreProcessInputEvent(const FSlateDebuggingPreProcessInputEventArgs& EventArgs);
	void OnSlateFocusEvent(const FSlateDebuggingFocusEventArgs& EventArgs);
	void OnSlateNavigationEvent(const FSlateDebuggingNavigationEventArgs& EventArgs);
	void OnSlateCursorChangedEvent(const FSlateDebuggingCursorQueryEventArgs& EventArgs);

	FDelegateHandle SlateInputEventHandle;
	FDelegateHandle SlateMouseCaptureHandle;
	FDelegateHandle SlatePreProcessHandle;
	FDelegateHandle SlateFocusHandle;
	FDelegateHandle SlateNavigationHandle;
	FDelegateHandle SlateCursorHandle;

	/**
	 * One entry per open FScopeProcessInputEvent. A scope Slate opens to
	 * re-dispatch its parent's event object (touch -> mouse, double-click -> mouse
	 * down under capture) merges into the parent's record; any other nested scope,
	 * e.g. input pumped by a modal window's loop inside a handler, is a separate
	 * event with its own record. MouseMove scopes never own a record.
	 */
	struct FProcessScope
	{
		/** Identity only, for detecting re-dispatch; the event outlives its scope. */
		const FInputEvent* Event = nullptr;
		/** Active modal window when the scope opened (identity only). Records raised under a newer modal are not deferred into this scope. */
		const SWindow* ModalWindow = nullptr;
		/** The event type the scope was opened for; the record's type is overwritten by the handler's reply type. */
		ESlateDebuggingInputEvent EventType = ESlateDebuggingInputEvent::MAX;
		/** Unset for MouseMove scopes and scopes merged into their parent. */
		TOptional<FInputDebugEventRecord> Record;
		/** Records the event caused while in flight (focus, capture, navigation...), emitted after Record so effects follow their cause. */
		TArray<FInputDebugEventRecord> DeferredRecords;
		bool bMergedIntoParent = false;
		/** Set once a pre-processor consumed the event; the SlatePreProcess record then stands in for Record. */
		bool bConsumedByPreProcessor = false;
	};
	TArray<FProcessScope> ProcessScopes;

	/** Innermost scope that owns a record, following merged scopes to their parent; null outside a recorded event. */
	FProcessScope* FindRecordingScope();
	/** Emits a Slate record now, or defers it until the recording scope in flight closes. */
	void EmitSlateRecord(FInputDebugEventRecord&& Record);
#endif

#if UE_PLAYER_INPUT_INCLUDE_DEBUG
	void OnPlayerInputEventExecuted(const UPlayerInput* PlayerInput, const UE::Input::FPlayerInputDebuggingArgs& Args);
	void OnPlayerInputFlushed(const UPlayerInput* PlayerInput);

	FDelegateHandle EventExecutedHandle;
	FDelegateHandle FlushedHandle;
#endif

	FOnEventRecord OnEventRecord;
};
