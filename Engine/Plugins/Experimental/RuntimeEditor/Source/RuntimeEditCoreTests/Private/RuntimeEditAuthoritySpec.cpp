// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditAuthorityTestTypes.h"
#include "RuntimeEditCoreTestHelpers.h"
#include "RuntimeEditCoreTestTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "RuntimeEditCore/RuntimeEditAuthority.h"
#include "RuntimeEditCore/RuntimeEditOperationHandler.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "RuntimeEditCore/RuntimeEditResultFuture.h"
#include "RuntimeEditCore/RuntimeEditTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::RuntimeEdit::Test::Authority
{
	const FName ProbeOperation("RuntimeEditTest.Probe");

	class FProbeHandler final : public IOperationHandler
	{
	public:
		explicit FProbeHandler(FName InOperation = ProbeOperation)
			: Operation(InOperation)
		{
		}

		virtual FName GetOperation() const override
		{
			return Operation;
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
		}

		virtual void Apply(const FOperationContext& Context, const FRuntimeEdit& Edit, FRuntimeEditOutcome& OutOutcome, TArray<FRuntimeEditRefusal>& OutRefusals) override
		{
			OutOutcome.bApplied = true;
		}

	private:
		FName Operation;
	};

	FRuntimeEditResult MakeResult(ERuntimeEditStatus Status)
	{
		FRuntimeEditResult Result;
		Result.Status = Status;
		if (Status == ERuntimeEditStatus::Refused)
		{
			Result.Refusals.Add(MakeRefusal(Reasons::NotFound, TEXT("'Probe' was not found.")));
		}
		return Result;
	}

	/**
	 * Records what reaches it. Decides with Verdict at once, or, when Verdict is Pending, keeps its promises, in Promises and the
	 * last one in LastPromise, for the spec to complete before the authority goes away. Checks without applying as IAuthority does,
	 * unless bChecks, when it adds CheckRefusals.
	 */
	class FFakeAuthority final : public IAuthority
	{
	public:
		ERuntimeEditStatus Verdict = ERuntimeEditStatus::Accepted;
		TArray<FRuntimeEditBatch> Batches;
		TArray<FRuntimeEditRequester> Requesters;
		TArray<FResultPromise> Promises;
		TOptional<FResultPromise> LastPromise;
		bool bChecks = false;
		TArray<FRuntimeEditRefusal> CheckRefusals;
		mutable int32 CheckCalls = 0;

	protected:
		virtual void CheckBatch(const FRuntimeEditBatch& Batch, const FRuntimeEditRequester& Requester, TArray<FRuntimeEditRefusal>& OutRefusals) const override
		{
			++CheckCalls;
			if (!bChecks)
			{
				IAuthority::CheckBatch(Batch, Requester, OutRefusals);
				return;
			}
			OutRefusals.Append(CheckRefusals);
		}

		virtual TSharedRef<FResultFuture> SubmitBatch(FRuntimeEditBatch Batch, const FRuntimeEditRequester& Requester) override
		{
			FResultPromise Promise(Batch.BatchId);
			if (Verdict != ERuntimeEditStatus::Pending)
			{
				Promise.Complete(MakeResult(Verdict));
			}

			Batches.Add(MoveTemp(Batch));
			Requesters.Add(Requester);
			Promises.Add(Promise);
			LastPromise = Promise;
			return Promise.GetFuture();
		}
	};

	/** Answers for one world only. */
	class FFakeProvider final : public IAuthorityProvider
	{
	public:
		UWorld* ServedWorld = nullptr;
		IAuthority* Authority = nullptr;

		virtual IAuthority* FindAuthority(UWorld& World) override
		{
			return &World == ServedWorld ? Authority : nullptr;
		}
	};

	/** Counts the batches OnBatchCompleted announces while it lives, and keeps each of them in order. */
	class FScopedCompletionRecorder
	{
	public:
		FScopedCompletionRecorder()
		{
			Handle = OnBatchCompleted().AddRaw(this, &FScopedCompletionRecorder::Record);
		}

		~FScopedCompletionRecorder()
		{
			OnBatchCompleted().Remove(Handle);
		}

		FScopedCompletionRecorder(const FScopedCompletionRecorder&) = delete;
		FScopedCompletionRecorder& operator=(const FScopedCompletionRecorder&) = delete;

		int32 Count = 0;
		UWorld* LastWorld = nullptr;
		FRuntimeEditRequester LastRequester;
		FRuntimeEditResult LastResult;
		TArray<FRuntimeEditRequester> Requesters;
		TArray<FRuntimeEditResult> Results;

	private:
		void Record(UWorld& World, const FRuntimeEditRequester& Requester, const FRuntimeEditResult& Result)
		{
			++Count;
			LastWorld = &World;
			LastRequester = Requester;
			LastResult = Result;
			Requesters.Add(Requester);
			Results.Add(Result);
		}

		FDelegateHandle Handle;
	};

	FRuntimeEditTargetId MakeProbeTarget()
	{
		return FRuntimeEditTargetId::MakeObjectPath(TEXT("/Game/RuntimeEditTest/Map.Map:PersistentLevel.Probe"));
	}

	FRuntimeEditBatch MakeProbeBatch(int32 EditCount = 1, int32 TargetsPerEdit = 0)
	{
		FRuntimeEditBatch Batch;
		for (int32 Index = 0; Index < EditCount; ++Index)
		{
			FRuntimeEdit Edit;
			Edit.Operation = ProbeOperation;
			Edit.Payload = FInstancedStruct::Make(FRuntimeEditCoreTestPayload());
			Edit.Targets.Init(MakeProbeTarget(), TargetsPerEdit);
			Batch.Edits.Add(MoveTemp(Edit));
		}
		return Batch;
	}
}

