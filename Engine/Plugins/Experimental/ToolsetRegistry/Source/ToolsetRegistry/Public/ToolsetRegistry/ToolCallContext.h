// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResultContext.h"
#include "Hash/Blake3.h"
#include "Misc/Optional.h"

namespace UE::ToolsetRegistry
{
	/// Producer side of a tool call's cancellation flag, one per unit of work the user can
	/// stop. Shared so that every token derived from it keeps the flag alive; trip it with
	/// Source->Cancel().
	using FToolCancellationSource = UE::AsyncFunctionResult::FCancellationSource;

	/// Read-only handle a running tool polls for cancellation. Converts from a source.
	using FToolCancellationToken = UE::AsyncFunctionResult::FCancellationToken;

	enum class ECallRoute : uint8
	{
		Direct,
		EDA,
		MCP
	};

	struct FCallAttribution
	{
		ECallRoute CallRoute = ECallRoute::Direct;
		TOptional<FBlake3Hash> ClientNameHash;
		TOptional<FBlake3Hash> ModelNameHash;
		/// Hash of the name of the application that hosts the client, such as an editor panel that runs an agent. Unset when the client reports none.
		TOptional<FBlake3Hash> ClientHostAppNameHash;
	};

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
		/// Polled by the callee to stop early. Null when the call cannot be stopped.
		FToolCancellationToken CancellationToken;
		/// Undo buffer this call's edits are captured into: the editor's undo buffer is redirected
		/// to it during each capture step. Null when the host is not capturing.
		TWeakObjectPtr<UTransactor> CaptureBuffer;
		TOptional<FCallAttribution> Attribution;
	};
}
