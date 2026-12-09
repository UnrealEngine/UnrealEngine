// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditAuthorityBase.h"

#include "Containers/UnrealString.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AssertionMacros.h"
#include "RuntimeEditCore/RuntimeEditLocks.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Class.h"
#include "UObject/Object.h"

namespace UE::RuntimeEdit
{
	namespace Private
	{
		/** Sets EditId on the refusals from FirstNew on that name no edit. */
		static void NameEdit(TArray<FRuntimeEditRefusal>& Refusals, int32 FirstNew, const FGuid& EditId)
		{
			for (int32 Index = FirstNew; Index < Refusals.Num(); ++Index)
			{
				if (!Refusals[Index].EditId.IsValid())
				{
					Refusals[Index].EditId = EditId;
				}
			}
		}

		/** Sets Target on the refusals from FirstNew on that name no target. */
		static void NameTarget(TArray<FRuntimeEditRefusal>& Refusals, int32 FirstNew, const FRuntimeEditTargetId& Target)
		{
			for (int32 Index = FirstNew; Index < Refusals.Num(); ++Index)
			{
				if (!Refusals[Index].Target.IsSet())
				{
					Refusals[Index].Target = Target;
				}
			}
		}

		static FString DescribeObject(const UObject& Object)
		{
			const AActor* Actor = Cast<AActor>(&Object);
			return Actor ? Actor->GetActorNameOrLabel() : Object.GetName();
		}
	}

	bool ResolveOperationHandlers(const FRuntimeEditBatch& Batch, TArray<TSharedRef<IOperationHandler>>& OutHandlers, TArray<FRuntimeEditRefusal>& OutRefusals)
	{
		OutHandlers.Reset(Batch.Edits.Num());
		bool bAllResolved = true;
		for (const FRuntimeEdit& Edit : Batch.Edits)
		{
			const TSharedPtr<IOperationHandler> Handler = FindOperationHandler(Edit.Operation);
			if (!Handler)
			{
				FRuntimeEditRefusal& Refusal = OutRefusals.Add_GetRef(MakeRefusal(Reasons::UnknownOperation, FString::Printf(TEXT("No tool can make '%s' changes here."), *Edit.Operation.ToString())));
				Refusal.EditId = Edit.EditId;
				bAllResolved = false;
				continue;
			}

			const UScriptStruct* ExpectedPayload = Handler->GetPayloadType();
			const UScriptStruct* ActualPayload = Edit.Payload.GetScriptStruct();
			const bool bPayloadMatches = ExpectedPayload ? (ActualPayload && ActualPayload->IsChildOf(ExpectedPayload)) : !ActualPayload;
			if (!bPayloadMatches)
			{
				FRuntimeEditRefusal& Refusal = OutRefusals.Add_GetRef(MakeRefusal(Reasons::PayloadMismatch, FString::Printf(TEXT("The '%s' change does not carry what it needs."), *Edit.Operation.ToString())));
				Refusal.EditId = Edit.EditId;
				bAllResolved = false;
				continue;
			}

			OutHandlers.Add(Handler.ToSharedRef());
		}
		return bAllResolved;
	}

	FAuthorityBase::FAuthorityBase(UWorld& InWorld)
		: World(&InWorld)
	{
	}

	UWorld* FAuthorityBase::GetWorld() const
	{
		return World.Get();
	}

	TSharedRef<FResultFuture> FAuthorityBase::SubmitBatch(FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester)
	{
		FRuntimeEditResult Result;
		Result.BatchId = Batch.BatchId;
		Result.Status = ERuntimeEditStatus::Refused;

		const TUniquePtr<FBatchContext> Context = MakeContextFor(Requester, /*bApplying*/ true, Result.Refusals);
		if (Context && RunChecks(*Context, Batch, Result.Refusals))
		{
			Result.Status = ERuntimeEditStatus::Accepted;
			BeginApply(*Context);
			for (int32 EditIndex = 0; EditIndex < Batch.Edits.Num(); ++EditIndex)
			{
				const FRuntimeEdit& Edit = Batch.Edits[EditIndex];
				FRuntimeEditOutcome& Outcome = Result.Outcomes.AddDefaulted_GetRef();
				Outcome.EditId = Edit.EditId;

				const int32 FirstNew = Result.Refusals.Num();
				Context->Handlers[EditIndex]->Apply(Context->OperationContext, Edit, Outcome, Result.Refusals);
				if (!Outcome.bApplied && Result.Refusals.Num() == FirstNew)
				{
					Result.Refusals.Add(MakeRefusal(Reasons::ApplyFailed, TEXT("The change could not be applied.")));
				}
				Private::NameEdit(Result.Refusals, FirstNew, Edit.EditId);

				if (Result.Refusals.Num() != FirstNew)
				{
					Result.Status = ERuntimeEditStatus::Refused;
					break;
				}
			}
			EndApply(*Context, Result);

			if (Result.Status == ERuntimeEditStatus::Accepted)
			{
				const bool bAnyUndone = Result.Outcomes.ContainsByPredicate([](const FRuntimeEditOutcome& Outcome) { return !Outcome.bApplied; });
				if (bAnyUndone && Result.Refusals.IsEmpty())
				{
					Result.Refusals.Add(MakeRefusal(Reasons::ApplyFailed, TEXT("The changes were undone.")));
				}
				if (!Result.Refusals.IsEmpty())
				{
					Result.Status = ERuntimeEditStatus::Refused;
				}
			}
		}

		FResultPromise Promise(Batch.BatchId);
		Promise.Complete(MoveTemp(Result));
		return Promise.GetFuture();
	}