BEGIN_DEFINE_SPEC(FRuntimeEditAuthoritySpec, "RuntimeEdit.Core.Authority", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UWorld> World;
	TStrongObjectPtr<UWorld> OtherWorld;
	FRuntimeEditRequester Requester;

	void CreateWorlds()
	{
		// Worlds only as identities: nothing initializes, ticks or spawns into them.
		World.Reset(NewObject<UWorld>(GetTransientPackage()));
		OtherWorld.Reset(NewObject<UWorld>(GetTransientPackage()));
	}

	void ReleaseWorlds()
	{
		World.Reset();
		OtherWorld.Reset();
	}
END_DEFINE_SPEC(FRuntimeEditAuthoritySpec)

void FRuntimeEditAuthoritySpec::Define()
{
	using namespace UE::RuntimeEdit;
	using namespace UE::RuntimeEdit::Test;
	using namespace UE::RuntimeEdit::Test::Authority;

	BeforeEach([this]()
	{
		Requester = FRuntimeEditRequester();
		Requester.Origin = ERuntimeEditOrigin::PlayerConnection;
		Requester.bRequestedByAI = true;
		Requester.bApprovedByRequester = true;
	});

	Describe(TEXT("FResultFuture"), [this]()
	{
		It(TEXT("is pending with its batch id until completed"), [this]()
		{
			const FGuid BatchId = FGuid::NewGuid();
			FResultPromise Promise(BatchId);
			const TSharedRef<FResultFuture> Future = Promise.GetFuture();

			TestFalse(TEXT("Not complete"), Future->IsComplete());
			TestEqual(TEXT("Pending"), Future->GetResult().Status, ERuntimeEditStatus::Pending);
			TestEqual(TEXT("Batch id"), Future->GetResult().BatchId, BatchId);

			Promise.Complete(MakeResult(ERuntimeEditStatus::Accepted));
		});

		It(TEXT("calls back once, when its promise completes it"), [this]()
		{
			FResultPromise Promise(FGuid::NewGuid());
			const TSharedRef<FResultFuture> Future = Promise.GetFuture();
			int32 Calls = 0;
			ERuntimeEditStatus SeenStatus = ERuntimeEditStatus::Pending;
			Future->OnCompleted([&Calls, &SeenStatus](const FRuntimeEditResult& Result)
			{
				++Calls;
				SeenStatus = Result.Status;
			});
			TestEqual(TEXT("Not called before completion"), Calls, 0);

			Promise.Complete(MakeResult(ERuntimeEditStatus::Accepted));

			TestEqual(TEXT("Called once"), Calls, 1);
			TestEqual(TEXT("Saw the result"), SeenStatus, ERuntimeEditStatus::Accepted);
			TestTrue(TEXT("Complete"), Future->IsComplete());
		});

		It(TEXT("calls back at once when already complete, and runs a callback added by a callback"), [this]()
		{
			FResultPromise Promise(FGuid::NewGuid());
			FResultFuture& Future = *Promise.GetFuture();
			int32 InnerCalls = 0;
			Future.OnCompleted([&Future, &InnerCalls](const FRuntimeEditResult&)
			{
				Future.OnCompleted([&InnerCalls](const FRuntimeEditResult&)
				{
					++InnerCalls;
				});
			});
			Promise.Complete(MakeResult(ERuntimeEditStatus::Accepted));
			TestEqual(TEXT("Callback added by a callback ran"), InnerCalls, 1);

			int32 LateCalls = 0;
			Future.OnCompleted([&LateCalls](const FRuntimeEditResult&)
			{
				++LateCalls;
			});
			TestEqual(TEXT("Late callback ran at once"), LateCalls, 1);
		});

		It(TEXT("drops a second completion, from any copy of the promise"), [this]()
		{
			AddExpectedError(TEXT("was completed twice"), EAutomationExpectedErrorFlags::Contains, 1);
			FResultPromise Promise(FGuid::NewGuid());
			FResultPromise Copy = Promise;
			const TSharedRef<FResultFuture> Future = Promise.GetFuture();
			int32 Calls = 0;
			Future->OnCompleted([&Calls](const FRuntimeEditResult&)
			{
				++Calls;
			});

			Copy.Complete(MakeResult(ERuntimeEditStatus::Accepted));
			Promise.Complete(MakeResult(ERuntimeEditStatus::Refused));

			TestTrue(TEXT("One future for both copies"), Copy.GetFuture() == Future);
			TestEqual(TEXT("Called once"), Calls, 1);
			TestTrue(TEXT("First result kept"), Future->GetResult().IsAccepted());
		});

		LatentIt(TEXT("refuses on a later tick, never inside the destructor, a future whose last promise went away before completing it"), [this](const FDoneDelegate& Done)
		{
			AddExpectedError(TEXT("was dropped by its authority"), EAutomationExpectedErrorFlags::Contains, 1);
			TSharedPtr<FResultFuture> Future;
			{
				FResultPromise Promise(FGuid::NewGuid());
				const FResultPromise Copy = Promise;
				Future = Promise.GetFuture();
				Future->OnCompleted([this, Done](const FRuntimeEditResult& Result)
				{
					TestTrue(TEXT("Refused"), Result.IsRefused());
					if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
					{
						TestEqual(TEXT("Reason"), Result.Refusals[0].Reason, Reasons::ApplyFailed);
					}
					Done.Execute();
				});
			}

			TestFalse(TEXT("Not completed inside the destructor"), Future->IsComplete());
		});

		LatentIt(TEXT("refuses on the game thread a future whose last promise went away on another thread"), [this](const FDoneDelegate& Done)
		{
			if (!FPlatformProcess::SupportsMultithreading())
			{
				AddInfo(TEXT("Skipped: this process runs without threads."));
				Done.Execute();
				return;
			}

			AddExpectedError(TEXT("was dropped by its authority"), EAutomationExpectedErrorFlags::Contains, 1);
			TOptional<FResultPromise> Promise(InPlace, FGuid::NewGuid());
			Promise->GetFuture()->OnCompleted([this, Done](const FRuntimeEditResult& Result)
			{
				TestTrue(TEXT("Called back on the game thread"), IsInGameThread());
				TestTrue(TEXT("Refused"), Result.IsRefused());
				if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
				{
					TestEqual(TEXT("Reason"), Result.Refusals[0].Reason, Reasons::ApplyFailed);
				}
				Done.Execute();
			});

			// The task gets the only copy, which goes away with the task on a worker thread.
			TUniqueFunction<void()> DropLastCopy = [LastCopy = Promise.GetValue()]()
			{
			};
			Promise.Reset();
			AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, MoveTemp(DropLastCopy));
		});

		It(TEXT("keeps calling back after a callback released every other reference to it"), [this]()
		{
			TOptional<FResultPromise> Promise(InPlace, FGuid::NewGuid());
			TSharedPtr<FResultFuture> Future = Promise->GetFuture();
			ERuntimeEditStatus SecondSaw = ERuntimeEditStatus::Pending;
			Future->OnCompleted([&Promise, &Future](const FRuntimeEditResult&)
			{
				Future.Reset();
				Promise.Reset();
			});
			Future->OnCompleted([&SecondSaw](const FRuntimeEditResult& Result)
			{
				SecondSaw = Result.Status;
			});

			Promise->Complete(MakeResult(ERuntimeEditStatus::Accepted));

			TestEqual(TEXT("Second callback saw the result"), SecondSaw, ERuntimeEditStatus::Accepted);
		});

		It(TEXT("reports a completion that is still pending as a refusal"), [this]()
		{
			AddExpectedError(TEXT("while still pending"), EAutomationExpectedErrorFlags::Contains, 1);
			FResultPromise Promise(FGuid::NewGuid());

			Promise.Complete(MakeResult(ERuntimeEditStatus::Pending));

			const FRuntimeEditResult& Result = Promise.GetFuture()->GetResult();
			TestTrue(TEXT("Refused"), Result.IsRefused());
			if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
			{
				TestEqual(TEXT("Reason"), Result.Refusals[0].Reason, Reasons::ApplyFailed);
			}
		});

		It(TEXT("gives a refusal without a reason one"), [this]()
		{
			AddExpectedError(TEXT("was refused without a reason"), EAutomationExpectedErrorFlags::Contains, 1);
			FResultPromise Promise(FGuid::NewGuid());
			FRuntimeEditResult Refused;
			Refused.Status = ERuntimeEditStatus::Refused;

			Promise.Complete(MoveTemp(Refused));

			const FRuntimeEditResult& Result = Promise.GetFuture()->GetResult();
			TestTrue(TEXT("Refused"), Result.IsRefused());
			if (TestEqual(TEXT("One refusal"), Result.Refusals.Num(), 1))
			{
				TestEqual(TEXT("Reason"), Result.Refusals[0].Reason, Reasons::ApplyFailed);
			}
		});

		It(TEXT("reports a success that lists refusals as refused"), [this]()
		{
			AddExpectedError(TEXT("was accepted with refusals"), EAutomationExpectedErrorFlags::Contains, 1);
			FResultPromise Promise(FGuid::NewGuid());
			FRuntimeEditResult Accepted = MakeResult(ERuntimeEditStatus::Accepted);
			Accepted.Refusals.Add(MakeRefusal(Reasons::NotFound, TEXT("'Gate' was not found.")));

			Promise.Complete(MoveTemp(Accepted));

			TestTrue(TEXT("Refused"), Promise.GetFuture()->GetResult().IsRefused());
		});

		It(TEXT("keeps its batch id when the result names none or another"), [this]()
		{
			AddExpectedError(TEXT("was completed with the result of batch"), EAutomationExpectedErrorFlags::Contains, 1);
			const FGuid BatchId = FGuid::NewGuid();

			FResultPromise Unnamed(BatchId);
			Unnamed.Complete(MakeResult(ERuntimeEditStatus::Accepted));
			TestEqual(TEXT("No id in the result"), Unnamed.GetFuture()->GetResult().BatchId, BatchId);

			FResultPromise Mismatched(BatchId);
			FRuntimeEditResult OtherBatch = MakeResult(ERuntimeEditStatus::Accepted);
			OtherBatch.BatchId = FGuid::NewGuid();
			Mismatched.Complete(MoveTemp(OtherBatch));
			TestEqual(TEXT("Another id in the result"), Mismatched.GetFuture()->GetResult().BatchId, BatchId);
		});

		It(TEXT("makes a future already refused for one reason"), [this]()
		{
			const FGuid BatchId = FGuid::NewGuid();
			const TSharedRef<FResultFuture> Future = FResultFuture::MakeRefused(BatchId, Reasons::NoAuthority, TEXT("Nothing can apply edits here."));

			TestTrue(TEXT("Complete"), Future->IsComplete());
			TestTrue(TEXT("Refused"), Future->GetResult().IsRefused());
			TestEqual(TEXT("Batch id"), Future->GetResult().BatchId, BatchId);
			if (TestEqual(TEXT("One refusal"), Future->GetResult().Refusals.Num(), 1))
			{
				TestEqual(TEXT("Reason"), Future->GetResult().Refusals[0].Reason, Reasons::NoAuthority);
			}
		});

		It(TEXT("makes a future already refused for several reasons, or for apply_failed when given none"), [this]()
		{
			AddExpectedError(TEXT("was refused without a reason"), EAutomationExpectedErrorFlags::Contains, 1);
			TArray<FRuntimeEditRefusal> Refusals;
			Refusals.Add(MakeRefusal(Reasons::UnsetOrigin, TEXT("The edit does not say how it was requested.")));
			Refusals.Add(MakeRefusal(Reasons::EmptyBatch, TEXT("There is nothing to change.")));

			const TSharedRef<FResultFuture> Future = FResultFuture::MakeRefused(FGuid::NewGuid(), MoveTemp(Refusals));
			TestTrue(TEXT("Complete"), Future->IsComplete());
			TestEqual(TEXT("Every reason"), JoinReasons(Future->GetResult()), FString(TEXT("unset_origin, empty_batch")));

			const TSharedRef<FResultFuture> NoReason = FResultFuture::MakeRefused(FGuid::NewGuid(), TArray<FRuntimeEditRefusal>());
			TestTrue(TEXT("Refused without a reason"), NoReason->GetResult().IsRefused());
			TestEqual(TEXT("Given one"), JoinReasons(NoReason->GetResult()), FString(TEXT("apply_failed")));
		});
	});

	Describe(TEXT("Operation handlers"), [this]()
	{
		BeforeEach([this]()
		{
			TestFalse(TEXT("No probe handler left from another test"), FindOperationHandler(ProbeOperation).IsValid());
		});

		It(TEXT("finds a handler by its operation while it is registered"), [this]()
		{
			const TSharedRef<FProbeHandler> Handler = MakeShared<FProbeHandler>();
			{
				const FOperationHandlerRegistration Registration(Handler);
				TestTrue(TEXT("Registered"), Registration.IsRegistered());
				TestTrue(TEXT("Found"), FindOperationHandler(ProbeOperation) == Handler);
			}
			TestFalse(TEXT("Gone once its registration is"), FindOperationHandler(ProbeOperation).IsValid());
		});

		It(TEXT("refuses a second handler for a taken operation and keeps the first"), [this]()
		{
			AddExpectedError(TEXT("Refusing a second handler"), EAutomationExpectedErrorFlags::Contains, 1);
			const TSharedRef<FProbeHandler> First = MakeShared<FProbeHandler>();
			const TSharedRef<FProbeHandler> Second = MakeShared<FProbeHandler>();

			const FOperationHandlerRegistration FirstRegistration(First);
			{
				const FOperationHandlerRegistration SecondRegistration(Second);
				TestFalse(TEXT("Second refused"), SecondRegistration.IsRegistered());
				TestTrue(TEXT("First kept"), FindOperationHandler(ProbeOperation) == First);
			}
			TestTrue(TEXT("Dropping the refused one keeps the first"), FindOperationHandler(ProbeOperation) == First);
		});

		It(TEXT("refuses a handler that names no operation"), [this]()
		{
			AddExpectedError(TEXT("names no operation"), EAutomationExpectedErrorFlags::Contains, 1);
			const FOperationHandlerRegistration Registration(MakeShared<FProbeHandler>(NAME_None));
			TestFalse(TEXT("Refused"), Registration.IsRegistered());
		});

		It(TEXT("finds nothing for an operation no module registered"), [this]()
		{
			TestFalse(TEXT("Unknown operation"), FindOperationHandler(FName("RuntimeEditTest.Unregistered")).IsValid());
		});
	});

	Describe(TEXT("ResolveObjectTarget"), [this]()
	{
		BeforeEach([this]()
		{
			CreateWorlds();
		});

		AfterEach([this]()
		{
			ReleaseWorlds();
		});

		It(TEXT("finds an actor in a level of the world and its subobjects, directly or through an operation's handler"), [this]()
		{
			AActor* Actor = NewObject<AActor>(MakeLevel(*World, *World));
			URuntimeEditCoreTestObject* Subobject = NewObject<URuntimeEditCoreTestObject>(Actor);
			const FRuntimeEditTargetId Target = FRuntimeEditTargetId::MakeObject(*Actor);

			TestTrue(TEXT("Resolved"), ResolveObjectTarget(*World, Target) == Actor);
			TestTrue(TEXT("Subobject resolved"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*Subobject)) == Subobject);

			const FProbeHandler Handler;
			const FOperationContext Context{ *World, Requester };
			TestTrue(TEXT("Resolved by the default handler"), Handler.ResolveTarget(Context, Target) == Actor);
		});

		It(TEXT("finds an actor in a level the world owns wherever the level sits, as streamed levels do"), [this]()
		{
			AActor* Actor = NewObject<AActor>(MakeLevel(*GetTransientPackage(), *World));

			TestTrue(TEXT("Resolved"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*Actor)) == Actor);
		});

		It(TEXT("refuses what is not in one of the world's levels"), [this]()
		{
			ULevel* Level = MakeLevel(*World, *World);
			AActor* InOtherWorld = NewObject<AActor>(MakeLevel(*OtherWorld, *OtherWorld));
			URuntimeEditCoreTestObject* InWorldOutsideLevels = NewObject<URuntimeEditCoreTestObject>(World.Get());
			URuntimeEditCoreTestObject* InNoWorld = NewObject<URuntimeEditCoreTestObject>(GetTransientPackage());
			AActor* Archetype = NewObject<AActor>(Level, NAME_None, RF_ArchetypeObject);

			TestNull(TEXT("Other world"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*InOtherWorld)));
			TestNull(TEXT("In the world outside its levels"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*InWorldOutsideLevels)));
			TestNull(TEXT("The world itself"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*World)));
			TestNull(TEXT("The level itself"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*Level)));
			TestNull(TEXT("No world"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*InNoWorld)));
			TestNull(TEXT("An archetype, even inside a level"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*Archetype)));
			TestNull(TEXT("A default object"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*GetDefault<URuntimeEditCoreTestObject>())));
		});

		It(TEXT("refuses what is in a visible level but belongs to no live actor, and what is in a level not visible yet or being removed"), [this]()
		{
			ULevel* Level = MakeLevel(*World, *World);
			const FRuntimeEditTargetId NoActors = FRuntimeEditTargetId::MakeObject(*NewObject<URuntimeEditCoreTestObject>(Level));
			AActor* Destroyed = NewObject<AActor>(Level);
			URuntimeEditCoreTestObject* OfDestroyed = NewObject<URuntimeEditCoreTestObject>(Destroyed);
			const FRuntimeEditTargetId OfDestroyedTarget = FRuntimeEditTargetId::MakeObject(*OfDestroyed);
			ULevel* NotVisible = MakeLevel(*World, *World);
			NotVisible->bIsVisible = false;
			const FRuntimeEditTargetId InNotVisible = FRuntimeEditTargetId::MakeObject(*NewObject<AActor>(NotVisible));
			ULevel* BeingRemoved = MakeLevel(*World, *World);
			BeingRemoved->bIsBeingRemoved = true;
			const FRuntimeEditTargetId InBeingRemoved = FRuntimeEditTargetId::MakeObject(*NewObject<AActor>(BeingRemoved));
			TestNull(TEXT("An actor of a visible level being removed"), ResolveObjectTarget(*World, InBeingRemoved));
			BeingRemoved->bIsBeingRemoved = false;

			TestNull(TEXT("A level object that belongs to no actor"), ResolveObjectTarget(*World, NoActors));
			TestTrue(TEXT("A live actor's subobject"), ResolveObjectTarget(*World, OfDestroyedTarget) == OfDestroyed);
			// As DestroyActor does: the actor and its components only.
			Destroyed->MarkAsGarbage();
			TestNull(TEXT("A subobject of a destroyed actor"), ResolveObjectTarget(*World, OfDestroyedTarget));
			TestNull(TEXT("An actor of a level not visible yet"), ResolveObjectTarget(*World, InNotVisible));
		});

		It(TEXT("finds, in an editor world, an actor of a level the user hid, and still refuses a default object"), [this]()
		{
			World->WorldType = EWorldType::Editor;
			ULevel* Hidden = MakeLevel(*World, *World);
			Hidden->bIsVisible = false;
			AActor* InHidden = NewObject<AActor>(Hidden);

			TestTrue(TEXT("An actor of a hidden level"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*InHidden)) == InHidden);
			TestNull(TEXT("A default object"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObject(*GetDefault<URuntimeEditCoreTestObject>())));
		});

		It(TEXT("refuses another domain, a missing object and ids that are not paths"), [this]()
		{
			AActor* Object = NewObject<AActor>(MakeLevel(*World, *World));
			FRuntimeEditTargetId OtherDomain = FRuntimeEditTargetId::MakeObject(*Object);
			OtherDomain.Domain = FName("RuntimeEditTest.OtherDomain");

			TestNull(TEXT("Other domain"), ResolveObjectTarget(*World, OtherDomain));
			TestNull(TEXT("Missing"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(Object->GetPathName() + TEXT("_Missing"))));
			TestNull(TEXT("Not a path"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(TEXT("not a path"))));
			TestNull(TEXT("Empty"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(FString())));
			TestNull(TEXT("Longer than a name"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(TEXT("/Game/") + FString::ChrN(NAME_SIZE, TEXT('A')))));
		});

		It(TEXT("resolves an id up to the length limit and refuses a longer one"), [this]()
		{
			ULevel* Level = MakeLevel(*World, *World);
			const int32 PrefixLength = FRuntimeEditTargetId::MakeObject(*Level).Id.Len() + 1;
			AActor* AtLimit = NewObject<AActor>(Level, FName(*FString::ChrN(MaxObjectPathLength - PrefixLength, TEXT('A'))));
			AActor* OverLimit = NewObject<AActor>(Level, FName(*FString::ChrN(MaxObjectPathLength - PrefixLength + 1, TEXT('A'))));
			const FRuntimeEditTargetId AtLimitTarget = FRuntimeEditTargetId::MakeObject(*AtLimit);
			const FRuntimeEditTargetId OverLimitTarget = FRuntimeEditTargetId::MakeObject(*OverLimit);

			if (TestEqual(TEXT("Id at the limit"), AtLimitTarget.Id.Len(), MaxObjectPathLength))
			{
				TestTrue(TEXT("At the limit"), ResolveObjectTarget(*World, AtLimitTarget) == AtLimit);
			}
			TestEqual(TEXT("Id over the limit"), OverLimitTarget.Id.Len(), MaxObjectPathLength + 1);
			TestNull(TEXT("Over the limit"), ResolveObjectTarget(*World, OverLimitTarget));
		});

		It(TEXT("adds no name for a path whose names were never made, with or without a number suffix"), [this]()
		{
			const FString NeverMade = FString::Printf(TEXT("RuntimeEditTestNeverMade%s"), *FGuid::NewGuid().ToString());
			const FString PackagePath = TEXT("/Game/") + NeverMade;

			TestNull(TEXT("Nothing found"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(PackagePath + TEXT(".") + NeverMade)));
			TestNull(TEXT("Nothing found with a number suffix"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(PackagePath + TEXT("_1.") + NeverMade + TEXT("_1"))));
			TestTrue(TEXT("No package name made"), FName(*PackagePath, FNAME_Find).IsNone());
			TestTrue(TEXT("No object name made"), FName(*NeverMade, FNAME_Find).IsNone());
		});

