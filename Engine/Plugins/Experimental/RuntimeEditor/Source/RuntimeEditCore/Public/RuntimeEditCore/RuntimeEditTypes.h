// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/TypeHash.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "RuntimeEditTypes.generated.h"

#define UE_API RUNTIMEEDITCORE_API

class APlayerController;
class UObject;

namespace UE::RuntimeEdit
{
	/** Ceilings on one batch, targets counted over all its edits. Submit refuses a larger batch with Reasons::BatchTooLarge. */
	inline constexpr int32 MaxEditsPerBatch = 64;
	inline constexpr int32 MaxTargetsPerBatch = 32768;

	/** The longest Object-domain id ResolveObjectTarget resolves; a longer one names nothing. */
	inline constexpr int32 MaxObjectPathLength = 512;

	namespace TargetDomains
	{
		/**
		 * The Id is the path of an object in one of the levels of the authority's world: an actor or one of its components. An operation
		 * whose targets live elsewhere resolves them in its handler, by overriding IOperationHandler::ResolveTarget.
		 */
		inline const FName Object("Object");
	}
}

/**
 * The channel an edit came through, which decides the checks it gets. It says how the request arrived, not who made it: the person
 * is FRuntimeEditRequester::PlayerController or AccountableId, and whether an AI made it is FRuntimeEditRequester::bRequestedByAI.
 * A player editing through an editor is EditorConnection with PlayerController set. Set by the host, never from a tool argument.
 */
UENUM()
enum class ERuntimeEditOrigin : uint8
{
	/** Not set by the host. Submit refuses it, so that a forgotten origin never passes for a trusted one. */
	Unset,
	/** Through a player's game connection, for example the in-game edit tools or an in-game assistant. Names the player. */
	PlayerConnection,
	/** Through an editor: one connected to the session, or the one running the world. May name the player its user plays as. */
	EditorConnection,
	/** The game's own code, with no person behind it: a game rule or script, a test. Names no player. */
	System,
};

/** A stable name for what an edit targets, resolved by the authority in its own world. Not a pointer, so it can travel. */
USTRUCT()
struct FRuntimeEditTargetId
{
	GENERATED_BODY()

	/** What Id names, e.g. UE::RuntimeEdit::TargetDomains::Object. An operation may define a domain of its own. */
	UPROPERTY()
	FName Domain;

	UPROPERTY()
	FString Id;

	/**
	 * The Object-domain target naming Object by its path, for the authority of Object's own world: call it on the server. A client's
	 * path is not a server id, since in PIE each instance's packages carry their own UEDPIE_<n>_ prefix: the side that sends a client
	 * path converts it to the server's first.
	 */
	[[nodiscard]] static UE_API FRuntimeEditTargetId MakeObject(const UObject& Object);

	/** The Object-domain target naming the object at ObjectPath, a path in the authority's world. */
	[[nodiscard]] static UE_API FRuntimeEditTargetId MakeObjectPath(FString ObjectPath);

	bool IsSet() const
	{
		return !Domain.IsNone() && !Id.IsEmpty();
	}

	friend bool operator==(const FRuntimeEditTargetId& Lhs, const FRuntimeEditTargetId& Rhs)
	{
		return Lhs.Domain == Rhs.Domain && Lhs.Id == Rhs.Id;
	}

	friend uint32 GetTypeHash(const FRuntimeEditTargetId& Target)
	{
		return HashCombineFast(GetTypeHash(Target.Domain), GetTypeHash(Target.Id));
	}
};

/** One change: what to do (Operation, Payload) to which targets. It says what changes, not how a context stores it. */
USTRUCT()
struct FRuntimeEdit
{
	GENERATED_BODY()

	/** Names the handler that validates and applies this edit, e.g. "Example.Delete". */
	UPROPERTY()
	FName Operation;

	UPROPERTY()
	TArray<FRuntimeEditTargetId> Targets;

	/**
	 * Of the type the operation's handler declares; empty for an operation whose targets say everything. Holds no strong object
	 * reference: batches and results travel outside the garbage collector's reach, so name objects by target id or a weak or soft
	 * pointer.
	 */
	UPROPERTY()
	FInstancedStruct Payload;

	UPROPERTY()
	FGuid EditId;
};

/**
 * What one request asks for. Validated all or nothing, then applied in order: a failed edit stops the batch.
 *
 * Undo:
 * - Each edit is all or nothing: a handler whose Apply fails leaves the world as it found it.
 * - The batch is not: the edits before a failed one stay applied, and the result's outcomes say which, unless the authority rolls them
 *   back in FAuthorityBase::EndApply, for example by undoing the editor transaction it opened in BeginApply.
 * - Undoing an applied batch later is not part of this plugin yet.
 */
USTRUCT()
struct FRuntimeEditBatch
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid BatchId;

	UPROPERTY()
	TArray<FRuntimeEdit> Edits;

	/** A batch of one edit, with its ids assigned. */
	[[nodiscard]] static UE_API FRuntimeEditBatch MakeSingle(FRuntimeEdit Edit);

	/** Gives the batch and each of its edits a new id where theirs is unset. */
	UE_API void AssignMissingIds();
};

/**
 * Who is accountable for a batch and how it arrived. Built by the host from its own state, never from a tool argument. A plain value:
 * copy it freely, into an asynchronous continuation too.
 */
USTRUCT()
struct FRuntimeEditRequester
{
	GENERATED_BODY()

	/**
	 * The accountable player, whose permission and locks apply. Required for PlayerConnection, optional for EditorConnection, null for
	 * System: Submit refuses a System requester that names one, and a batch whose player, once named, is no longer in the authority's
	 * world. A server-side value: a player controller replicates to its owner only. Copying it is safe anywhere; resolve it on the game
	 * thread only.
	 */
	UPROPERTY()
	TWeakObjectPtr<APlayerController> PlayerController;

	/**
	 * Who answers for the batch beyond the player controller's life, for logs and audits: a player's unique net id, or the id of an
	 * editor user or connection. An editor requester without a player holds its locks under this id. Empty when the host has none.
	 */
	UPROPERTY()
	FString AccountableId;

	/** Unset until the host sets it, and refused by Submit while it is. */
	UPROPERTY()
	ERuntimeEditOrigin Origin = ERuntimeEditOrigin::Unset;

	/** An AI made the request, acting for the accountable requester, rather than the requester's own action. */
	UPROPERTY()
	bool bRequestedByAI = false;

	/** For an AI's request: the requester approved this call in the host's UI before it ran. */
	UPROPERTY()
	bool bApprovedByRequester = false;

	/** The host's id of that approval, for audits. */
	UPROPERTY()
	FString ApprovalId;

	/** For an AI's request: the id of the tool call that made it, so that a result traces back to the call. */
	UPROPERTY()
	FString ToolCallId;
};

[[nodiscard]] UE_API const TCHAR* LexToString(ERuntimeEditOrigin Origin);

#undef UE_API
