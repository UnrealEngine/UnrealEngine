// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Debugging/SlateDebugging.h"
#include "GameFramework/PlayerInputDebugging.h"
#include "PlayerInputDebuggerRecords.h"

class UPlayerInput;

/**
 * Hooks the global input debugging delegates (Slate debugging and player input
 * debugging) and converts every event into a serializable FInputDebugEventRecord.
 *
 * The hooks are installed for the lifetime of this object; the capture service
 * only creates a collector while at least one subscriber is attached so a
 * dormant service has zero capture overhead.
 *
 * View-preference filtering (mouse focus events, zero-value legacy inputs,
 * own-window events) is NOT applied here — records carry enough context for the
 * service and the tools to filter. Only always-noise events (MouseMove) are
 * dropped at the source.
 */
class FInputDebugEventCollector
{
public:
	DECLARE_DELEGATE_OneParam(FOnEventRecord, FInputDebugEventRecord&&);

	explicit FInputDebugEventCollector(FOnEventRecord InOnEventRecord);
	~FInputDebugEventCollector();

	FInputDebugEventCollector(const FInputDebugEventCollector&) = delete;
	FInputDebugEventCollector& operator=(const FInputDebugEventCollector&) = delete;

private:
#if WITH_SLATE_DEBUGGING
	void OnSlateInputEvent(const FSlateDebuggingInputEventArgs& EventArgs);
	void OnSlateMouseCaptureEvent(const FSlateDebuggingMouseCaptureEventArgs& EventArgs);
	void OnSlatePreProcessInputEvent(const FSlateDebuggingPreProcessInputEventArgs& EventArgs);

	FDelegateHandle SlateInputEventHandle;
	FDelegateHandle SlateMouseCaptureHandle;
	FDelegateHandle SlatePreProcessHandle;
#endif

#if UE_PLAYER_INPUT_INCLUDE_DEBUG
	void OnPlayerInputEventExecuted(const UPlayerInput* PlayerInput, const UE::Input::FPlayerInputDebuggingArgs& Args);
	void OnPlayerInputFlushed(const UPlayerInput* PlayerInput);

	FDelegateHandle EventExecutedHandle;
	FDelegateHandle FlushedHandle;
#endif

	FOnEventRecord OnEventRecord;
};