	void FAuthorityBase::CheckBatch(const FRuntimeEditBatch& Batch, const FRuntimeEditRequester& Requester, TArray<FRuntimeEditRefusal>& OutRefusals) const
	{
		if (const TUniquePtr<FBatchContext> Context = MakeContextFor(Requester, /*bApplying*/ false, OutRefusals))
		{
			RunChecks(*Context, Batch, OutRefusals);
		}
	}

	FOperationContext FAuthorityBase::MakeOperationContext(UWorld& InWorld, const FRuntimeEditRequester& Requester) const
	{
		return FOperationContext{ InWorld, Requester };
	}

	TUniquePtr<FBatchContext> FAuthorityBase::MakeBatchContext(const FOperationContext& OperationContext, bool bApplying) const
	{
		return MakeUnique<FBatchContext>(OperationContext, bApplying);
	}

	void FAuthorityBase::CheckRequester(const FBatchContext& Context, const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals) const
	{
	}

	void FAuthorityBase::CheckBeforeApply(const FBatchContext& Context, const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals) const
	{
	}

	const UObject* FAuthorityBase::CheckTarget(const FBatchContext& Context, const FRuntimeEdit& Edit, const FRuntimeEditTargetId& Target, const UObject& Object, TArray<FRuntimeEditRefusal>& OutRefusals) const
	{
		return &Object;
	}

	void FAuthorityBase::BeginApply(FBatchContext& Context)
	{
	}

	void FAuthorityBase::EndApply(FBatchContext& Context, FRuntimeEditResult& InOutResult)
	{
	}

	TUniquePtr<FBatchContext> FAuthorityBase::MakeContextFor(const FRuntimeEditRequester& Requester, bool bApplying, TArray<FRuntimeEditRefusal>& OutRefusals) const
	{
		UWorld* AuthorityWorld = World.Get();
		if (!AuthorityWorld)
		{
			OutRefusals.Add(MakeRefusal(Reasons::NoAuthority, TEXT("This world is going away.")));
			return nullptr;
		}

		TUniquePtr<FBatchContext> Context = MakeBatchContext(MakeOperationContext(*AuthorityWorld, Requester), bApplying);
		if (!ensureMsgf(Context.IsValid(), TEXT("An edit authority made no batch context.")))
		{
			OutRefusals.Add(MakeRefusal(Reasons::Unavailable, TEXT("Editing is not possible right now.")));
		}
		return Context;
	}

	bool FAuthorityBase::RunChecks(FBatchContext& Context, const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals) const
	{
		const int32 NumRefusalsBefore = OutRefusals.Num();
		const auto HasRefused = [&OutRefusals, NumRefusalsBefore]()
		{
			return OutRefusals.Num() != NumRefusalsBefore;
		};

		if (!ResolveOperationHandlers(Batch, Context.Handlers, OutRefusals))
		{
			return false;
		}

		CheckRequester(Context, Batch, OutRefusals);
		if (HasRefused())
		{
			return false;
		}

		const FRuntimeEditRequester& Requester = Context.OperationContext.Requester;
		if (Context.bApplying)
		{
			if (Requester.bRequestedByAI && !Requester.bApprovedByRequester)
			{
				for (int32 EditIndex = 0; EditIndex < Batch.Edits.Num(); ++EditIndex)
				{
					if (Context.Handlers[EditIndex]->RequiresApproval())
					{
						FRuntimeEditRefusal& Refusal = OutRefusals.Add_GetRef(MakeRefusal(Reasons::ApprovalRequired, TEXT("This change needs your approval first.")));
						Refusal.EditId = Batch.Edits[EditIndex].EditId;
					}
				}
				if (HasRefused())
				{
					return false;
				}
			}

			CheckBeforeApply(Context, Batch, OutRefusals);
			if (HasRefused())
			{
				return false;
			}
		}

		const FLockQuery Locks(Context.OperationContext.World, FLockHolder::ForRequester(Requester));
		for (int32 EditIndex = 0; EditIndex < Batch.Edits.Num(); ++EditIndex)
		{
			const FRuntimeEdit& Edit = Batch.Edits[EditIndex];
			const IOperationHandler& Handler = *Context.Handlers[EditIndex];
			for (const FRuntimeEditTargetId& Target : Edit.Targets)
			{
				const int32 FirstNew = OutRefusals.Num();
				if (const UObject* Object = Handler.ResolveTarget(Context.OperationContext, Target))
				{
					const UObject* LockSubject = CheckTarget(Context, Edit, Target, *Object, OutRefusals);
					if (LockSubject && OutRefusals.Num() == FirstNew && Locks.FindBlocker(*LockSubject, Handler.GetEffect()).IsSet())
					{
						OutRefusals.Add(MakeRefusal(Reasons::Locked, FString::Printf(TEXT("'%s' is being edited by someone else."), *Private::DescribeObject(*LockSubject))));
					}
				}
				else
				{
					OutRefusals.Add(MakeRefusal(Reasons::NotFound, FString::Printf(TEXT("'%s' was not found."), *Target.Id.Left(MaxObjectPathLength))));
				}
				Private::NameTarget(OutRefusals, FirstNew, Target);
				Private::NameEdit(OutRefusals, FirstNew, Edit.EditId);
			}
		}
		if (HasRefused())
		{
			return false;
		}

		for (int32 EditIndex = 0; EditIndex < Batch.Edits.Num(); ++EditIndex)
		{
			const int32 FirstNew = OutRefusals.Num();
			Context.Handlers[EditIndex]->Validate(Context.OperationContext, Batch.Edits[EditIndex], OutRefusals);
			Private::NameEdit(OutRefusals, FirstNew, Batch.Edits[EditIndex].EditId);
		}
		return !HasRefused();
	}
}
