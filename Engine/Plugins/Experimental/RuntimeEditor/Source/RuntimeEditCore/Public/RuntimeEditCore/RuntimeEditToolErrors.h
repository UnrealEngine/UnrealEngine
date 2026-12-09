// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "UObject/NameTypes.h"

#define UE_API RUNTIMEEDITCORE_API

struct FRuntimeEditRefusal;

namespace UE::RuntimeEdit
{
	/**
	 * Refusal reasons of a tool's own checks, made before it submits anything. A refusal of the edit contract keeps the contract's
	 * reason, so that one machine-readable vocabulary reaches a model.
	 */
	namespace Reasons
	{
		inline const FName InvalidArgument("invalid_argument");
		inline const FName UnsupportedArgument("unsupported_argument");
		inline const FName WrongWorld("wrong_world");
	}

	/** One reason a tool call was refused. */
	struct FToolRefusal
	{
		FName Reason;

		FString Message;

		/**
		 * The object path or item id the refusal is about, when it is about one thing. The message names it for a reader, by a label
		 * that may not be unique; this is what a model passes back in its next call.
		 */
		FString Target;
	};

	/** {"message": Message, "refusals": [{"reason", "message", "target"?}]}, condensed. */
	[[nodiscard]] UE_API FString MakeToolErrorJson(const FString& Message, TConstArrayView<FToolRefusal> Refusals);

	/** MakeToolErrorJson for one refusal, whose message is also the error's message. */
	[[nodiscard]] UE_API FString MakeToolErrorJson(const FToolRefusal& Refusal);

	/**
	 * The tool refusals of an edit result's refusals, the target named by its id. Drops each refusal's edit id and its target's
	 * domain, which a tool error does not carry.
	 */
	[[nodiscard]] UE_API TArray<FToolRefusal> MakeToolRefusals(TConstArrayView<FRuntimeEditRefusal> Refusals);

	/**
	 * Fails the running tool call with MakeToolErrorJson(Message, Refusals) through a script exception, so that the call fails in a
	 * cooked game too, where the tool registry's own error helper only logs, or does nothing in Test and Shipping.
	 *
	 * Rules:
	 * - Fails the call only on the game thread, inside a tool call. With no script frame, as in a direct C++ call, or on another
	 *   thread, the error is only logged as an error.
	 * - Does not stop the tool: return right after.
	 * - Raise once per call, with every refusal. The registry joins several errors with new lines, which is no longer one JSON
	 *   document.
	 * - For a tool that returns its value: a tool that returns an asynchronous result sets MakeToolErrorJson on that result instead.
	 */
	UE_API void RaiseToolRefusals(const FString& Message, TConstArrayView<FToolRefusal> Refusals);

	/** RaiseToolRefusals for one refusal, whose message is also the error's message. Same rules. */
	UE_API void RaiseToolRefusal(const FToolRefusal& Refusal);

#if WITH_DEV_AUTOMATION_TESTS
	/**
	 * Collects, instead of raising, every tool error raised on this thread while it lives, so that a test can call a tool function
	 * directly and read its error.
	 *
	 * Rules:
	 * - Thread-local: open and close it on the same thread. Closing it on another one is fatal.
	 * - Never keep it open across a wait, as it would also collect the errors of whatever else runs on the thread meanwhile.
	 * - Nested captures: the innermost collects, and closing it restores the one before.
	 */
	class FScopedToolErrorCapture final
	{
	public:
		UE_API FScopedToolErrorCapture();
		UE_API ~FScopedToolErrorCapture();

		FScopedToolErrorCapture(const FScopedToolErrorCapture&) = delete;
		FScopedToolErrorCapture& operator=(const FScopedToolErrorCapture&) = delete;
		FScopedToolErrorCapture(FScopedToolErrorCapture&&) = delete;
		FScopedToolErrorCapture& operator=(FScopedToolErrorCapture&&) = delete;

		const TArray<FString>& GetErrors() const
		{
			return Errors;
		}

		/** The "reason" of every refusal of every captured error, in order, joined with ", ". */
		[[nodiscard]] UE_API FString JoinReasons() const;

		/** The innermost capture open on this thread, or null. */
		[[nodiscard]] static UE_API FScopedToolErrorCapture* GetCurrent();

		void Add(const FString& Error)
		{
			Errors.Add(Error);
		}

	private:
		TArray<FString> Errors;
		FScopedToolErrorCapture* Previous = nullptr;
		uint32 OpeningThreadId = 0;
	};

	/** The "reason" of every refusal of a tool error made by MakeToolErrorJson, in order, joined with ", ". "<not json>" for any other text. */
	[[nodiscard]] UE_API FString JoinToolErrorReasons(const FString& Error);
#endif
}

#undef UE_API
