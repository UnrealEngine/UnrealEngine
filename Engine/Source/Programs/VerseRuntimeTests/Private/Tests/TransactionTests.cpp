// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHelpers.h"
#include "VerseRuntimeTests.h"
#include "VerseStm.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"
#include "VerseVM/VVMCollectionCycleRequest.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMFrame.h"
#include "VerseVM/VVMRational.h"
#include "VerseVM/VVMReturnSlot.h"
#include "VerseVM/VVMTaskNativeHook.h"
#include "VerseVM/VVMTransaction.h"
#include "VerseVM/VVMUniqueString.h"
#include "VerseVM/VVMValue.h"
#include "VerseVM/VVMWriteBarrier.h"

ULANG_THIRD_PARTY_INCLUDES_START
#include "Misc/AutomationTest.h"
ULANG_THIRD_PARTY_INCLUDES_END

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

BEGIN_DEFINE_SPEC(FVerseVMTransactionTestFixture,
	"VerseVMTransactionTests",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseVMTransactionTestFixture)

void FVerseVMTransactionTestFixture::Define()
{
	using namespace Verse;
	auto RunInContext = [](auto&& Func) {
		Verse::WithRunningContextAndFrankenGC(Func);
	};

	auto RunTransaction = [](FRunningContext Context, auto&& Func) {
		if (AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
		{
			AutoRTFM::TransactThenOpen([&] {
				FTransaction Tx;
				Tx.Start(Context);
				Func(Tx);
			});
		}
		else
		{
			FTransaction Tx;
			Tx.Start(Context);
			Func(Tx);
		}
	};

	It("Commits and aborts raw 1/2/4/8-byte transactional writes", [this, RunInContext, RunTransaction]() {
		RunInContext([&](FRunningContext Context) {
			uint8 Val1 = 0x11;
			uint16 Val2 = 0x2222;
			uint32 Val4 = 0x44444444u;
			uint64 Val8 = 0x8888888888888888ull;

			// Abort restores all sizes, including repeated writes to the same field.
			RunTransaction(Context, [&](FTransaction& Tx) {
				Context.WriteTransactionally(Val1, uint8(0xAA));
				Context.WriteTransactionally(Val1, uint8(0xBB));
				Context.WriteTransactionally(Val2, uint16(0x9999));
				Context.WriteTransactionally(Val4, uint32(0x12345678u));
				Context.WriteTransactionally(Val8, uint64(0xCAFEBABEDEADBEEFull));
				Tx.Abort(Context);
			});

			TestEqual(TEXT("1-byte value reverted"), Val1, uint8(0x11));
			TestEqual(TEXT("2-byte value reverted"), Val2, uint16(0x2222));
			TestEqual(TEXT("4-byte value reverted"), Val4, uint32(0x44444444u));
			TestEqual(TEXT("8-byte value reverted"), Val8, uint64(0x8888888888888888ull));

			// Commit preserves new values.
			RunTransaction(Context, [&](FTransaction& Tx) {
				Context.WriteTransactionally(Val1, uint8(0xCC));
				Context.WriteTransactionally(Val2, uint16(0x7777));
				Context.WriteTransactionally(Val4, uint32(0xDEADBEEFu));
				Context.WriteTransactionally(Val8, uint64(0x1122334455667788ull));
				Tx.Commit(Context);
			});

			TestEqual(TEXT("1-byte value committed"), Val1, uint8(0xCC));
			TestEqual(TEXT("2-byte value committed"), Val2, uint16(0x7777));
			TestEqual(TEXT("4-byte value committed"), Val4, uint32(0xDEADBEEFu));
			TestEqual(TEXT("8-byte value committed"), Val8, uint64(0x1122334455667788ull));
		});
	});

	It("Handles write log growth past inline capacity", [this, RunInContext, RunTransaction]() {
		RunInContext([&](FRunningContext Context) {
			constexpr int32 Count = 64;
			int64 Values[Count];
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Values[Index] = Index;
			}

			RunTransaction(Context, [&](FTransaction& Tx) {
				for (int32 Index = 0; Index < Count; ++Index)
				{
					Context.WriteTransactionally(Values[Index], int64(Index + 1000));
					Context.WriteTransactionally(Values[Index], int64(Index + 2000));
				}
				Tx.Abort(Context);
			});

			for (int32 Index = 0; Index < Count; ++Index)
			{
				TestEqual(TEXT("Grown log entry reverted"), Values[Index], int64(Index));
			}
		});
	});

	It("Preserves nested transaction snapshots across commit and abort", [this, RunInContext, RunTransaction]() {
		RunInContext([&](FRunningContext Context) {
			int64 X = 1;
			int64 Y = 10;

			// Inner aborts, outer commits: outer's write survives, inner's write reverts.
			RunTransaction(Context, [&](FTransaction& Outer) {
				Context.WriteTransactionally(X, int64(2));
				FTransaction Inner;
				Inner.Start(Context);
				Context.WriteTransactionally(X, int64(3));
				Context.WriteTransactionally(Y, int64(20));
				Inner.Abort(Context);

				TestEqual(TEXT("Inner abort restores outer write"), X, int64(2));
				TestEqual(TEXT("Inner abort restores untouched outer field"), Y, int64(10));
				Outer.Commit(Context);
			});

			TestEqual(TEXT("Outer commit keeps outer write"), X, int64(2));
			TestEqual(TEXT("Outer commit keeps reverted inner field"), Y, int64(10));

			// Inner commits into outer, then outer aborts: both X and Y revert to pre-outer values.
			X = 1;
			Y = 10;
			int64 Z = 100;
			RunTransaction(Context, [&](FTransaction& Outer) {
				Context.WriteTransactionally(X, int64(2));
				FTransaction Middle;
				Middle.Start(Context);
				Context.WriteTransactionally(X, int64(3));
				Context.WriteTransactionally(Y, int64(20));
				{
					FTransaction Inner;
					Inner.Start(Context);
					Context.WriteTransactionally(X, int64(4));
					Context.WriteTransactionally(Z, int64(300));
					Inner.Commit(Context);
				}
				Middle.Commit(Context);
				Outer.Abort(Context);
			});

			TestEqual(TEXT("Outer abort reverts doubly-overwritten X to pre-outer"), X, int64(1));
			TestEqual(TEXT("Outer abort reverts middle-introduced Y"), Y, int64(10));
			TestEqual(TEXT("Outer abort reverts inner-introduced Z"), Z, int64(100));
		});
	});

	It("Rolls back TWriteBarrier slots (VValue, VCell*, TAux) and VFramePtr", [this, RunInContext, RunTransaction]() {
		RunInContext([&](FRunningContext Context) {
			VUniqueString& StrA = VUniqueString::New(Context, "Alpha");
			VUniqueString& StrB = VUniqueString::New(Context, "Beta");
			TAux<void> AuxA(FAllocationContext(Context).AllocateAuxCell(16));
			TAux<void> AuxB(FAllocationContext(Context).AllocateAuxCell(16));

			TWriteBarrier<VValue> ValSlot(Context, VValue(StrA));
			TWriteBarrier<VUniqueString> CellSlot(Context, &StrA);
			TWriteBarrier<TAux<void>> AuxSlot(Context, AuxA);
			VFramePtr FrameSlot(Context, VHeapFrame::GlobalEmptyFrame.Get());

			RunTransaction(Context, [&](FTransaction& Tx) {
				ValSlot.SetTransactionally(Context, VValue(StrB));
				CellSlot.SetTransactionally(Context, &StrB);
				AuxSlot.SetTransactionally(Context, AuxB);
				FrameSlot.SetTransactionally(Context, nullptr);
				Tx.Abort(Context);
			});

			TestTrue(TEXT("VValue barrier restored"), ValSlot.Get() == VValue(StrA));
			TestTrue(TEXT("VCell* barrier restored"), CellSlot.Get() == &StrA);
			TestTrue(TEXT("TAux barrier restored"), AuxSlot.Get().GetPtr() == AuxA.GetPtr());
			TestTrue(TEXT("VFramePtr restored"), FrameSlot.Get() == VHeapFrame::GlobalEmptyFrame.Get());
		});
	});

	It("Orders OnCommit FIFO and OnAbort LIFO across nested transactions", [this, RunInContext, RunTransaction]() {
		RunInContext([&](FRunningContext Context) {
			TArray<int32> CommitOrder;
			TArray<int32> AbortOrder;

			// Nested commit merges OnCommit FIFO and drops OnAbort on root commit.
			RunTransaction(Context, [&](FTransaction& Outer) {
				Context.OnCommit([&]() { CommitOrder.Add(1); });
				Context.OnAbort([&]() { AbortOrder.Add(1); });
				{
					FTransaction Inner;
					Inner.Start(Context);
					Context.OnCommit([&]() { CommitOrder.Add(2); });
					Context.OnAbort([&]() { AbortOrder.Add(2); });
					Inner.Commit(Context);
				}
				TestEqual(TEXT("Nested commit does not run OnCommit yet"), CommitOrder.Num(), 0);
				Context.OnCommit([&]() { CommitOrder.Add(3); });
				Context.OnAbort([&]() { AbortOrder.Add(3); });
				Outer.Commit(Context);
			});

			if (TestEqual(TEXT("Commit count"), CommitOrder.Num(), 3))
			{
				TestEqual(TEXT("Commit[0]"), CommitOrder[0], 1);
				TestEqual(TEXT("Commit[1]"), CommitOrder[1], 2);
				TestEqual(TEXT("Commit[2]"), CommitOrder[2], 3);
			}
			TestEqual(TEXT("No abort callbacks on commit"), AbortOrder.Num(), 0);

			// Nested commit then outer abort runs OnAbort LIFO and drops OnCommit.
			CommitOrder.Reset();
			AbortOrder.Reset();
			RunTransaction(Context, [&](FTransaction& Outer) {
				Context.OnCommit([&]() { CommitOrder.Add(10); });
				Context.OnAbort([&]() { AbortOrder.Add(10); });
				{
					FTransaction Inner;
					Inner.Start(Context);
					Context.OnCommit([&]() { CommitOrder.Add(20); });
					Context.OnAbort([&]() { AbortOrder.Add(20); });
					Inner.Commit(Context);
				}
				Context.OnCommit([&]() { CommitOrder.Add(30); });
				Context.OnAbort([&]() { AbortOrder.Add(30); });
				Outer.Abort(Context);
			});

			TestEqual(TEXT("No commit callbacks on abort"), CommitOrder.Num(), 0);
			if (TestEqual(TEXT("Abort count"), AbortOrder.Num(), 3))
			{
				TestEqual(TEXT("Abort[0] LIFO"), AbortOrder[0], 30);
				TestEqual(TEXT("Abort[1] LIFO"), AbortOrder[1], 20);
				TestEqual(TEXT("Abort[2] LIFO"), AbortOrder[2], 10);
			}
		});
	});

	It("Destroys OnCommit captures and reverts writes before running OnAbort", [this, RunInContext, RunTransaction]() {
		RunInContext([&](FRunningContext Context) {
			int64 Value = 7;
			TArray<FString> Events;

			struct FDestructorProbe
			{
				TArray<FString>* Events;
				explicit FDestructorProbe(TArray<FString>* InEvents)
					: Events(InEvents)
				{
				}
				~FDestructorProbe()
				{
					if (Events)
					{
						Events->Add(TEXT("CommitCaptureDestroyed"));
					}
				}
			};
			TSharedPtr<FDestructorProbe> Probe = MakeShared<FDestructorProbe>(&Events);

			RunTransaction(Context, [&](FTransaction& Tx) {
				Context.WriteTransactionally(Value, int64(99));
				Context.OnCommit([Probe]() {});
				Probe.Reset();
				Context.OnAbort([&]() {
					TestEqual(TEXT("Write already reverted before OnAbort"), Value, int64(7));
					Events.Add(TEXT("OnAbortRan"));
				});
				Tx.Abort(Context);
			});

			if (TestEqual(TEXT("Event count"), Events.Num(), 2))
			{
				TestEqual(TEXT("Commit capture destroyed first"), Events[0], FString(TEXT("CommitCaptureDestroyed")));
				TestEqual(TEXT("OnAbort ran second"), Events[1], FString(TEXT("OnAbortRan")));
			}
		});
	});

	It("Supports reentrant OnCommit registration and non-transactional fallbacks", [this, RunInContext, RunTransaction]() {
		RunInContext([&](FRunningContext Context) {
			TestFalse(TEXT("Outside transaction"), Context.IsTransactional());

			int64 Value = 1;
			Context.WriteTransactionally(Value, int64(2));
			TestEqual(TEXT("Non-transactional write applies directly"), Value, int64(2));

			int32 ImmediateCommits = 0;
			int32 NonTxAborts = 0;
			Context.OnCommit([&]() { ++ImmediateCommits; });
			Context.OnAbort([&]() { ++NonTxAborts; });
			TestEqual(TEXT("Non-transactional OnCommit runs immediately"), ImmediateCommits, 1);
			TestEqual(TEXT("Non-transactional OnAbort is a no-op"), NonTxAborts, 0);

			int32 ReentrantRan = 0;
			RunTransaction(Context, [&](FTransaction& Tx) {
				Context.OnCommit([&]() {
					Context.OnCommit([&]() { ++ReentrantRan; });
				});
				Tx.Commit(Context);
			});
			TestEqual(TEXT("Reentrant OnCommit ran"), ReentrantRan, 1);
		});
	});

	It("Bridges Verse::Stm::OnCommit, OnRollback, StmActive, and IsStmEmpty to FTransaction", [this, RunInContext, RunTransaction]() {
		if (AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
		{
			return;
		}
		RunInContext([&](FRunningContext Context) {
			TestFalse(TEXT("StmActive false outside transaction"), Verse::Stm::StmActive());
			TestTrue(TEXT("IsStmEmpty true outside transaction"), Verse::Stm::IsStmEmpty());

			int32 OutsideCommits = 0;
			int32 OutsideRollbacks = 0;
			Verse::Stm::OnCommit([&]() { ++OutsideCommits; });
			Verse::Stm::OnRollback([&]() { ++OutsideRollbacks; });
			TestEqual(TEXT("Outside Stm::OnCommit runs immediately"), OutsideCommits, 1);
			TestEqual(TEXT("Outside Stm::OnRollback is a no-op"), OutsideRollbacks, 0);

			// Commit interleaves Stm::OnCommit and Context.OnCommit FIFO across nesting.
			TArray<int32> CommitOrder;
			TArray<int32> RollbackOrder;
			RunTransaction(Context, [&](FTransaction& Outer) {
				TestTrue(TEXT("StmActive true inside transaction"), Verse::Stm::StmActive());
				TestFalse(TEXT("IsStmEmpty false inside transaction"), Verse::Stm::IsStmEmpty());

				Context.OnCommit([&]() { CommitOrder.Add(1); });
				Verse::Stm::OnCommit([&]() { CommitOrder.Add(2); });
				Verse::Stm::OnRollback([&]() { RollbackOrder.Add(1); });
				{
					FTransaction Inner;
					Inner.Start(Context);
					Verse::Stm::OnCommit([&]() { CommitOrder.Add(3); });
					Inner.Commit(Context);
				}
				TestEqual(TEXT("Stm::OnCommit deferred until root commit"), CommitOrder.Num(), 0);
				Outer.Commit(Context);
			});

			TestFalse(TEXT("StmActive false after commit"), Verse::Stm::StmActive());
			TestTrue(TEXT("IsStmEmpty true after commit"), Verse::Stm::IsStmEmpty());
			if (TestEqual(TEXT("Interleaved commit count"), CommitOrder.Num(), 3))
			{
				TestEqual(TEXT("Commit[0]"), CommitOrder[0], 1);
				TestEqual(TEXT("Commit[1]"), CommitOrder[1], 2);
				TestEqual(TEXT("Commit[2]"), CommitOrder[2], 3);
			}
			TestEqual(TEXT("No rollbacks on commit"), RollbackOrder.Num(), 0);

			// Abort interleaves Stm::OnRollback and Context.OnAbort LIFO after VM write rollback.
			int64 Value = 5;
			CommitOrder.Reset();
			RollbackOrder.Reset();
			RunTransaction(Context, [&](FTransaction& Outer) {
				Context.WriteTransactionally(Value, int64(55));
				Context.OnAbort([&]() { RollbackOrder.Add(1); });
				Verse::Stm::OnRollback([&]() {
					TestEqual(TEXT("VM write reverted before Stm::OnRollback"), Value, int64(5));
					RollbackOrder.Add(2);
				});
				Verse::Stm::OnCommit([&]() { CommitOrder.Add(99); });
				{
					FTransaction Inner;
					Inner.Start(Context);
					Verse::Stm::OnRollback([&]() { RollbackOrder.Add(3); });
					Inner.Commit(Context);
				}
				Outer.Abort(Context);
			});

			TestFalse(TEXT("StmActive false after abort"), Verse::Stm::StmActive());
			TestTrue(TEXT("IsStmEmpty true after abort"), Verse::Stm::IsStmEmpty());
			TestEqual(TEXT("No commits on abort"), CommitOrder.Num(), 0);
			if (TestEqual(TEXT("Interleaved rollback count"), RollbackOrder.Num(), 3))
			{
				TestEqual(TEXT("Rollback[0] LIFO"), RollbackOrder[0], 3);
				TestEqual(TEXT("Rollback[1] LIFO"), RollbackOrder[1], 2);
				TestEqual(TEXT("Rollback[2] LIFO"), RollbackOrder[2], 1);
			}
		});
	});

	It("Drains remaining child OnAbort callbacks before parent on reentrant abort", [this, RunInContext, RunTransaction]() {
		if (AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
		{
			return;
		}
		RunInContext([&](FRunningContext Context) {
			TArray<int32> Order;
			RunTransaction(Context, [&](FTransaction& Parent) {
				Context.OnAbort([&]() { Order.Add(1); });
				FTransaction Child;
				Child.Start(Context);
				Context.OnAbort([&]() { Order.Add(2); });
				Context.OnAbort([&]() {
					Order.Add(3);
					// Simulate a runtime error during child abort failing the whole tree post-order.
					Child.Abort(Context);
					Parent.Abort(Context);
				});
				Child.Abort(Context);
			});

			if (TestEqual(TEXT("Reentrant abort callback count"), Order.Num(), 3))
			{
				TestEqual(TEXT("Callback[0]"), Order[0], 3);
				TestEqual(TEXT("Callback[1] (remaining child before parent)"), Order[1], 2);
				TestEqual(TEXT("Callback[2] (parent after child)"), Order[2], 1);
			}
		});
	});

	It("Interleaves saved properties and OnAbort callbacks in LIFO order", [this, RunInContext, RunTransaction]() {
		if (AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
		{
			return;
		}
		RunInContext([&](FRunningContext Context) {
			FInt64Property Prop(FFieldVariant(), NAME_None);

			// Property save first, then OnAbort callback capturing intermediate value.
			int64 Value = 1;
			RunTransaction(Context, [&](FTransaction& Tx) {
				Tx.LogBeforeWrite(Context, &Prop, &Value);
				Value = 2;
				Context.OnAbort([&Value, Old = Value]() { Value = Old; });
				Value = 3;
				Tx.Abort(Context);
			});
			TestEqual(TEXT("Property save before OnAbort restores initial value"), Value, int64(1));

			// OnAbort callback first, then property save capturing intermediate value.
			Value = 10;
			RunTransaction(Context, [&](FTransaction& Tx) {
				Context.OnAbort([&Value, Old = Value]() { Value = Old; });
				Value = 20;
				Tx.LogBeforeWrite(Context, &Prop, &Value);
				Value = 30;
				Tx.Abort(Context);
			});
			TestEqual(TEXT("OnAbort before property save restores initial value"), Value, int64(10));
		});
	});

	It("Preserves VTaskNativeHook functor ownership across aborted transaction and GC", [this, RunInContext, RunTransaction]() {
		TSharedPtr<int32> Shared = MakeShared<int32>(42);
		TestEqual(TEXT("Initial refcount"), Shared.GetSharedReferenceCount(), 1);

		RunInContext([&](FRunningContext Context) {
			// Mirror TVerseCall::Defer: copy-construct the captured TSharedPtr in the closed,
			// then move it into VTaskNativeHook::New in the open.
			auto CreateHook = [] AUTORTFM_ENABLE(FAllocationContext AllocContext, TSharedPtr<int32> Copy) {
				AutoRTFM::Open([&] {
					VTaskNativeHook::New(AllocContext, [Copy = MoveTemp(Copy)] AUTORTFM_ENABLE(FAllocationContext, VTask*) {});
				});
			};

			RunTransaction(Context, [&](FTransaction& Tx) {
				FOpResult Result = Context.Close([&] { CreateHook(Context, Shared); });
				TestTrue(TEXT("Hook creation succeeded"), Result.IsReturn());
				TestEqual(TEXT("Refcount incremented during transaction"), Shared.GetSharedReferenceCount(), 2);
				Tx.Abort(Context);
			});
		});

		// Sweep DestructorSpace outside RunInContext so no stack reference keeps the hook alive.
		FIOContext::Create([](FIOContext IOContext) {
			FHeap::RequestFreshCollectionCycle().Wait(IOContext);
		}, EContextHeapRole::Mutator);
		TestEqual(TEXT("Refcount restored to 1 after abort and GC"), Shared.GetSharedReferenceCount(), 1);
	});

	It("Rolls back FReturnSlot when switching between RestValue and Value", [this, RunTransaction]() {
		struct FTestVisitor
		{
			bool bVisitedValue = false;
			VValue VisitedValue;

			void Visit(VRestValue&, const TCHAR*) {}
			void Visit(TWriteBarrier<VValue>& Value, const TCHAR*)
			{
				bVisitedValue = true;
				VisitedValue = Value.Get();
			}
		};

		auto CheckVisit = [&](FReturnSlot& Slot, bool bExpectValue, VValue ExpectedValue = VValue()) {
			FTestVisitor Visitor;
			Visit(Visitor, Slot);
			TestEqual(TEXT("Visit saw expected Kind"), Visitor.bVisitedValue, bExpectValue);
			if (bExpectValue)
			{
				TestTrue(TEXT("Visit saw expected VValue"), Visitor.VisitedValue == ExpectedValue);
			}
		};

		FRunningContext::Create([&](FRunningContext Context) {
			VRestValue StackRest(0);
			StackRest.Set(Context, VValue::FromInt32(123));
			VUniqueString& Str = VUniqueString::New(Context, "ReturnSlotValue");

			// RestValue -> Value -> Abort must restore Kind=RestValue so Visit never treats VRestValue* as a VValue.
			FReturnSlot RestToValue(Context, &StackRest);
			CheckVisit(RestToValue, /*bExpectValue*/ false);
			RunTransaction(Context, [&](FTransaction& Tx) {
				RestToValue.SetTransactionally(Context, VValue(Str));
				CheckVisit(RestToValue, /*bExpectValue*/ true, VValue(Str));
				Tx.Abort(Context);
			});
			CheckVisit(RestToValue, /*bExpectValue*/ false);
			TestTrue(TEXT("Restored RestValue"), RestToValue.Get(Context) == VValue::FromInt32(123));

			// Value -> RestValue -> Abort must restore Kind=Value and the original VValue.
			FReturnSlot ValueToRest(Context, VValue(Str));
			CheckVisit(ValueToRest, /*bExpectValue*/ true, VValue(Str));
			RunTransaction(Context, [&](FTransaction& Tx) {
				ValueToRest.SetTransactionally(Context, &StackRest);
				CheckVisit(ValueToRest, /*bExpectValue*/ false);
				Tx.Abort(Context);
			});
			CheckVisit(ValueToRest, /*bExpectValue*/ true, VValue(Str));
			TestTrue(TEXT("Restored Value"), ValueToRest.Get(Context) == VValue(Str));

			// RestValue -> Value -> RestValue -> Abort must unwind in LIFO order with valid Visit state at each step.
			FReturnSlot MultiSwitch(Context, &StackRest);
			RunTransaction(Context, [&](FTransaction& Tx) {
				MultiSwitch.SetTransactionally(Context, VValue(Str));
				CheckVisit(MultiSwitch, /*bExpectValue*/ true, VValue(Str));
				if (!Tx.IsAutoRTFMEnabled())
				{
					// Interleaved OnAbort runs after unwinding the second switch (back to Value) and before unwinding the first (back to RestValue).
					Context.OnAbort([&] {
						CheckVisit(MultiSwitch, /*bExpectValue*/ true, VValue(Str));
					});
				}
				MultiSwitch.SetTransactionally(Context, &StackRest);
				CheckVisit(MultiSwitch, /*bExpectValue*/ false);
				Tx.Abort(Context);
			});
			CheckVisit(MultiSwitch, /*bExpectValue*/ false);
			TestTrue(TEXT("Restored RestValue after multi-switch"), MultiSwitch.Get(Context) == VValue::FromInt32(123));
		});
	});

	It("Deduplicates repeated native property snapshots within and across nested transactions", [this, RunTransaction]() {
		FRunningContext::Create([&](FRunningContext Context) {
			FInt64Property Prop(FFieldVariant(), FName(TEXT("DedupProp")));
			Prop.SetElementSize(sizeof(int64));
			Prop.SetPropertyFlags(CPF_IsPlainOldData);

			int64 Value = 10;
			RunTransaction(Context, [&](FTransaction& Outer) {
				if (Outer.IsAutoRTFMEnabled())
				{
					Outer.Abort(Context);
					return;
				}
				Outer.LogBeforeWrite(Context, &Prop, &Value);
				Value = 20;
				Outer.LogBeforeWrite(Context, &Prop, &Value);
				Value = 30;
				TestEqual(TEXT("Single snapshot in outer transaction"), Outer.GetOrCreateLog().OnAbort.Num(), 1);

				RunTransaction(Context, [&](FTransaction& Inner) {
					Inner.LogBeforeWrite(Context, &Prop, &Value);
					Value = 40;
					Inner.LogBeforeWrite(Context, &Prop, &Value);
					Value = 50;
					TestEqual(TEXT("Single snapshot in inner transaction"), Inner.GetOrCreateLog().OnAbort.Num(), 1);
					Inner.Commit(Context);
				});

				TestEqual(TEXT("Deduped snapshot after inner commit"), Outer.GetOrCreateLog().OnAbort.Num(), 1);
				Outer.Abort(Context);
			});

			TestEqual(TEXT("Original value restored"), Value, int64(10));
		});
	});

	It("Distinguishes ordinary root transaction abort from runtime error in Close", [this]() {
		WithRunningContextAndFrankenGC([&](FRunningContext Context) {
			Context.EnterVM([&] {
				FOpResult FailResult = Context.Close([&]() -> FOpResult {
					AutoRTFM::Open([&] {
						Context.NativeFrame()->RootFailureContext()->Fail(Context);
					});
					return {FOpResult::Fail};
				});
				TestFalse(TEXT("Not unwinding on ordinary failure"), Context.IsUnwinding());
				TestEqual(TEXT("Close preserves Fail"), FailResult.Kind, FOpResult::Fail);
			});

			{
				FScopedRuntimeErrorRecorder Recorder{ERuntimeDiagnostic::ErrRuntime_Internal};
				Context.EnterVM([&] {
					FOpResult ErrorResult = Context.Close([&]() -> FOpResult {
						Verse::RaiseVerseRuntimeError(ERuntimeDiagnostic::ErrRuntime_Internal, FText::FromString(TEXT("Test")));
						return {FOpResult::Fail};
					});
					TestTrue(TEXT("Unwinding recorded on root transaction"), Context.IsUnwinding());
					TestEqual(TEXT("Close reports Error on runtime error"), ErrorResult.Kind, FOpResult::Error);
				});
			}
		});
	});
}

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
