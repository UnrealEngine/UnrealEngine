// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCoreTestHelpers.h"
#include "RuntimeEditCoreTestTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "RuntimeEditCore/RuntimeEditAuthority.h"
#include "RuntimeEditCore/RuntimeEditAuthorityBase.h"
#include "RuntimeEditCore/RuntimeEditAuthorityProvider.h"
#include "RuntimeEditCore/RuntimeEditLocks.h"
#include "RuntimeEditCore/RuntimeEditOperationHandler.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "RuntimeEditCore/RuntimeEditResultFuture.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RuntimeEdit::Test::AuthorityBase
{
	const FName FirstOperation("RuntimeEditTest.First");
	const FName SecondOperation("RuntimeEditTest.Second");
	const FName DefaultsOperation("RuntimeEditTest.Defaults");

	/** What the steps of a batch record, in order. */
	using FCallLog = TArray<FString>;

	/** A handler whose every answer the spec sets, recording its calls. */
	class FScriptedHandler final : public IOperationHandler
	{
	public:
		FScriptedHandler(FName InOperation, FCallLog& InCalls)
			: Operation(InOperation)
			, Calls(InCalls)
		{
		}

		EEditEffect Effect = EEditEffect::Modify;
		bool bRequiresApproval = true;

		/** Validate refuses for this reason when it is set. */
		FName ValidateRefusal;

		/** Apply fails, for ApplyRefusal when it is set and for no reason otherwise. */
		bool bApplyFails = false;
		FName ApplyRefusal;

		/** A successful Apply also refuses for this reason when it is set, which breaks Apply's contract. */
		FName AppliedRefusal;

		/** Null for an operation that takes no payload. */
		const UScriptStruct* PayloadType = FRuntimeEditCoreTestPayload::StaticStruct();

		/** What a successful Apply reports in its outcome. */
		TArray<FRuntimeEditTargetId> CreatedTargets;
		FInstancedStruct Details;

		/** What the operation context said, as Validate and Apply saw it. */
		mutable bool bSawEditorConnected = false;
		bool bSawEditorConnectedInApply = false;

		virtual FName GetOperation() const override
		{
			return Operation;
		}

		virtual EEditEffect GetEffect() const override
		{
			return Effect;
		}

		virtual const UScriptStruct* GetPayloadType() const override
		{
			return PayloadType;
		}

		virtual bool RequiresApproval() const override
		{
			return bRequiresApproval;
		}

		virtual void Validate(const FOperationContext& Context, const FRuntimeEdit& Edit, TArray<FRuntimeEditRefusal>& OutRefusals) const override
		{
			Calls.Add(TEXT("Validate ") + Operation.ToString());
			bSawEditorConnected = Context.bEditorConnected;
			if (!ValidateRefusal.IsNone())
			{
				OutRefusals.Add(MakeRefusal(ValidateRefusal, TEXT("The value is out of range.")));
			}
		}

		virtual void Apply(const FOperationContext& Context, const FRuntimeEdit& Edit, FRuntimeEditOutcome& OutOutcome, TArray<FRuntimeEditRefusal>& OutRefusals) override
		{
			Calls.Add(TEXT("Apply ") + Operation.ToString());
			bSawEditorConnectedInApply = Context.bEditorConnected;
			if (!bApplyFails)
			{
				OutOutcome.bApplied = true;
				OutOutcome.CreatedTargets = CreatedTargets;
				OutOutcome.Details = Details;
				if (!AppliedRefusal.IsNone())
				{
					OutRefusals.Add(MakeRefusal(AppliedRefusal, TEXT("That was only partly applied.")));
				}
			}
			else if (!ApplyRefusal.IsNone())
			{
				OutRefusals.Add(MakeRefusal(ApplyRefusal, TEXT("That cannot change here.")));
			}
		}

	private:
		FName Operation;
		FCallLog& Calls;
	};

	/** FTestAuthority's batch context, with a fact it gathers once per batch. */
	struct FTestBatchContext : FBatchContext
	{
		using FBatchContext::FBatchContext;

		FString GatheredFact;
	};

	/** Records every hook it runs; each refuses for the reason the spec sets for it. */
	class FTestAuthority final : public FAuthorityBase
	{
	public:
		FTestAuthority(UWorld& InWorld, FCallLog& InCalls)
			: FAuthorityBase(InWorld)
			, Calls(InCalls)
		{
		}

		FName RequesterRefusal;
		FName BeforeApplyRefusal;
		FName TargetRefusal;
		bool bEditorConnected = false;

		/** BeginApply clears bEditorConnected, as if the editor disconnected while the batch runs. */
		bool bEditorDisconnectsInBeginApply = false;

		/** What CheckTarget names for the lock rule instead of the target, when set. */
		const UObject* LockSubject = nullptr;
		bool bSkipLockRule = false;

		/** EndApply undoes every applied edit. */
		bool bRollBack = false;

		mutable FString SeenFact;
		TOptional<ERuntimeEditStatus> StatusAtEnd;

		TSharedRef<FResultFuture> SubmitHere(FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester)
		{
			return SubmitBatch(MoveTemp(Batch), Requester);
		}

		TArray<FRuntimeEditRefusal> CheckHere(const FRuntimeEditBatch& Batch, const FRuntimeEditRequester& Requester) const
		{
			TArray<FRuntimeEditRefusal> Refusals;
			CheckBatch(Batch, Requester, Refusals);
			return Refusals;
		}

	protected:
		virtual FOperationContext MakeOperationContext(UWorld& InWorld, const FRuntimeEditRequester& Requester) const override
		{
			FOperationContext Context{ InWorld, Requester };
			Context.bEditorConnected = bEditorConnected;
			return Context;
		}

		virtual TUniquePtr<FBatchContext> MakeBatchContext(const FOperationContext& OperationContext, bool bApplying) const override
		{
			TUniquePtr<FTestBatchContext> Context = MakeUnique<FTestBatchContext>(OperationContext, bApplying);
			Context->GatheredFact = TEXT("gathered once");
			return TUniquePtr<FBatchContext>(MoveTemp(Context));
		}

		virtual void CheckRequester(const FBatchContext& Context, const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals) const override
		{
			Calls.Add(TEXT("CheckRequester"));
			SeenFact = static_cast<const FTestBatchContext&>(Context).GatheredFact;
			if (!RequesterRefusal.IsNone())
			{
				OutRefusals.Add(MakeRefusal(RequesterRefusal, TEXT("You may not edit here.")));
			}
		}

		virtual void CheckBeforeApply(const FBatchContext& Context, const FRuntimeEditBatch& Batch, TArray<FRuntimeEditRefusal>& OutRefusals) const override
		{
			Calls.Add(TEXT("CheckBeforeApply"));
			if (!BeforeApplyRefusal.IsNone())
			{
				OutRefusals.Add(MakeRefusal(BeforeApplyRefusal, TEXT("Finish what you are moving first.")));
			}
		}

		virtual const UObject* CheckTarget(const FBatchContext& Context, const FRuntimeEdit& Edit, const FRuntimeEditTargetId& Target, const UObject& Object, TArray<FRuntimeEditRefusal>& OutRefusals) const override
		{
			Calls.Add(TEXT("CheckTarget ") + Object.GetName());
			if (!TargetRefusal.IsNone())
			{
				OutRefusals.Add(MakeRefusal(TargetRefusal, TEXT("That is not on your island.")));
			}

			if (bSkipLockRule)
			{
				return nullptr;
			}
			return LockSubject ? LockSubject : &Object;
		}

		virtual void BeginApply(FBatchContext& Context) override
		{
			Calls.Add(TEXT("BeginApply"));
			if (bEditorDisconnectsInBeginApply)
			{
				bEditorConnected = false;
			}
		}

		virtual void EndApply(FBatchContext& Context, FRuntimeEditResult& InOutResult) override
		{
			Calls.Add(TEXT("EndApply"));
			StatusAtEnd = InOutResult.Status;
			if (bRollBack)
			{
				for (FRuntimeEditOutcome& Outcome : InOutResult.Outcomes)
				{
					Outcome.bApplied = false;
				}
			}
		}

	private:
		FCallLog& Calls;
	};

	/** Serves one world only, counting the authorities it makes. */
	class FTestProvider final : public TAuthorityProvider<FTestAuthority>
	{
	public:
		FTestProvider(UWorld& InServedWorld, FCallLog& InCalls)
			: ServedWorld(&InServedWorld)
			, Calls(InCalls)
		{
		}

		int32 Created = 0;

	protected:
		virtual bool ShouldServeWorld(UWorld& World) const override
		{
			return &World == ServedWorld;
		}

		virtual TUniquePtr<FTestAuthority> CreateAuthority(UWorld& World) override
		{
			++Created;
			return MakeUnique<FTestAuthority>(World, Calls);
		}

	private:
		const UWorld* ServedWorld = nullptr;
		FCallLog& Calls;
	};

	/** A handler that overrides only what it must, so that every default of IOperationHandler applies. */
	class FDefaultsHandler final : public IOperationHandler
	{
	public:
		/** What the operation context said, as Validate saw it; true until then, so that a false is seen. */
		mutable bool bSawEditorConnected = true;

		virtual FName GetOperation() const override
		{
			return DefaultsOperation;
		}

		virtual EEditEffect GetEffect() const override
		{
			return EEditEffect::Modify;
		}

		virtual const UScriptStruct* GetPayloadType() const override
		{
			return FRuntimeEditCoreTestPayload::StaticStruct();
		}

		virtual void Validate(const FOperationContext& Context, const FRuntimeEdit& Edit, TArray<FRuntimeEditRefusal>& OutRefusals) const override
		{
			bSawEditorConnected = Context.bEditorConnected;
		}

		virtual void Apply(const FOperationContext& Context, const FRuntimeEdit& Edit, FRuntimeEditOutcome& OutOutcome, TArray<FRuntimeEditRefusal>& OutRefusals) override
		{
			OutOutcome.bApplied = true;
		}
	};

	/** An authority with no rule of its own, made from its world alone, so that every default of FAuthorityBase applies. */
	class FWorldOnlyAuthority final : public FAuthorityBase
	{
	public:
		using FAuthorityBase::FAuthorityBase;
	};

	/** Keeps every batch pending, as an authority that applies after a round trip does, until it goes away. */
	class FPendingAuthority final : public IAuthority
	{
	public:
		explicit FPendingAuthority(UWorld& InWorld)
		{
		}

	protected:
		virtual TSharedRef<FResultFuture> SubmitBatch(FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester) override
		{
			return Promises.Emplace_GetRef(Batch.BatchId).GetFuture();
		}

	private:
		TArray<FResultPromise> Promises;
	};

	/** Serves one world only, with the authority TAuthorityProvider makes by default. */
	template <typename TAuthority>
	class TOneWorldProvider final : public TAuthorityProvider<TAuthority>
	{
	public:
		explicit TOneWorldProvider(UWorld& InServedWorld)
			: ServedWorld(&InServedWorld)
		{
		}

	protected:
		virtual bool ShouldServeWorld(UWorld& World) const override
		{
			return &World == ServedWorld;
		}

	private:
		const UWorld* ServedWorld = nullptr;
	};

	FRuntimeEdit MakeEdit(FName Operation, TArray<FRuntimeEditTargetId> Targets = TArray<FRuntimeEditTargetId>())
	{
		FRuntimeEdit Edit;
		Edit.Operation = Operation;
		Edit.Payload = FInstancedStruct::Make(FRuntimeEditCoreTestPayload());
		Edit.Targets = MoveTemp(Targets);
		return Edit;
	}

	/** A batch of Edits with its ids assigned, so that the spec can tell which edit a refusal names. */
	FRuntimeEditBatch MakeBatch(TArray<FRuntimeEdit> Edits)
	{
		FRuntimeEditBatch Batch;
		Batch.Edits = MoveTemp(Edits);
		Batch.AssignMissingIds();
		return Batch;
	}

	/** One FirstOperation edit of Object. */
	FRuntimeEditBatch MakeBatchOn(const UObject& Object)
	{
		return MakeBatch({ MakeEdit(FirstOperation, { FRuntimeEditTargetId::MakeObject(Object) }) });
	}
}

