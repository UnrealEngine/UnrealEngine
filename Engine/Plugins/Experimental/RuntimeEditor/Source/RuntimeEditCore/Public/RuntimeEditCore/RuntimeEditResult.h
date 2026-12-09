// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Guid.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "RuntimeEditResult.generated.h"

#define UE_API RUNTIMEEDITCORE_API

namespace UE::RuntimeEdit
{
	/**
	 * Refusal reasons shared by every authority, so that hosts and tests can rely on them. Submit and the result future produce some
	 * themselves; an authority produces the others where they apply. Authorities and operation handlers add their own.
	 */
	namespace Reasons
	{
		inline const FName NoAuthority("no_authority");
		inline const FName UnsetOrigin("unset_origin");
		inline const FName WrongThread("wrong_thread");
		inline const FName NoRequester("no_requester");
		inline const FName UnsupportedOrigin("unsupported_origin");
		inline const FName EmptyBatch("empty_batch");
		inline const FName BatchTooLarge("batch_too_large");
		inline const FName DuplicateEditId("duplicate_edit_id");
		inline const FName UnknownOperation("unknown_operation");
		inline const FName PayloadMismatch("payload_mismatch");
		inline const FName NotFound("not_found");
		inline const FName ApplyFailed("apply_failed");

		/** An AI's edit that the requester has not approved. */
		inline const FName ApprovalRequired("approval_required");
		/** Someone else holds the target, one of its parents or one of its children. */
		inline const FName Locked("locked");
		/** The host's rules forbid this edit on this object, whoever asks. */
		inline const FName NotAllowed("not_allowed");
		/** This requester may not edit here. */
		inline const FName NotPermitted("not_permitted");
		/** The target is of a kind this authority cannot edit. */
		inline const FName UnsupportedTarget("unsupported_target");
		/** The requester is in the middle of an edit of their own. */
		inline const FName RequesterBusy("requester_busy");
		/** The target is outside what the requester may edit, for example off their island. */
		inline const FName OutOfScope("out_of_scope");
		/** Editing is not possible right now. */
		inline const FName Unavailable("unavailable");
	}
}

UENUM()
enum class ERuntimeEditStatus : uint8
{
	/** Not decided yet: some appliers finish after a round trip. */
	Pending,
	Accepted,
	Refused,
};

/** Why something was refused. */
USTRUCT()
struct FRuntimeEditRefusal
{
	GENERATED_BODY()

	/**
	 * The edit refused, so that a requester can retry that one alone. Unset when the refusal is about the whole batch. Set by the
	 * authority, on the refusals its operation handlers add too.
	 */
	UPROPERTY()
	FGuid EditId;

	/** Unset when the refusal is about the whole edit or batch. */
	UPROPERTY()
	FRuntimeEditTargetId Target;

	/** Stable and machine-readable ("locked", "not_permitted"), for hosts and tests rather than for display. */
	UPROPERTY()
	FName Reason;

	/** One sentence for the requester, naming the object when there is one. A host may relay it to a model as is. */
	UPROPERTY()
	FString Message;
};

/** What happened to one edit that reached its handler's Apply. */
USTRUCT()
struct FRuntimeEditOutcome
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid EditId;

	/** Applied, or handed to an applier that applies it on its round trip. */
	UPROPERTY()
	bool bApplied = false;

	/** Objects the edit created, as targets a later batch can name: a batch resolves all its targets before it applies. */
	UPROPERTY()
	TArray<FRuntimeEditTargetId> CreatedTargets;

	/**
	 * What the handler reports back about what it really applied, for example per option the values a read-back found. Its type is
	 * documented by the operation. Holds no strong object reference, like FRuntimeEdit::Payload.
	 */
	UPROPERTY()
	FInstancedStruct Details;
};

/** What became of one batch: final once Status is no longer Pending. */
USTRUCT()
struct FRuntimeEditResult
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid BatchId;

	UPROPERTY()
	ERuntimeEditStatus Status = ERuntimeEditStatus::Pending;

	/** Every reason found rather than the first. Empty when accepted. */
	UPROPERTY()
	TArray<FRuntimeEditRefusal> Refusals;

	/** One per edit that reached Apply, in batch order. A refused batch still lists the edits applied before the one that failed. */
	UPROPERTY()
	TArray<FRuntimeEditOutcome> Outcomes;

	bool IsAccepted() const
	{
		return Status == ERuntimeEditStatus::Accepted;
	}

	/** True even when edits before the failed one were applied: see IsPartiallyApplied. */
	bool IsRefused() const
	{
		return Status == ERuntimeEditStatus::Refused;
	}

	/** Refused after edits before the failed one were applied. They stay applied, and Outcomes says which. */
	bool IsPartiallyApplied() const
	{
		return IsRefused() && Outcomes.ContainsByPredicate([](const FRuntimeEditOutcome& Outcome) { return Outcome.bApplied; });
	}

	/** "reason: message" for each refusal, joined with "; ", for a log line or a tool error. */
	[[nodiscard]] UE_API FString DescribeRefusals() const;
};

namespace UE::RuntimeEdit
{
	[[nodiscard]] UE_API FRuntimeEditRefusal MakeRefusal(FName Reason, FString Message, FRuntimeEditTargetId Target = FRuntimeEditTargetId());
}

#undef UE_API