#if WITH_CASE_PRESERVING_NAME
		It(TEXT("refuses an id whose names exist only with another case, where names keep their case"), [this]()
		{
			AActor* Door = NewObject<AActor>(MakeLevel(*World, *World), FName(*(TEXT("RuntimeEditTestCasedDoor") + FGuid::NewGuid().ToString())));
			const FString DoorPath = Door->GetPathName();
			const FString DoorName = Door->GetName();
			const FString OtherCase = DoorPath.LeftChop(DoorName.Len()) + DoorName.ToUpper();

			TestTrue(TEXT("Found as spelled"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(DoorPath)) == Door);
			TestNull(TEXT("Refused with another case"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(OtherCase)));
		});
#endif

		It(TEXT("adds no name for a missing subobject whose names all exist"), [this]()
		{
			const URuntimeEditCoreTestObject* TopLevelObject = NewObject<URuntimeEditCoreTestObject>(GetTransientPackage());
			const FString Outer = FName(*(TEXT("RuntimeEditTestOuter") + FGuid::NewGuid().ToString())).ToString();
			const FString Inner = FName(*(TEXT("RuntimeEditTestInner") + FGuid::NewGuid().ToString())).ToString();
			const FString MissingPath = FString::Printf(TEXT("%s:%s.%s"), *TopLevelObject->GetPathName(), *Outer, *Inner);

			TestNull(TEXT("Nothing found"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(MissingPath)));
			// The outer chain name that following core redirects would have made.
			TestTrue(TEXT("No outer chain name made"), FName(*FString::Printf(TEXT("%s:%s"), *TopLevelObject->GetName(), *Outer), FNAME_Find).IsNone());
		});

