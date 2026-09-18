// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::Tasks {

class FCancellationToken;

}

class UTransactor;

namespace UE::ToolsetRegistry
{
	/// Producer side of a tool call's cancellation flag, one per unit of work the user can
	/// stop. Shared so that every token derived from it keeps the flag alive; trip it with
	/// Source->Cancel().
	using FToolCancellationSource = TSharedRef<UE::Tasks::FCancellationToken>;

	/// Read-only handle a running tool polls for cancellation. Converts from a source.
	using FToolCancellationToken = TSharedPtr<const UE::Tasks::FCancellationToken>;

	/// What one tool call carries that belongs to the call rather than to the tool.
	///
	/// Supplied by whoever dispatches the call and threaded down to the tool, so a host can
	/// identify its calls, stop them, and capture their edits without any of that being
	/// process-wide state.
	///
	/// Every field is optional; a default-constructed context describes an unattributed call.
	struct FToolCallContext
	{
		/// Identifies the call to its dispatcher. Empty when the dispatcher does not track calls.
		FString ToolCallId;

		/// Polled by the tool to stop early. Null when the call cannot be stopped.
		FToolCancellationToken CancellationToken;

		/// Undo buffer this call's edits are captured into: GEditor->Trans points at it for as
		/// long as the call occupies the game thread. Null when the host is not capturing.
		TWeakObjectPtr<UTransactor> CaptureBuffer;
	};
}
