// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"

#define UE_API RUNTIMEEDITCORE_API

namespace UE::RuntimeEdit
{
	/**
	 * Tells a tool who asked for the call running on this thread. The requester is never a tool argument, since a model controls those.
	 *
	 * How it is used:
	 * - The host opens a scope around the tool call, with the requester it built from its own state.
	 * - The tool calls Capture() once, at entry. A write in a game needs a captured requester: ResolveCallTarget gives the rule.
	 *
	 * Rules:
	 * - Covers only what runs before the scope closes. Capture() returns a copy, safe to keep for an asynchronous continuation.
	 * - Thread-local: no other thread sees it. Open and close it on the same thread, whichever thread that is: closing it on another
	 *   one is fatal. Never keep it open across a wait, as whatever else runs on the thread meanwhile would see it.
	 * - Nested scopes: the innermost wins, and closing it restores the one before.
	 * - Needs no authority.
	 */
	class FCallScope
	{
	public:
		UE_API explicit FCallScope(const FRuntimeEditRequester& InRequester);
		UE_API ~FCallScope();

		FCallScope(const FCallScope&) = delete;
		FCallScope& operator=(const FCallScope&) = delete;
		FCallScope(FCallScope&&) = delete;
		FCallScope& operator=(FCallScope&&) = delete;

		/** A copy of the requester of the innermost scope open on this thread; unset outside any. Call it at the tool's entry. */
		[[nodiscard]] static UE_API TOptional<FRuntimeEditRequester> Capture();

	private:
		FRuntimeEditRequester Requester;
		const FCallScope* Previous = nullptr;
		uint32 OpeningThreadId = 0;
	};
}

#undef UE_API