#if WITH_EDITOR
		It(TEXT("gives an id without a PIE prefix the world's own, outside any PIE world's tick"), [this]()
		{
			const FString MapName = TEXT("RuntimeEditTestPIEMap") + FGuid::NewGuid().ToString();
			// The id names the map as the editor does, so that name exists as it would there.
			const FName EditorPackageName(*(TEXT("/Temp/") + MapName));
			UPackage* PIEPackage = CreatePackage(*FString::Printf(TEXT("/Temp/%s_7_%s"), PLAYWORLD_PACKAGE_PREFIX, *MapName));
			PIEPackage->SetFlags(RF_Transient);
			PIEPackage->SetPIEInstanceID(7);
			UWorld* PIEWorld = NewObject<UWorld>(PIEPackage, FName(*MapName), RF_Transient);
			ULevel* PersistentLevel = NewObject<ULevel>(PIEWorld, FName("PersistentLevel"), RF_Transient);
			PersistentLevel->OwningWorld = PIEWorld;
			PersistentLevel->bIsVisible = true;
			AActor* Door = NewObject<AActor>(PersistentLevel, FName("RuntimeEditTestDoor"), RF_Transient);
			const FString EditorId = FString::Printf(TEXT("%s.%s:PersistentLevel.RuntimeEditTestDoor"), *EditorPackageName.ToString(), *MapName);

			TestTrue(TEXT("Resolved in the world's PIE instance"), ResolveObjectTarget(*PIEWorld, FRuntimeEditTargetId::MakeObjectPath(EditorId)) == Door);

			PIEWorld->MarkAsGarbage();
			PIEPackage->MarkAsGarbage();
		});
