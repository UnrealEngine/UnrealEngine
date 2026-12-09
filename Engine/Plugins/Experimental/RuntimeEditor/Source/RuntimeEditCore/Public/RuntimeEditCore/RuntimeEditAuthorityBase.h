// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "RuntimeEditCore/RuntimeEditAuthority.h"
#include "RuntimeEditCore/RuntimeEditOperationHandler.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "RuntimeEditCore/RuntimeEditResultFuture.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API RUNTIMEEDITCORE_API

class UObject;
class UWorld;

namespace UE::RuntimeEdit
{
	/**
	 * Finds the handler of each of Batch's edits, in batch order, and checks that each payload is of its handler's type. Adds a refusal,
	 * with EditId set, for each edit whose operation no module registered or whose payload does not match. Returns true, with one
	 * handler per edit in OutHandlers, when every edit passed. Game thread only.
	 */
	[[nodiscard]] UE_API bool ResolveOperationHandlers(const FRuntimeEditBatch& Batch, TArray<TSharedRef<IOperationHandler>>& OutHandlers, TArray<FRuntimeEditRefusal>& OutRefusals);

	/**
	 * What the checks and the apply of one batch share, made once per batch by FAuthorityBase::MakeBatchContext. An authority keeps facts
	 * of its own, gathered once for the whole batch, in a type derived from it.
	 */
	struct FBatchContext
	{
		FBatchContext(const FOperationContext& InOperationContext, bool bInApplying)
			: OperationContext(InOperationContext)
			, bApplying(bInApplying)
		{
		}

		virtual ~FBatchContext() = default;

		FBatchContext(const FBatchContext&) = delete;
		FBatchContext& operator=(const FBatchContext&) = delete;

		/** What the batch's operation handlers are told. */
		FOperationContext OperationContext;

		/** One per edit, in batch order, once every operation resolved. */
		TArray<TSharedRef<IOperationHandler>> Handlers;

		/** False when the batch is only checked (UE::RuntimeEdit::Check). */
		bool bApplying = false;
	};

	/**
	 * An authority that runs the steps every authority shares, so that a product only adds its own rules through the hooks below.
	 *
	 * Steps, in order:
	 * 1. Finds each edit's operation handler and checks its payload type.
	 * 2. CheckRequester.
	 * 3. When applying: the approval, then CheckBeforeApply.
	 * 4. For each target: its handler's ResolveTarget, then CheckTarget, then the lock rule (FLockQuery).
	 * 5. Each handler's Validate.
	 * 6. When applying: BeginApply, the edits applied in order until one fails, then EndApply.
	 *
	 * - A step runs only when the steps before it refused nothing. Within a step, every reason is found.
	 * - An AI's edit is refused with Reasons::ApprovalRequired until the requester approves it, unless its handler's RequiresApproval
	 *   returns false.
	 * - Sets EditId on every refusal about one edit, the handlers' and the hooks' refusals included.
	 * - An edit fails when its Apply leaves it unapplied or adds a refusal. Adds Reasons::ApplyFailed for one that failed without
	 *   giving a reason.
	 * - Refuses a batch that EndApply refused or rolled back, with Reasons::ApplyFailed when EndApply gave no reason.
	 * - Completes the result before SubmitBatch returns.
	 *
	 * Game thread only.
	 */
	class FAuthorityBase : public IAuthority
	{
	public:
		UE_API explicit FAuthorityBase(UWorld& InWorld);

		/** The world this authority runs, or null once it is gone, when every batch is refused with Reasons::NoAuthority. */
		[[nodiscard]] UE_API UWorld* GetWorld() const;

	protected:
		//~ Begin IAuthority Interface
		UE_API virtual TSharedRef<FResultFuture> SubmitBatch(FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester) override final;
		UE_API virtual void CheckBatch(const FRuntimeEditBatch& Batch, const FRuntimeEditRequester& Requester, TArray<FRuntimeEditRefusal>& OutRefusals) const override final;
		//~ End IAuthority Interface

		/** What the handlers are told, made once per batch, when it starts. Default: InWorld and Requester, with no editor connected. */
		UE_API virtual FOperationContext MakeOperationContext(UWorld& InWorld, const FRuntimeEditRequester& Requester) const;

		/** Makes the batch's context, never null. Override to return a type derived from FBatchContext, which the hooks then cast to. */
		UE_API virtual TUniquePtr<FBatchContext> MakeBatchContext(const FOperationContext& OperationContext, bool bApplying) const;

		/** The requester's own rules, such as its origin, access and edit state, once per batch. Adds one refusal per problem. */
		UE_API virtual void CheckRequester(const FBatchContext& Context, const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals) const;

		/** Rules that hold only when applying, after the approval, such as the requester not being in the middle of an edit. */
		UE_API virtual void CheckBeforeApply(const FBatchContext& Context, const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals) const;

		/**
		 * The authority's rules for Object, which Target of Edit resolved to. Adds one refusal per problem; the base sets EditId and Target
		 * on those that leave them unset. Returns the object the lock rule judges, such as the actor or entity Object belongs to, or null
		 * to skip the lock rule. The lock rule only runs when this refused nothing. Default: Object, with no refusal.
		 */
		UE_API virtual const UObject* CheckTarget(const FBatchContext& Context, const FRuntimeEdit& Edit, const FRuntimeEditTargetId& Target, const UObject& Object, TArray<FRuntimeEditRefusal>& OutRefusals) const;

		/** Before the first edit applies, to open an undo transaction for example. */
		UE_API virtual void BeginApply(FBatchContext& Context);

		/**
		 * Once the last edit applied or the first one failed, as InOutResult says, before the result completes. An authority that rolls
		 * the batch back clears bApplied on the outcomes it undid; one that cannot finish the batch adds a refusal. Either way the batch
		 * is refused.
		 */
		UE_API virtual void EndApply(FBatchContext& Context, FRuntimeEditResult& InOutResult);

	private:
		/** The batch's context, or null with a refusal once the world is gone. */
		TUniquePtr<FBatchContext> MakeContextFor(const FRuntimeEditRequester& Requester, bool bApplying, TArray<FRuntimeEditRefusal>& OutRefusals) const;

		/** Every check up to the handlers' Validate, the apply-only ones included when Context applies. True when none refused. */
		bool RunChecks(FBatchContext& Context, const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals) const;

		TWeakObjectPtr<UWorld> World;
	};
}

#undef UE_API