BEGIN_DEFINE_SPEC(FRuntimeEditAuthorityBaseSpec, "RuntimeEdit.Core.AuthorityBase", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UWorld> World;
	ULevel* Level = nullptr;
	APlayerController* Player = nullptr;
	FRuntimeEditRequester Requester;
	UE::RuntimeEdit::Test::AuthorityBase::FCallLog Calls;
	TSharedPtr<UE::RuntimeEdit::Test::AuthorityBase::FScriptedHandler> FirstHandler;
	TSharedPtr<UE::RuntimeEdit::Test::AuthorityBase::FScriptedHandler> SecondHandler;
	TUniquePtr<UE::RuntimeEdit::FOperationHandlerRegistration> FirstRegistration;
	TUniquePtr<UE::RuntimeEdit::FOperationHandlerRegistration> SecondRegistration;
END_DEFINE_SPEC(FRuntimeEditAuthorityBaseSpec)

void FRuntimeEditAuthorityBaseSpec::Define()
{
	using namespace UE::RuntimeEdit;
	using namespace UE::RuntimeEdit::Test;
	using namespace UE::RuntimeEdit::Test::AuthorityBase;

	BeforeEach([this]()
	{
		// A world only as an identity: nothing initializes, ticks or spawns into it.
		World.Reset(NewObject<UWorld>(GetTransientPackage()));
		Level = MakeLevel(*World, *World);
		Player = MakePlayer(*World);

		Requester = FRuntimeEditRequester();
		Requester.PlayerController = Player;
		Requester.Origin = ERuntimeEditOrigin::PlayerConnection;

		Calls.Reset();
		FirstHandler = MakeShared<FScriptedHandler>(FirstOperation, Calls);
		SecondHandler = MakeShared<FScriptedHandler>(SecondOperation, Calls);
		FirstRegistration = MakeUnique<FOperationHandlerRegistration>(FirstHandler.ToSharedRef());
		SecondRegistration = MakeUnique<FOperationHandlerRegistration>(SecondHandler.ToSharedRef());
	});

	AfterEach([this]()
	{
		FirstRegistration.Reset();
		SecondRegistration.Reset();
		FirstHandler.Reset();
		SecondHandler.Reset();
		Player = nullptr;
		Level = nullptr;
		World.Reset();
	});

	Describe(TEXT("FAuthorityBase"), [this]()
	{
		It(TEXT("runs its hooks and the handlers in order, then applies every edit in order and completes before returning"), [this]()
		{
			AActor* Door = NewObject<AActor>(Level, FName("RuntimeEditTestDoor"));
			FTestAuthority Authority(*World, Calls);
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation, { FRuntimeEditTargetId::MakeObject(*Door) }), MakeEdit(SecondOperation) });

			const TSharedRef<FResultFuture> Future = Authority.SubmitHere(Batch, Requester);

			TestTrue(TEXT("Complete"), Future->IsComplete());
			const FRuntimeEditResult& Result = Future->GetResult();
			TestTrue(TEXT("Accepted"), Result.IsAccepted());
			TestEqual(TEXT("Steps in order"), FString::Join(Calls, TEXT(", ")), FString(TEXT("CheckRequester, CheckBeforeApply, CheckTarget RuntimeEditTestDoor, ")
				TEXT("Validate RuntimeEditTest.First, Validate RuntimeEditTest.Second, BeginApply, Apply RuntimeEditTest.First, Apply RuntimeEditTest.Second, EndApply")));
			if (TestEqual(TEXT("One outcome per edit"), Result.Outcomes.Num(), 2))
			{
				TestEqual(TEXT("First outcome names its edit"), Result.Outcomes[0].EditId, Batch.Edits[0].EditId);
				TestEqual(TEXT("Second outcome names its edit"), Result.Outcomes[1].EditId, Batch.Edits[1].EditId);
				TestTrue(TEXT("Both applied"), Result.Outcomes[0].bApplied && Result.Outcomes[1].bApplied);
			}
			TestEqual(TEXT("The hooks saw the context's own fact"), Authority.SeenFact, FString(TEXT("gathered once")));
		});

		It(TEXT("refuses an unknown operation, a missing payload and a payload of another type, naming each edit, before any hook"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			FRuntimeEdit MissingPayload = MakeEdit(FirstOperation);
			MissingPayload.Payload.Reset();
			FRuntimeEdit OtherPayload = MakeEdit(FirstOperation);
			OtherPayload.Payload = FInstancedStruct::Make(FRuntimeEditTargetId());
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FName("RuntimeEditTest.Unregistered")), MissingPayload, OtherPayload });

			const FRuntimeEditResult Result = Authority.SubmitHere(Batch, Requester)->GetResult();

			TestEqual(TEXT("Reasons"), JoinReasons(Result), FString(TEXT("unknown_operation, payload_mismatch, payload_mismatch")));
			if (TestEqual(TEXT("Three refusals"), Result.Refusals.Num(), 3))
			{
				TestEqual(TEXT("The first names its edit"), Result.Refusals[0].EditId, Batch.Edits[0].EditId);
				TestEqual(TEXT("The second names its edit"), Result.Refusals[1].EditId, Batch.Edits[1].EditId);
				TestEqual(TEXT("The third names its edit"), Result.Refusals[2].EditId, Batch.Edits[2].EditId);
			}
			TestEqual(TEXT("No hook ran"), Calls.Num(), 0);
		});

		It(TEXT("stops at a requester refusal, which names no edit"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			Authority.RequesterRefusal = Reasons::NotPermitted;

			const FRuntimeEditResult Result = Authority.SubmitHere(MakeBatchOn(*NewObject<AActor>(Level)), Requester)->GetResult();

			TestEqual(TEXT("Reason"), JoinReasons(Result), FString(TEXT("not_permitted")));
			if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
			{
				TestFalse(TEXT("About the whole batch"), Result.Refusals[0].EditId.IsValid());
			}
			TestEqual(TEXT("Nothing after it ran"), FString::Join(Calls, TEXT(", ")), FString(TEXT("CheckRequester")));
		});

		It(TEXT("refuses an AI's unapproved edit of an operation that needs approval, naming it, and nothing else"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			SecondHandler->bRequiresApproval = false;
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation), MakeEdit(SecondOperation) });
			FRuntimeEditRequester Unapproved = Requester;
			Unapproved.bRequestedByAI = true;
			FRuntimeEditRequester Approved = Unapproved;
			Approved.bApprovedByRequester = true;

			const FRuntimeEditResult Result = Authority.SubmitHere(Batch, Unapproved)->GetResult();
			TestEqual(TEXT("Reason"), JoinReasons(Result), FString(TEXT("approval_required")));
			if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
			{
				TestEqual(TEXT("Names the edit that needs it"), Result.Refusals[0].EditId, Batch.Edits[0].EditId);
			}
			TestEqual(TEXT("Stopped before CheckBeforeApply"), FString::Join(Calls, TEXT(", ")), FString(TEXT("CheckRequester")));

			TestTrue(TEXT("Approved"), Authority.SubmitHere(Batch, Approved)->GetResult().IsAccepted());
			TestTrue(TEXT("The requester's own edit"), Authority.SubmitHere(Batch, Requester)->GetResult().IsAccepted());
			TestTrue(TEXT("An operation that needs none"), Authority.SubmitHere(MakeBatch({ MakeEdit(SecondOperation) }), Unapproved)->GetResult().IsAccepted());
		});

		It(TEXT("checks without applying: no approval, no CheckBeforeApply, no apply"), [this]()
		{
			AActor* Door = NewObject<AActor>(Level, FName("RuntimeEditTestDoor"));
			FTestAuthority Authority(*World, Calls);
			Authority.BeforeApplyRefusal = Reasons::RequesterBusy;
			FRuntimeEditRequester Unapproved = Requester;
			Unapproved.bRequestedByAI = true;
			const FRuntimeEditBatch Batch = MakeBatchOn(*Door);

			TestEqual(TEXT("Nothing found"), JoinReasons(Authority.CheckHere(Batch, Unapproved)), FString());
			TestEqual(TEXT("Steps"), FString::Join(Calls, TEXT(", ")), FString(TEXT("CheckRequester, CheckTarget RuntimeEditTestDoor, Validate RuntimeEditTest.First")));

			Unapproved.bApprovedByRequester = true;
			TestEqual(TEXT("Applying runs CheckBeforeApply"), JoinReasons(Authority.SubmitHere(Batch, Unapproved)->GetResult()), FString(TEXT("requester_busy")));
		});

		It(TEXT("refuses a missing target and a target CheckTarget refuses, naming the edit and the target, for every target"), [this]()
		{
			AActor* Door = NewObject<AActor>(Level, FName("RuntimeEditTestDoor"));
			FTestAuthority Authority(*World, Calls);
			Authority.TargetRefusal = Reasons::OutOfScope;
			const FRuntimeEditTargetId Missing = FRuntimeEditTargetId::MakeObjectPath(Door->GetPathName() + TEXT("_Missing"));
			const FRuntimeEditTargetId DoorTarget = FRuntimeEditTargetId::MakeObject(*Door);
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation, { Missing, DoorTarget }) });

			const FRuntimeEditResult Result = Authority.SubmitHere(Batch, Requester)->GetResult();

			TestEqual(TEXT("Reasons"), JoinReasons(Result), FString(TEXT("not_found, out_of_scope")));
			if (TestEqual(TEXT("Two refusals"), Result.Refusals.Num(), 2))
			{
				TestTrue(TEXT("The first names its target"), Result.Refusals[0].Target == Missing);
				TestTrue(TEXT("The second names its target"), Result.Refusals[1].Target == DoorTarget);
				TestTrue(TEXT("Both name the edit"), Result.Refusals[0].EditId == Batch.Edits[0].EditId && Result.Refusals[1].EditId == Batch.Edits[0].EditId);
			}
			TestFalse(TEXT("No Validate after"), Calls.Contains(TEXT("Validate RuntimeEditTest.First")));
		});

		It(TEXT("refuses a target someone else locks, or one under or over it, and never for the requester's own lock"), [this]()
		{
			FScopedFakeLockSource Locks;
			FScopedFakeParents Parents;
			AActor* Frame = NewObject<AActor>(Level);
			AActor* Door = NewObject<AActor>(Level);
			AActor* Knob = NewObject<AActor>(Level);
			Parents.Parents.Add(Door, Frame);
			Parents.Parents.Add(Knob, Door);
			const FLockHolder Other = FLockHolder::MakePlayer(*MakePlayer(*World)->PlayerState);
			FTestAuthority Authority(*World, Calls);

			Locks.Locks.Add(Door, Other);
			const FRuntimeEditBatch OnDoor = MakeBatchOn(*Door);
			const FRuntimeEditResult Result = Authority.SubmitHere(OnDoor, Requester)->GetResult();
			TestEqual(TEXT("Locked by someone else"), JoinReasons(Result), FString(TEXT("locked")));
			if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
			{
				TestTrue(TEXT("Names the target"), Result.Refusals[0].Target == FRuntimeEditTargetId::MakeObject(*Door));
				TestEqual(TEXT("Names the edit"), Result.Refusals[0].EditId, OnDoor.Edits[0].EditId);
			}
			TestEqual(TEXT("Under it"), JoinReasons(Authority.SubmitHere(MakeBatchOn(*Knob), Requester)->GetResult()), FString(TEXT("locked")));
			TestEqual(TEXT("Over it"), JoinReasons(Authority.SubmitHere(MakeBatchOn(*Frame), Requester)->GetResult()), FString(TEXT("locked")));

			Locks.Locks.Add(Door, FLockHolder::MakePlayer(*Player->PlayerState));
			TestTrue(TEXT("The requester's own lock"), Authority.SubmitHere(MakeBatchOn(*Door), Requester)->GetResult().IsAccepted());
			TestTrue(TEXT("Under the requester's own lock"), Authority.SubmitHere(MakeBatchOn(*Knob), Requester)->GetResult().IsAccepted());
		});

		It(TEXT("judges the object CheckTarget names for the lock rule, or skips the rule when it names none"), [this]()
		{
			FScopedFakeLockSource Locks;
			AActor* Owner = NewObject<AActor>(Level);
			AActor* Target = NewObject<AActor>(Level);
			Locks.Locks.Add(Owner, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other")));
			FTestAuthority Authority(*World, Calls);
			Authority.LockSubject = Owner;

			TestEqual(TEXT("The named object is locked"), JoinReasons(Authority.SubmitHere(MakeBatchOn(*Target), Requester)->GetResult()), FString(TEXT("locked")));

			Authority.bSkipLockRule = true;
			TestTrue(TEXT("No object named"), Authority.SubmitHere(MakeBatchOn(*Target), Requester)->GetResult().IsAccepted());
		});

		It(TEXT("names the edit on a Validate refusal and applies nothing"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			SecondHandler->ValidateRefusal = Reasons::NotAllowed;
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation), MakeEdit(SecondOperation) });

			const FRuntimeEditResult Result = Authority.SubmitHere(Batch, Requester)->GetResult();

			TestEqual(TEXT("Reason"), JoinReasons(Result), FString(TEXT("not_allowed")));
			if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
			{
				TestEqual(TEXT("Names the edit"), Result.Refusals[0].EditId, Batch.Edits[1].EditId);
			}
			TestEqual(TEXT("No outcome"), Result.Outcomes.Num(), 0);
			TestFalse(TEXT("Nothing began applying"), Calls.Contains(TEXT("BeginApply")));
		});

		It(TEXT("applies in order until an edit fails, with apply_failed when it gives no reason, and the edits before stay applied"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			SecondHandler->bApplyFails = true;
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation), MakeEdit(SecondOperation), MakeEdit(FirstOperation) });

			const FRuntimeEditResult Result = Authority.SubmitHere(Batch, Requester)->GetResult();

			TestTrue(TEXT("Refused"), Result.IsRefused());
			TestTrue(TEXT("Partly applied"), Result.IsPartiallyApplied());
			TestEqual(TEXT("Reason"), JoinReasons(Result), FString(TEXT("apply_failed")));
			if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
			{
				TestEqual(TEXT("Names the edit that failed"), Result.Refusals[0].EditId, Batch.Edits[1].EditId);
			}
			if (TestEqual(TEXT("An outcome for each edit reached"), Result.Outcomes.Num(), 2))
			{
				TestTrue(TEXT("The first stays applied"), Result.Outcomes[0].bApplied);
				TestFalse(TEXT("The second failed"), Result.Outcomes[1].bApplied);
			}
			TestTrue(TEXT("EndApply saw the refusal"), Authority.StatusAtEnd.Get(ERuntimeEditStatus::Pending) == ERuntimeEditStatus::Refused);
			TestTrue(TEXT("The third never applied"), FString::Join(Calls, TEXT(", ")).EndsWith(TEXT("Apply RuntimeEditTest.First, Apply RuntimeEditTest.Second, EndApply")));

			Calls.Reset();
			SecondHandler->ApplyRefusal = Reasons::NotAllowed;
			const FRuntimeEditResult WithReason = Authority.SubmitHere(Batch, Requester)->GetResult();
			TestEqual(TEXT("The handler's reason"), JoinReasons(WithReason), FString(TEXT("not_allowed")));
			TestTrue(TEXT("Named its edit too"), WithReason.Refusals.Num() == 1 && WithReason.Refusals[0].EditId == Batch.Edits[1].EditId);
		});

		It(TEXT("lets EndApply roll the batch back and say so in the outcomes"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			Authority.bRollBack = true;
			SecondHandler->bApplyFails = true;

			const FRuntimeEditResult Result = Authority.SubmitHere(MakeBatch({ MakeEdit(FirstOperation), MakeEdit(SecondOperation) }), Requester)->GetResult();

			TestTrue(TEXT("Refused"), Result.IsRefused());
			TestTrue(TEXT("Both edits reached Apply before EndApply"), FString::Join(Calls, TEXT(", ")).EndsWith(TEXT("Apply RuntimeEditTest.First, Apply RuntimeEditTest.Second, EndApply")));
			TestEqual(TEXT("An outcome for each edit reached"), Result.Outcomes.Num(), 2);
			TestFalse(TEXT("Nothing stays applied"), Result.IsPartiallyApplied());
		});

		It(TEXT("refuses with apply_failed a batch that EndApply rolls back after every edit applied"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			Authority.bRollBack = true;

			const FRuntimeEditResult Result = Authority.SubmitHere(MakeBatch({ MakeEdit(FirstOperation), MakeEdit(SecondOperation) }), Requester)->GetResult();

			TestTrue(TEXT("EndApply saw an accepted batch"), Authority.StatusAtEnd.Get(ERuntimeEditStatus::Pending) == ERuntimeEditStatus::Accepted);
			TestTrue(TEXT("Refused"), Result.IsRefused());
			TestEqual(TEXT("Reason"), JoinReasons(Result), FString(TEXT("apply_failed")));
			TestFalse(TEXT("Nothing stays applied"), Result.IsPartiallyApplied());
		});

		It(TEXT("stops at an edit whose Apply applies it but adds a refusal"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			SecondHandler->AppliedRefusal = Reasons::NotAllowed;
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation), MakeEdit(SecondOperation), MakeEdit(FirstOperation) });

			const FRuntimeEditResult Result = Authority.SubmitHere(Batch, Requester)->GetResult();

			TestTrue(TEXT("Refused"), Result.IsRefused());
			TestEqual(TEXT("The handler's reason"), JoinReasons(Result), FString(TEXT("not_allowed")));
			TestTrue(TEXT("Names its edit"), Result.Refusals.Num() == 1 && Result.Refusals[0].EditId == Batch.Edits[1].EditId);
			TestEqual(TEXT("No outcome past it"), Result.Outcomes.Num(), 2);
			TestTrue(TEXT("EndApply saw the refusal"), Authority.StatusAtEnd.Get(ERuntimeEditStatus::Pending) == ERuntimeEditStatus::Refused);
			TestTrue(TEXT("The third never applied"), FString::Join(Calls, TEXT(", ")).EndsWith(TEXT("Apply RuntimeEditTest.First, Apply RuntimeEditTest.Second, EndApply")));
		});

		It(TEXT("hands the handlers the operation context it makes"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			Authority.bEditorConnected = true;

			TestTrue(TEXT("Accepted"), Authority.SubmitHere(MakeBatch({ MakeEdit(FirstOperation) }), Requester)->GetResult().IsAccepted());
			TestTrue(TEXT("The handler saw it"), FirstHandler->bSawEditorConnected);
		});

		It(TEXT("keeps the operation context of the batch's start until the batch ends, even if the editor disconnects meanwhile"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			Authority.bEditorConnected = true;
			Authority.bEditorDisconnectsInBeginApply = true;

			TestTrue(TEXT("Accepted"), Authority.SubmitHere(MakeBatch({ MakeEdit(FirstOperation) }), Requester)->GetResult().IsAccepted());
			TestFalse(TEXT("The editor disconnected"), Authority.bEditorConnected);
			TestTrue(TEXT("Apply still saw it connected"), FirstHandler->bSawEditorConnectedInApply);
		});

		It(TEXT("refuses a payload for an operation that takes none, and accepts no payload there and a payload of a derived type elsewhere"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			SecondHandler->PayloadType = nullptr;
			const FRuntimeEditBatch WithPayload = MakeBatch({ MakeEdit(SecondOperation) });
			FRuntimeEdit WithoutPayload = MakeEdit(SecondOperation);
			WithoutPayload.Payload.Reset();
			FRuntimeEdit DerivedPayload = MakeEdit(FirstOperation);
			DerivedPayload.Payload = FInstancedStruct::Make(FRuntimeEditCoreTestDerivedPayload());

			const FRuntimeEditResult Refused = Authority.SubmitHere(WithPayload, Requester)->GetResult();
			TestEqual(TEXT("A payload where none is taken"), JoinReasons(Refused), FString(TEXT("payload_mismatch")));
			if (TestEqual(TEXT("One refusal"), Refused.Refusals.Num(), 1))
			{
				TestEqual(TEXT("Names its edit"), Refused.Refusals[0].EditId, WithPayload.Edits[0].EditId);
			}
			TestTrue(TEXT("No payload where none is taken"), Authority.SubmitHere(MakeBatch({ WithoutPayload }), Requester)->GetResult().IsAccepted());
			TestTrue(TEXT("A payload of a derived type"), Authority.SubmitHere(MakeBatch({ DerivedPayload }), Requester)->GetResult().IsAccepted());
		});

		It(TEXT("runs the lock rule only on a target CheckTarget refused nothing for"), [this]()
		{
			FScopedFakeLockSource Locks;
			AActor* Door = NewObject<AActor>(Level);
			Locks.Locks.Add(Door, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other")));
			FTestAuthority Authority(*World, Calls);
			Authority.TargetRefusal = Reasons::OutOfScope;

			TestEqual(TEXT("One refusal for the target"), JoinReasons(Authority.SubmitHere(MakeBatchOn(*Door), Requester)->GetResult()), FString(TEXT("out_of_scope")));
		});

		It(TEXT("reports what a handler created and its details as the handler gave them"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			const FRuntimeEditTargetId Created = FRuntimeEditTargetId::MakeObjectPath(TEXT("/Game/RuntimeEditTest/Map.Map:PersistentLevel.Created"));
			FRuntimeEditCoreTestPayload GivenDetails;
			GivenDetails.Value = 7;
			FirstHandler->CreatedTargets.Add(Created);
			FirstHandler->Details = FInstancedStruct::Make(GivenDetails);

			const FRuntimeEditResult Result = Authority.SubmitHere(MakeBatch({ MakeEdit(FirstOperation) }), Requester)->GetResult();

			if (TestEqual(TEXT("One outcome"), Result.Outcomes.Num(), 1))
			{
				const FRuntimeEditOutcome& Outcome = Result.Outcomes[0];
				TestTrue(TEXT("What it created"), Outcome.CreatedTargets.Num() == 1 && Outcome.CreatedTargets[0] == Created);
				const FRuntimeEditCoreTestPayload* SeenDetails = Outcome.Details.GetPtr<FRuntimeEditCoreTestPayload>();
				TestTrue(TEXT("Its details"), SeenDetails && SeenDetails->Value == 7);
			}
		});

		It(TEXT("asks for an AI's approval through an editor connection too"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			FRuntimeEditRequester EditorAI;
			EditorAI.Origin = ERuntimeEditOrigin::EditorConnection;
			EditorAI.AccountableId = TEXT("RuntimeEditTest.EditorUser");
			EditorAI.bRequestedByAI = true;
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation) });

			TestEqual(TEXT("Unapproved"), JoinReasons(Authority.SubmitHere(Batch, EditorAI)->GetResult()), FString(TEXT("approval_required")));
			EditorAI.bApprovedByRequester = true;
			TestTrue(TEXT("Approved"), Authority.SubmitHere(Batch, EditorAI)->GetResult().IsAccepted());
		});

		It(TEXT("refuses with no_authority once its world is gone, checking or applying"), [this]()
		{
			FTestAuthority Authority(*World, Calls);
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation) });
			// A weak pointer to a garbage object reads null, as it does once the world is collected.
			World->MarkAsGarbage();

			TestEqual(TEXT("Applying"), JoinReasons(Authority.SubmitHere(Batch, Requester)->GetResult()), FString(TEXT("no_authority")));
			TestEqual(TEXT("Checking"), JoinReasons(Authority.CheckHere(Batch, Requester)), FString(TEXT("no_authority")));
			TestEqual(TEXT("No hook ran"), Calls.Num(), 0);
		});
	});

	Describe(TEXT("TAuthorityProvider"), [this]()
	{
		It(TEXT("makes one authority per world it serves, on first use, and none for another world"), [this]()
		{
			const TStrongObjectPtr<UWorld> OtherWorld(NewObject<UWorld>(GetTransientPackage()));
			FTestProvider Provider(*World, Calls);
			TestEqual(TEXT("None before use"), Provider.Created, 0);

			IAuthority* Authority = Provider.FindAuthority(*World);
			TestNotNull(TEXT("Made"), Authority);
			TestTrue(TEXT("The same one again"), Provider.FindAuthority(*World) == Authority);
			TestEqual(TEXT("Made once"), Provider.Created, 1);
			TestNull(TEXT("None for a world it does not serve"), Provider.FindAuthority(*OtherWorld));
		});

		It(TEXT("makes a new authority once the world is released"), [this]()
		{
			FTestProvider Provider(*World, Calls);

			TestNotNull(TEXT("Made"), Provider.FindAuthority(*World));
			Provider.ReleaseWorld(*World);
			TestNotNull(TEXT("Made again"), Provider.FindAuthority(*World));
			TestEqual(TEXT("Made twice"), Provider.Created, 2);
		});

		It(TEXT("makes no authority for a world that is tearing down, and keeps the one it made before"), [this]()
		{
			const TStrongObjectPtr<UWorld> TearingDown(NewObject<UWorld>(GetTransientPackage()));
			FTestProvider Provider(*TearingDown, Calls);
			TestFalse(TEXT("Not tearing down yet"), static_cast<bool>(TearingDown->bIsTearingDown));

			TearingDown->bIsTearingDown = true;
			TestNull(TEXT("None made"), Provider.FindAuthority(*TearingDown));
			TestEqual(TEXT("Not asked to make one"), Provider.Created, 0);

			TearingDown->bIsTearingDown = false;
			IAuthority* Authority = Provider.FindAuthority(*TearingDown);
			TestNotNull(TEXT("Made"), Authority);
			TearingDown->bIsTearingDown = true;
			TestTrue(TEXT("Kept while it tears down"), Provider.FindAuthority(*TearingDown) == Authority);
			TearingDown->bIsTearingDown = false;
		});

		It(TEXT("is found only through the registration its owner holds, so that Submit and Check reach its authority"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			const FRuntimeEditBatch Batch = MakeBatch({ MakeEdit(FirstOperation) });
			FTestProvider Provider(*World, Calls);
			TestNull(TEXT("Not found before it is registered"), FindAuthority(*World));
			{
				const FAuthorityProviderRegistration Registration(Provider);

				TestTrue(TEXT("Found"), FindAuthority(*World) == Provider.FindAuthority(*World));
				TestTrue(TEXT("Submitted"), Submit(*World, Batch, Requester)->GetResult().IsAccepted());
				TestTrue(TEXT("Checked"), UE::RuntimeEdit::Check(*World, Batch, Requester).IsAccepted());
			}
			TestNull(TEXT("Gone with its registration"), FindAuthority(*World));
		});

		It(TEXT("makes its authority from the world alone by default"), [this]()
		{
			TOneWorldProvider<FWorldOnlyAuthority> Provider(*World);

			FWorldOnlyAuthority* Authority = static_cast<FWorldOnlyAuthority*>(Provider.FindAuthority(*World));
			if (TestNotNull(TEXT("Made"), Authority))
			{
				TestTrue(TEXT("For that world"), Authority->GetWorld() == World.Get());
				TestTrue(TEXT("The same one again"), Provider.FindAuthority(*World) == Authority);
			}
		});

		It(TEXT("leaves an authority with no rule of its own core's defaults: no editor connected, approval needed, the lock rule on the target itself"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			TOneWorldProvider<FWorldOnlyAuthority> Provider(*World);
			const FAuthorityProviderRegistration ProviderRegistration(Provider);
			const TSharedRef<FDefaultsHandler> Handler = MakeShared<FDefaultsHandler>();
			const FOperationHandlerRegistration Registration(Handler);
			FScopedFakeLockSource Locks;
			AActor* Door = NewObject<AActor>(Level);
			AActor* Gate = NewObject<AActor>(Level);
			Locks.Locks.Add(Gate, FLockHolder::MakeEditor(TEXT("RuntimeEditTest.Other")));
			FRuntimeEditRequester Unapproved = Requester;
			Unapproved.bRequestedByAI = true;
			const FRuntimeEditBatch OnDoor = MakeBatch({ MakeEdit(DefaultsOperation, { FRuntimeEditTargetId::MakeObject(*Door) }) });
			const FRuntimeEditBatch OnGate = MakeBatch({ MakeEdit(DefaultsOperation, { FRuntimeEditTargetId::MakeObject(*Gate) }) });

			TestTrue(TEXT("Accepted"), Submit(*World, OnDoor, Requester)->GetResult().IsAccepted());
			TestFalse(TEXT("No editor connected"), Handler->bSawEditorConnected);
			TestEqual(TEXT("Approval needed"), JoinReasons(Submit(*World, OnDoor, Unapproved)->GetResult()), FString(TEXT("approval_required")));
			TestEqual(TEXT("The lock rule on the target itself"), JoinReasons(Submit(*World, OnGate, Requester)->GetResult()), FString(TEXT("locked")));
		});

		LatentIt(TEXT("refuses a pending result with apply_failed, on a later tick, once its world is released"), [this](const FDoneDelegate& Done)
		{
			AddExpectedError(TEXT("was dropped by its authority"), EAutomationExpectedErrorFlags::Contains, 1);
			const FScopedNoOtherProviders NoOtherProviders;
			TOneWorldProvider<FPendingAuthority> Provider(*World);
			const FAuthorityProviderRegistration Registration(Provider);

			const TSharedRef<FResultFuture> Future = Submit(*World, MakeBatch({ MakeEdit(FirstOperation) }), Requester);
			if (!TestFalse(TEXT("Pending"), Future->IsComplete()))
			{
				Done.Execute();
				return;
			}

			Future->OnCompleted([this, Done](const FRuntimeEditResult& Result)
			{
				TestTrue(TEXT("Refused"), Result.IsRefused());
				TestEqual(TEXT("Reason"), JoinReasons(Result), FString(TEXT("apply_failed")));
				Done.Execute();
			});

			Provider.ReleaseWorld(*World);
			TestFalse(TEXT("Not refused inside the release"), Future->IsComplete());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