#endif

		It(TEXT("asks no default object for a subobject it lacks"), [this]()
		{
			const FString MissingSubobject = TEXT(":") + FName("RuntimeEditTestMissingSubobject").ToString();
			const URuntimeEditCoreTestObject* TopLevelObject = NewObject<URuntimeEditCoreTestObject>(GetTransientPackage());
			URuntimeEditCoreTestObject::ResolveSubobjectCalls = 0;

			TestNull(TEXT("Nothing found under an object"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(TopLevelObject->GetPathName() + MissingSubobject)));
			TestEqual(TEXT("An object is asked"), URuntimeEditCoreTestObject::ResolveSubobjectCalls, 1);

			URuntimeEditCoreTestObject::ResolveSubobjectCalls = 0;
			const URuntimeEditCoreTestObject* DefaultObject = GetDefault<URuntimeEditCoreTestObject>();
			TestNull(TEXT("Nothing found under the default object"), ResolveObjectTarget(*World, FRuntimeEditTargetId::MakeObjectPath(DefaultObject->GetPathName() + MissingSubobject)));
			TestEqual(TEXT("The default object is not asked"), URuntimeEditCoreTestObject::ResolveSubobjectCalls, 0);
		});
	});

	Describe(TEXT("FindAuthority and Submit"), [this]()
	{
		BeforeEach([this]()
		{
			CreateWorlds();
			Requester.PlayerController = MakePlayer(*World);
		});

		AfterEach([this]()
		{
			ReleaseWorlds();
		});

		It(TEXT("find nothing, and refuse with no_authority, when no provider answers"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FScopedCompletionRecorder Completions;

			TestNull(TEXT("No authority"), FindAuthority(*World));

			const TSharedRef<FResultFuture> Future = Submit(*World, MakeProbeBatch(), Requester);
			TestTrue(TEXT("Complete"), Future->IsComplete());
			TestTrue(TEXT("Refused"), Future->GetResult().IsRefused());
			TestTrue(TEXT("Batch id assigned"), Future->GetResult().BatchId.IsValid());
			if (TestEqual(TEXT("One refusal"), Future->GetResult().Refusals.Num(), 1))
			{
				TestEqual(TEXT("Reason"), Future->GetResult().Refusals[0].Reason, Reasons::NoAuthority);
			}
			TestEqual(TEXT("Announced once"), Completions.Count, 1);
		});

		It(TEXT("ask every provider until one runs the world"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority WorldAuthority;
			FFakeAuthority OtherWorldAuthority;
			FFakeProvider WorldProvider;
			WorldProvider.ServedWorld = World.Get();
			WorldProvider.Authority = &WorldAuthority;
			FFakeProvider OtherWorldProvider;
			OtherWorldProvider.ServedWorld = OtherWorld.Get();
			OtherWorldProvider.Authority = &OtherWorldAuthority;

			const FAuthorityProviderRegistration OtherWorldRegistration(OtherWorldProvider);
			{
				const FAuthorityProviderRegistration WorldRegistration(WorldProvider);

				// Whichever provider is asked first, it answers for one of the two worlds only, so one of these looks past it.
				TestTrue(TEXT("This world's authority"), FindAuthority(*World) == &WorldAuthority);
				TestTrue(TEXT("The other world's authority"), FindAuthority(*OtherWorld) == &OtherWorldAuthority);
			}
			TestNull(TEXT("Gone once its registration is"), FindAuthority(*World));
			TestTrue(TEXT("The other one stays"), FindAuthority(*OtherWorld) == &OtherWorldAuthority);
		});

		It(TEXT("refuse a requester whose origin is unset before any authority sees it, and announce it"), [this]()
		{
			AddExpectedError(TEXT("names no requester origin"), EAutomationExpectedErrorFlags::Contains, 1);
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FScopedCompletionRecorder Completions;

			const TSharedRef<FResultFuture> Future = Submit(*World, MakeProbeBatch(), FRuntimeEditRequester());

			TestEqual(TEXT("Nothing reached the authority"), Authority.Batches.Num(), 0);
			TestTrue(TEXT("Refused"), Future->GetResult().IsRefused());
			if (TestEqual(TEXT("One refusal"), Future->GetResult().Refusals.Num(), 1))
			{
				TestEqual(TEXT("Reason"), Future->GetResult().Refusals[0].Reason, Reasons::UnsetOrigin);
			}
			TestEqual(TEXT("Announced once"), Completions.Count, 1);
		});

		It(TEXT("refuse an empty, too large or ambiguous batch before any authority sees it, with every reason found, and announce it"), [this]()
		{
			AddExpectedError(TEXT("names no requester origin"), EAutomationExpectedErrorFlags::Contains, 1);
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FScopedCompletionRecorder Completions;

			TestEqual(TEXT("Empty"), JoinReasons(Submit(*World, FRuntimeEditBatch(), Requester)->GetResult()), FString(TEXT("empty_batch")));
			TestEqual(TEXT("Too many edits"), JoinReasons(Submit(*World, MakeProbeBatch(MaxEditsPerBatch + 1), Requester)->GetResult()), FString(TEXT("batch_too_large")));
			TestEqual(TEXT("Too many targets over its edits, each edit under the limit"), JoinReasons(Submit(*World, MakeProbeBatch(2, MaxTargetsPerBatch / 2 + 1), Requester)->GetResult()), FString(TEXT("batch_too_large")));
			TestEqual(TEXT("Every reason found"), JoinReasons(Submit(*World, FRuntimeEditBatch(), FRuntimeEditRequester())->GetResult()), FString(TEXT("unset_origin, empty_batch")));
			FRuntimeEditBatch SharedId = MakeProbeBatch(2);
			SharedId.Edits[0].EditId = FGuid::NewGuid();
			SharedId.Edits[1].EditId = SharedId.Edits[0].EditId;
			TestEqual(TEXT("Two edits sharing an id"), JoinReasons(Submit(*World, MoveTemp(SharedId), Requester)->GetResult()), FString(TEXT("duplicate_edit_id")));
			FRuntimeEditBatch TooManySharingAnId = MakeProbeBatch(MaxEditsPerBatch + 1);
			TooManySharingAnId.Edits[0].EditId = FGuid::NewGuid();
			TooManySharingAnId.Edits[1].EditId = TooManySharingAnId.Edits[0].EditId;
			TestEqual(TEXT("Too many edits, two sharing an id"), JoinReasons(Submit(*World, MoveTemp(TooManySharingAnId), Requester)->GetResult()), FString(TEXT("batch_too_large, duplicate_edit_id")));
			TestEqual(TEXT("Nothing reached the authority"), Authority.Batches.Num(), 0);
			TestEqual(TEXT("Each announced"), Completions.Count, 6);

			FRuntimeEditBatch AtTheLimits = MakeProbeBatch(MaxEditsPerBatch);
			AtTheLimits.Edits[0].Targets.Init(MakeProbeTarget(), MaxTargetsPerBatch);
			TestTrue(TEXT("At the limits"), Submit(*World, MoveTemp(AtTheLimits), Requester)->GetResult().IsAccepted());
			TestEqual(TEXT("It reached the authority"), Authority.Batches.Num(), 1);
		});

		It(TEXT("hand the authority the batch with its ids and the requester, and announce the result before returning"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FScopedCompletionRecorder Completions;

			const TSharedRef<FResultFuture> Future = Submit(*World, MakeProbeBatch(), Requester);

			if (!TestEqual(TEXT("One batch reached the authority"), Authority.Batches.Num(), 1))
			{
				return;
			}
			const FRuntimeEditBatch& Received = Authority.Batches[0];
			TestTrue(TEXT("Batch id assigned"), Received.BatchId.IsValid());
			TestTrue(TEXT("Edit id assigned"), Received.Edits.Num() == 1 && Received.Edits[0].EditId.IsValid());
			TestEqual(TEXT("Requester origin"), Authority.Requesters[0].Origin, ERuntimeEditOrigin::PlayerConnection);
			TestTrue(TEXT("Requested by an AI"), Authority.Requesters[0].bRequestedByAI);
			TestTrue(TEXT("Requester approval"), Authority.Requesters[0].bApprovedByRequester);
			TestTrue(TEXT("The authority's future"), Authority.LastPromise.IsSet() && Authority.LastPromise->GetFuture() == Future);

			TestTrue(TEXT("Accepted"), Future->GetResult().IsAccepted());
			TestEqual(TEXT("Announced once"), Completions.Count, 1);
			TestTrue(TEXT("Announced for the world"), Completions.LastWorld == World.Get());
			TestTrue(TEXT("Announced with the requester"), Completions.LastRequester.bRequestedByAI);
			TestEqual(TEXT("Announced with the result"), Completions.LastResult.BatchId, Received.BatchId);
		});

		It(TEXT("announce a late result once, when it completes"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			Authority.Verdict = ERuntimeEditStatus::Pending;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FScopedCompletionRecorder Completions;

			const TSharedRef<FResultFuture> Future = Submit(*World, MakeProbeBatch(), Requester);
			TestFalse(TEXT("Still pending"), Future->IsComplete());
			TestEqual(TEXT("Not announced yet"), Completions.Count, 0);
			if (!TestTrue(TEXT("The authority kept its promise"), Authority.LastPromise.IsSet()))
			{
				return;
			}

			Authority.LastPromise->Complete(MakeResult(ERuntimeEditStatus::Refused));
			TestEqual(TEXT("Announced once"), Completions.Count, 1);
			TestTrue(TEXT("Announced as refused"), Completions.LastResult.IsRefused());
		});

		It(TEXT("keep two requesters' pending batches apart, whatever order they complete in"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			Authority.Verdict = ERuntimeEditStatus::Pending;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FScopedCompletionRecorder Completions;
			FRuntimeEditRequester OtherRequester;
			OtherRequester.Origin = ERuntimeEditOrigin::PlayerConnection;
			OtherRequester.PlayerController = MakePlayer(*World);

			const TSharedRef<FResultFuture> First = Submit(*World, MakeProbeBatch(), Requester);
			const TSharedRef<FResultFuture> Second = Submit(*World, MakeProbeBatch(), OtherRequester);
			if (!TestEqual(TEXT("Both pending at the authority"), Authority.Promises.Num(), 2))
			{
				return;
			}
			TestEqual(TEXT("Not announced yet"), Completions.Count, 0);

			Authority.Promises[1].Complete(MakeResult(ERuntimeEditStatus::Refused));
			Authority.Promises[0].Complete(MakeResult(ERuntimeEditStatus::Accepted));

			TestTrue(TEXT("First accepted"), First->GetResult().IsAccepted());
			TestEqual(TEXT("First keeps its id"), First->GetResult().BatchId, Authority.Batches[0].BatchId);
			TestTrue(TEXT("Second refused"), Second->GetResult().IsRefused());
			TestEqual(TEXT("Second keeps its id"), Second->GetResult().BatchId, Authority.Batches[1].BatchId);
			if (TestEqual(TEXT("Each announced once"), Completions.Results.Num(), 2))
			{
				TestEqual(TEXT("The second announced first"), Completions.Results[0].BatchId, Authority.Batches[1].BatchId);
				TestFalse(TEXT("With its own requester"), Completions.Requesters[0].bRequestedByAI);
				TestEqual(TEXT("The first announced last"), Completions.Results[1].BatchId, Authority.Batches[0].BatchId);
				TestTrue(TEXT("With its own requester too"), Completions.Requesters[1].bRequestedByAI);
			}
		});

		It(TEXT("hand over and announce once a batch that a listener submits while another batch is announced"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FScopedCompletionRecorder Completions;

			// Set before submitting: the follow-up is announced, to this listener too, before its Submit returns.
			bool bSubmitted = false;
			TSharedPtr<FResultFuture> FollowUp;
			const FDelegateHandle Listener = OnBatchCompleted().AddLambda([&bSubmitted, &FollowUp](UWorld& CompletedWorld, const FRuntimeEditRequester&, const FRuntimeEditResult&)
			{
				if (!bSubmitted)
				{
					bSubmitted = true;
					FRuntimeEditRequester SystemRequester;
					SystemRequester.Origin = ERuntimeEditOrigin::System;
					FollowUp = Submit(CompletedWorld, MakeProbeBatch(), SystemRequester);
				}
			});
			const TSharedRef<FResultFuture> Future = Submit(*World, MakeProbeBatch(), Requester);
			OnBatchCompleted().Remove(Listener);

			TestTrue(TEXT("Accepted"), Future->GetResult().IsAccepted());
			TestTrue(TEXT("Follow-up accepted"), FollowUp.IsValid() && FollowUp->GetResult().IsAccepted());
			TestEqual(TEXT("Both reached the authority"), Authority.Batches.Num(), 2);
			// The newest listener is called first, so this one submits before the recorder hears of the first batch.
			if (TestEqual(TEXT("Each announced once"), Completions.Results.Num(), 2))
			{
				TestEqual(TEXT("The follow-up announced from inside the first announcement"), Completions.Requesters[0].Origin, ERuntimeEditOrigin::System);
				TestEqual(TEXT("The first announced once it returned"), Completions.Requesters[1].Origin, ERuntimeEditOrigin::PlayerConnection);
			}
		});

		It(TEXT("not announce a late result once the world is gone"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			Authority.Verdict = ERuntimeEditStatus::Pending;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FScopedCompletionRecorder Completions;

			const TSharedRef<FResultFuture> Future = Submit(*World, MakeProbeBatch(), Requester);
			if (!TestTrue(TEXT("The authority kept its promise"), Authority.LastPromise.IsSet()))
			{
				return;
			}

			// A weak pointer to a garbage object reads null, as it does once the world is collected.
			World->MarkAsGarbage();
			Authority.LastPromise->Complete(MakeResult(ERuntimeEditStatus::Accepted));

			TestTrue(TEXT("Complete"), Future->IsComplete());
			TestEqual(TEXT("Not announced"), Completions.Count, 0);
		});

		It(TEXT("refuse a player requester naming no player, a system requester naming one, and any requester whose player left the world, before any authority sees it"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);

			FRuntimeEditRequester NoPlayer = Requester;
			NoPlayer.PlayerController = nullptr;
			FRuntimeEditRequester InOtherWorld = Requester;
			InOtherWorld.PlayerController = MakePlayer(*OtherWorld);
			APlayerController* Leaving = MakePlayer(*World);
			FRuntimeEditRequester Left = Requester;
			Left.PlayerController = Leaving;
			FRuntimeEditRequester EditorWhosePlayerLeft = Left;
			EditorWhosePlayerLeft.Origin = ERuntimeEditOrigin::EditorConnection;
			// A weak pointer to a garbage object reads null, as it does once the player is gone.
			Leaving->MarkAsGarbage();

			TestEqual(TEXT("No player"), JoinReasons(Submit(*World, MakeProbeBatch(), NoPlayer)->GetResult()), FString(TEXT("no_requester")));
			TestEqual(TEXT("In another world"), JoinReasons(Submit(*World, MakeProbeBatch(), InOtherWorld)->GetResult()), FString(TEXT("no_requester")));
			TestEqual(TEXT("Left"), JoinReasons(Submit(*World, MakeProbeBatch(), Left)->GetResult()), FString(TEXT("no_requester")));
			TestEqual(TEXT("An editor whose player left"), JoinReasons(Submit(*World, MakeProbeBatch(), EditorWhosePlayerLeft)->GetResult()), FString(TEXT("no_requester")));
			FRuntimeEditRequester SystemWithPlayer;
			SystemWithPlayer.Origin = ERuntimeEditOrigin::System;
			SystemWithPlayer.PlayerController = MakePlayer(*World);
			TestEqual(TEXT("A system requester that names a player"), JoinReasons(Submit(*World, MakeProbeBatch(), SystemWithPlayer)->GetResult()), FString(TEXT("unsupported_origin")));
			TestEqual(TEXT("Nothing reached the authority"), Authority.Batches.Num(), 0);
		});

		It(TEXT("hand over an editor or a system requester that names no player"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);

			FRuntimeEditRequester EditorRequester;
			EditorRequester.Origin = ERuntimeEditOrigin::EditorConnection;
			EditorRequester.AccountableId = TEXT("RuntimeEditTest.EditorUser");
			FRuntimeEditRequester SystemRequester;
			SystemRequester.Origin = ERuntimeEditOrigin::System;

			TestTrue(TEXT("Editor"), Submit(*World, MakeProbeBatch(), EditorRequester)->GetResult().IsAccepted());
			TestTrue(TEXT("System"), Submit(*World, MakeProbeBatch(), SystemRequester)->GetResult().IsAccepted());
			TestEqual(TEXT("Both reached the authority"), Authority.Batches.Num(), 2);
		});

		It(TEXT("log a refused batch with its requester and every reason"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FScopedLogCapture Captured(FName("LogRuntimeEdit"));
			FRuntimeEditRequester SystemRequester;
			SystemRequester.Origin = ERuntimeEditOrigin::System;
			SystemRequester.AccountableId = TEXT("RuntimeEditTest.Logged");

			TestTrue(TEXT("Refused"), Submit(*World, MakeProbeBatch(), SystemRequester)->GetResult().IsRefused());
			TestTrue(TEXT("Logged with its requester and reason"), Captured.HasLineContaining(TEXT("from 'RuntimeEditTest.Logged' (System) refused: no_authority: Nothing can apply edits in this world.")));

			APlayerController* LoggedPlayer = MakePlayer(*World);
			FRuntimeEditRequester PlayerRequester = Requester;
			PlayerRequester.PlayerController = LoggedPlayer;
			PlayerRequester.AccountableId = TEXT("RuntimeEditTest.PlayerId");
			TestTrue(TEXT("A player's batch refused too"), Submit(*World, MakeProbeBatch(), PlayerRequester)->GetResult().IsRefused());
			TestTrue(TEXT("Logged with the player and their accountable id"), Captured.HasLineContaining(*FString::Printf(TEXT("from '%s', 'RuntimeEditTest.PlayerId' (PlayerConnection, by AI) refused"), *LoggedPlayer->GetName())));
		});

		It(TEXT("lose a provider registered twice once the first of its registrations goes, as the feature list holds it once"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;

			const FAuthorityProviderRegistration First(Provider);
			{
				const FAuthorityProviderRegistration Second(Provider);
				TestTrue(TEXT("Found while both live"), FindAuthority(*World) == &Authority);
			}
			TestNull(TEXT("Gone with the first registration to go"), FindAuthority(*World));
		});
	});

	Describe(TEXT("Check"), [this]()
	{
		BeforeEach([this]()
		{
			CreateWorlds();
			Requester.PlayerController = MakePlayer(*World);
		});

		AfterEach([this]()
		{
			ReleaseWorlds();
		});

		It(TEXT("refuses what Submit refuses before any authority, with no_authority when none runs the world, and tells no listener"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FScopedCompletionRecorder Completions;

			TestEqual(TEXT("No authority"), JoinReasons(UE::RuntimeEdit::Check(*World, MakeProbeBatch(), Requester)), FString(TEXT("no_authority")));

			FFakeAuthority Authority;
			Authority.bChecks = true;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FRuntimeEditRequester NoPlayer = Requester;
			NoPlayer.PlayerController = nullptr;

			TestEqual(TEXT("Empty"), JoinReasons(UE::RuntimeEdit::Check(*World, FRuntimeEditBatch(), Requester)), FString(TEXT("empty_batch")));
			TestEqual(TEXT("No player"), JoinReasons(UE::RuntimeEdit::Check(*World, MakeProbeBatch(), NoPlayer)), FString(TEXT("no_requester")));
			TestEqual(TEXT("No origin, with no error logged"), JoinReasons(UE::RuntimeEdit::Check(*World, MakeProbeBatch(), FRuntimeEditRequester())), FString(TEXT("unset_origin")));
			TestEqual(TEXT("The authority was not asked"), Authority.CheckCalls, 0);
			TestEqual(TEXT("No listener told"), Completions.Count, 0);
		});

		It(TEXT("asks the authority, which refuses with unavailable unless it can check without applying"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);

			const FRuntimeEditResult Result = UE::RuntimeEdit::Check(*World, MakeProbeBatch(), Requester);

			TestEqual(TEXT("Reason"), JoinReasons(Result), FString(TEXT("unavailable")));
			TestEqual(TEXT("Asked once"), Authority.CheckCalls, 1);
			TestEqual(TEXT("Nothing submitted"), Authority.Batches.Num(), 0);
		});

		It(TEXT("accepts with no outcome what the authority finds nothing against, gives its refusals otherwise, and applies nothing"), [this]()
		{
			const FScopedNoOtherProviders NoOtherProviders;
			FFakeAuthority Authority;
			Authority.bChecks = true;
			FFakeProvider Provider;
			Provider.ServedWorld = World.Get();
			Provider.Authority = &Authority;
			const FAuthorityProviderRegistration Registration(Provider);
			FScopedCompletionRecorder Completions;

			const FRuntimeEditResult Accepted = UE::RuntimeEdit::Check(*World, MakeProbeBatch(), Requester);
			TestTrue(TEXT("Accepted"), Accepted.IsAccepted());
			TestTrue(TEXT("Batch id assigned"), Accepted.BatchId.IsValid());
			TestEqual(TEXT("No outcome"), Accepted.Outcomes.Num(), 0);

			Authority.CheckRefusals.Add(MakeRefusal(Reasons::Locked, TEXT("'Probe' is being edited by someone else.")));
			TestEqual(TEXT("The authority's reason"), JoinReasons(UE::RuntimeEdit::Check(*World, MakeProbeBatch(), Requester)), FString(TEXT("locked")));
			TestEqual(TEXT("Nothing submitted"), Authority.Batches.Num(), 0);
			TestEqual(TEXT("No listener told"), Completions.Count, 0);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
