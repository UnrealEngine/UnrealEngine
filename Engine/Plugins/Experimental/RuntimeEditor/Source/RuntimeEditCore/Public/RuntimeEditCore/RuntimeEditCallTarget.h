// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "RuntimeEditCore/RuntimeEditToolErrors.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "Templates/ValueOrError.h"

#define UE_API RUNTIMEEDITCORE_API

class APlayerController;
class UWorld;

namespace UE::RuntimeEdit
{
	enum class ECallContext : uint8
	{
		Editor,
		Game,
	};

	/** What a tool does to the world it acts on: Write for a tool that changes it, Read otherwise. */
	enum class ECallAccess : uint8
	{
		Read,
		Write,
	};

	/**
	 * What a tool call acts on, and for whom. Valid for the call that resolved it only, as it keeps neither the world nor the player
	 * alive: work that finishes later keeps Requester instead, and resolves its player again on the game thread.
	 */
	struct FCallTarget
	{
		/** Never null in a resolved target. */
		UWorld* World = nullptr;

		ECallContext Context = ECallContext::Editor;

		/** Editor context and read access only: World is the play world of a PIE session. */
		bool bPlayWorld = false;

		/** Game context only: the requester the call scope carried. */
		TOptional<FRuntimeEditRequester> Requester;

		/** Game context only: the requester's player, which is in World. */
		APlayerController* Player = nullptr;
	};

	/**
	 * The world a tool call acts on, decided by who asks, never by a tool argument. For a tool that works in the editor and in a
	 * running game under one definition.
	 *
	 * 1. A requester in the call scope (FCallScope): its player's world, which must be a game world that is not a client's. Refused
	 *    with Reasons::UnsetOrigin when its origin is not set, with Reasons::UnsupportedOrigin for an editor connection or the system
	 *    (no host sets one for tools yet), with Reasons::NoRequester when it names no player or one that is gone, and with
	 *    Reasons::WrongWorld for a client or non-game world.
	 * 2. No requester, in an editor process, a commandlet's included: the world the editor's level tools act on.
	 *    - While a PIE instance exists, running or starting: a write is refused with Reasons::WrongWorld, as the editor never writes
	 *      a game world. A read gets:
	 *      - the play world with the lowest instance that is not a client's, with bPlayWorld set;
	 *      - while a PIE instance has no world yet, as while its player logs in, and no play world hosts the game: refused with
	 *        Reasons::Unavailable;
	 *      - while every play world is a client's, as when the game is hosted in another process: refused with Reasons::WrongWorld.
	 *    - Otherwise: the editor world.
	 * 3. No requester otherwise, as in a cooked game or a server: refused with Reasons::NoRequester.
	 *
	 * Access changes rule 2 only: in a game, a tool writes through Submit, which applies the authority's rules.
	 *
	 * Call it once, at the tool's entry, on the game thread, since the call scope is thread-local. From another thread it ensures and
	 * refuses with Reasons::WrongThread.
	 */
	[[nodiscard]] UE_API TValueOrError<FCallTarget, FToolRefusal> ResolveCallTarget(ECallAccess Access);

	/**
	 * ResolveCallTarget, raising its refusal as the call's error. Unset when refused. A tool that returns an asynchronous result calls
	 * ResolveCallTarget instead, and sets the refusal on that result.
	 */
	[[nodiscard]] UE_API TOptional<FCallTarget> ResolveCallTargetOrRaise(ECallAccess Access);

#if WITH_DEV_AUTOMATION_TESTS
	/**
	 * While it lives, ResolveCallTarget acts as outside an editor, so that a test in an editor can drive the cooked-game path. Game
	 * thread only. It applies to every call meanwhile, not only the test's: never keep it open across a wait or a frame.
	 */
	class FScopedNoEditorCallTarget final
	{
	public:
		UE_API FScopedNoEditorCallTarget();
		UE_API ~FScopedNoEditorCallTarget();

		FScopedNoEditorCallTarget(const FScopedNoEditorCallTarget&) = delete;
		FScopedNoEditorCallTarget& operator=(const FScopedNoEditorCallTarget&) = delete;
		FScopedNoEditorCallTarget(FScopedNoEditorCallTarget&&) = delete;
		FScopedNoEditorCallTarget& operator=(FScopedNoEditorCallTarget&&) = delete;
	};
#endif
}

#undef UE_API
