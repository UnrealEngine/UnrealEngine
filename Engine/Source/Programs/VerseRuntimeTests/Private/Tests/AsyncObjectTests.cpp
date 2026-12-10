// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_VERSE_VM
#include "AutoRTFM.h"
#include "HAL/Thread.h"
#include "Misc/ITransaction.h"
#include "TestUtils/SolarisEmbeddedTestApi.h"
#include "Tests/VVMValuePrintingTestObject.h"
#include "UObject/Package.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "VNITestHelper.h"
#include "VerseRuntimeTests.h"
#include "VerseVM/VVMGlobalHeapPtr.h"
#include "VerseVM/VVMNativeFunction.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMVerseStruct.h"

// Named rather than anonymous so the using-directive cannot leak into other files in a unity build.
namespace VerseVMAsyncObjectTests
{
using namespace Verse;

// The field is UE_INTERNAL and programs are not engine modules, so the access needs the pragmas.
PRAGMA_DISABLE_INTERNAL_WARNINGS
bool& NoAsyncFlag()
{
	return FUObjectThreadContext::Get().bNoAsyncFlagOnNewObjects;
}
PRAGMA_ENABLE_INTERNAL_WARNINGS

// Acquire the GC guard before VM heap access, then set the flag inside it; both outlive Work and its transaction callbacks.
// Join the worker before running test GC.
AUTORTFM_DISABLE void RunObjectWorker(TFunctionRef<void(FRunningContext)> Work, bool bNoAsyncFlag = true)
{
	FThread Worker(TEXT("VerseAsyncObjectTest"), [&] {
		FRunningContext::Create([&](FRunningContext Context) {
			TOptional<FGCScopeGuard> GCGuard;
			Context.RelinquishAccess([&](FIOContext) { GCGuard.Emplace(); });
			TGuardValue<bool> NoAsync(NoAsyncFlag(), bNoAsyncFlag);
			Work(Context);
		});
	});
	Worker.Join();
}

// Clear Async by hand, as the embedder of an unflagged worker must, then collect.
AUTORTFM_DISABLE void ClearAsyncAndCollect(TConstArrayView<TWeakObjectPtr<UObject>> Objects)
{
	for (const TWeakObjectPtr<UObject>& Object : Objects)
	{
		if (UObject* LiveObject = Object.Get())
		{
			LiveObject->AtomicallyClearInternalFlags(EInternalObjectFlags::Async | EInternalObjectFlags_AsyncLoading);
		}
	}
	VerseRuntimeTestsCpp::CollectGarbageOutsideVM();
}

// An object a test created, and the flags it expects. Declared here because types local to the specs are AutoRTFM-disabled.
struct FCreatedObject
{
	const TCHAR* Scope;
	UObject* Object;
	bool bAsync;
	bool bLoading;
};

// Counts the objects that object creation saves to the undo buffer.
class FCountingTransaction final : public ITransaction
{
public:
	int32 NumSavedObjects = 0;

	virtual void BeginOperation() override {}
	virtual void EndOperation() override {}
	virtual void Finalize() override {}
	virtual void Apply() override {}
	virtual FTransactionContext GetContext() const override { return FTransactionContext(); }
	virtual bool IsTransient() const override { return false; }
	virtual bool ContainsPieObjects() const override { return false; }
	virtual void SaveArray(UObject*, FScriptArray*, int32, int32, int32, int32, uint32, STRUCT_DC, STRUCT_AR, STRUCT_DTOR) override {}
	virtual void SaveObject(UObject*) override { ++NumSavedObjects; }
	virtual void StoreUndo(UObject*, TUniquePtr<FChange>) override {}
	virtual void SetPrimaryObject(UObject*) override {}
	virtual void SnapshotObject(UObject*, TArrayView<const FProperty*>) override {}
	virtual bool ContainsObject(const UObject*) const override { return false; }
};
} // namespace VerseVMAsyncObjectTests

BEGIN_DEFINE_SPEC(FVerseVMAsyncObjectTestFixture, "VerseVMAsyncObjects",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseVMAsyncObjectTestFixture)

void FVerseVMAsyncObjectTestFixture::Define()
{
	using namespace Verse;
	using namespace VerseVMAsyncObjectTests;

	BeforeEach([] {
		FVNITestHelper::Begin();
		// Preload the native class and CDO on the game thread.
		UVMyClass::StaticClass()->GetDefaultObject();
		UVVMValuePrintingTestObject::StaticClass()->GetDefaultObject();
		UScriptStruct::StaticClass()->GetDefaultObject();
		UEnum::StaticClass()->GetDefaultObject();
		UVerseStruct::StaticClass()->GetDefaultObject();
		UVerseEnum::StaticClass()->GetDefaultObject();
		VerseRuntimeTestsCpp::ExitVMContext();
	});
	AfterEach([] {
		VerseRuntimeTestsCpp::EnterVMContext();
		FVNITestHelper::End();
	});

	for (int32 Case = 0; Case < 10; ++Case)
	{
		const int32 Mode = Case % 5;
		const bool bMetadata = Case >= 5;
		const TCHAR* Names[] = {
			TEXT("Commit publishes Verse references to objects created without Async"),
			TEXT("Outer abort leaves abandoned native Verse instances collectible"),
			TEXT("Nested abort leaves abandoned objects collectible"),
			TEXT("Cascading retry leaves the abandoned attempt collectible"),
			TEXT("Artificial nested retries leave every abandoned attempt collectible")};
		It(FString::Printf(TEXT("%s%s"), bMetadata ? TEXT("Metadata: ") : TEXT(""), Names[Mode]), [this, Mode, bMetadata] {
			if (Mode != 0 && !AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
			{
				return;
			}
			VerseRuntimeTestsCpp::FScopedRetryMode Retry(Mode == 4 ? AutoRTFM::ForTheRuntime::RetryNestedToo : AutoRTFM::ForTheRuntime::NoRetry);
			// Use raw pointers in unscanned storage while GC is blocked.
			// Weak pointers can expire on abort because AllocateSerialNumber is transactional.
			TArray<UObject*> Allocations;
			// Objects created inside the transaction callbacks.
			TArray<UObject*> Probes;
			TGlobalHeapPtr<VValue> ParentRoot;
			TGlobalHeapPtr<VValue> ChildRoot;
			int32 Attempts = 0;
			int32 RetryCallbacks = 0;
			bool bNoAsyncAtConstruction = true;
			bool bNoAsyncInCallbacks = true;
			bool bNoAsyncAfterNestedAbort = true;
			bool bNoAsyncBeforeNextAttempt = true;
			AutoRTFM::ETransactionResult Result = AutoRTFM::ETransactionResult::AbortedByRequest;
			RunObjectWorker([&](FRunningContext Context) {
				// Every callback checks its attempt's objects and an object it creates itself.
				auto CheckInCallback = [&](UObject* Parent, UObject* Child) {
					UObject* Probe = NewObject<UVVMValuePrintingTestObject>();
					Probes.Add(Probe);
					bNoAsyncInCallbacks &= !Parent->HasAnyInternalFlags(EInternalObjectFlags::Async)
										 && !Child->HasAnyInternalFlags(EInternalObjectFlags::Async)
										 && !Probe->HasAnyInternalFlags(EInternalObjectFlags::Async);
				};
				Result = AutoRTFM::Transact([&] AUTORTFM_ENABLE {
					AutoRTFM::Open([&] {
						if (Mode == 3 && Attempts)
						{
							for (UObject* Object : Allocations)
							{
								bNoAsyncBeforeNextAttempt &= !Object->HasAnyInternalFlags(EInternalObjectFlags::Async);
							}
						}
					});
					AutoRTFM::Transact([&] AUTORTFM_ENABLE {
						UObject* Parent = bMetadata ? static_cast<UObject*>(NewObject<UVerseStruct>()) : NewObject<UVMyClass>();
						UObject* Child = bMetadata ? static_cast<UObject*>(NewObject<UVerseEnum>()) : NewObject<UVMyClass>(Parent);
						AutoRTFM::Open([&] {
							++Attempts;
							Allocations.Add(Parent);
							Allocations.Add(Child);
							bNoAsyncAtConstruction &= !Parent->HasAnyInternalFlags(EInternalObjectFlags::Async)
													  && !Child->HasAnyInternalFlags(EInternalObjectFlags::Async);
						});
						AutoRTFM::OnCommit([&, Parent, Child] {
							CheckInCallback(Parent, Child);
							// Only the Verse roots retain the survivors after the worker exits.
							ParentRoot.Set(Context, VValue(Parent));
							ChildRoot.Set(Context, VValue(Child));
						});
						AutoRTFM::OnAbort([&, Parent, Child] { CheckInCallback(Parent, Child); });
						AutoRTFM::OnComplete([&, Parent, Child] { CheckInCallback(Parent, Child); });
						AutoRTFM::OnRetry([&, Parent, Child] {
							++RetryCallbacks;
							CheckInCallback(Parent, Child);
						});
						if (Mode == 2)
						{
							AutoRTFM::AbortTransaction();
						}
						if (Mode == 3 && Attempts == 1)
						{
							AutoRTFM::CascadingRetryTransaction();
						}
					});
					if (Mode == 2)
					{
						AutoRTFM::Open([&] {
							for (UObject* Object : Allocations)
							{
								bNoAsyncAfterNestedAbort &= !Object->HasAnyInternalFlags(EInternalObjectFlags::Async);
							}
						});
					}
					if (Mode == 1)
					{
						AutoRTFM::AbortTransaction();
					}
				});
			});
			TestNotNull(TEXT("The fixture uses a native Verse class"), Cast<UVerseClass>(UVMyClass::StaticClass()));
			TestTrue(TEXT("Expected outer transaction result"),
				Result == (Mode == 1 ? AutoRTFM::ETransactionResult::AbortedByRequest : AutoRTFM::ETransactionResult::Committed));
			TestTrue(TEXT("No Async at construction"), bNoAsyncAtConstruction);
			TestTrue(TEXT("No Async in callbacks, on the attempt's objects or on objects the callbacks create"), bNoAsyncInCallbacks);
			TestTrue(TEXT("No Async after the inner abort"), bNoAsyncAfterNestedAbort);
			TestTrue(TEXT("No Async on abandoned objects before rerunning"), bNoAsyncBeforeNextAttempt);
			TestTrue(TEXT("Every attempt ran a callback"), Probes.Num() >= Attempts);
			TestEqual(TEXT("Cascading retry callback count"), RetryCallbacks, Mode == 3 ? 1 : 0);
			TestTrue(TEXT("Retry actually repeated construction"), Mode >= 3 ? Attempts > 1 : Attempts == 1);
			for (UObject* Object : Allocations)
			{
				TestFalse(TEXT("No Async after outer completion"), Object->HasAnyInternalFlags(EInternalObjectFlags::Async));
			}
			TArray<TWeakObjectPtr<UObject>> Objects(Allocations);
			TArray<TWeakObjectPtr<UObject>> ProbeObjects(Probes);
			Allocations.Empty();
			Probes.Empty();

			VerseRuntimeTestsCpp::CollectGarbageOutsideVM();
			const bool bCommittedObjects = Mode != 1 && Mode != 2;
			for (int32 Index = 0; Index < Objects.Num(); ++Index)
			{
				TestEqual(TEXT("Only Verse-rooted survivors remain after GC"),
					Objects[Index].IsValid(), bCommittedObjects && Index >= Objects.Num() - 2);
			}
			for (const TWeakObjectPtr<UObject>& Probe : ProbeObjects)
			{
				TestFalse(TEXT("Objects created in callbacks are collected"), Probe.IsValid());
			}
			ParentRoot.SetNonCellNorPlaceholder(VValue());
			ChildRoot.SetNonCellNorPlaceholder(VValue());
			VerseRuntimeTestsCpp::CollectGarbageOutsideVM();
			for (const TWeakObjectPtr<UObject>& Object : Objects)
			{
				TestFalse(TEXT("Survivors are collected when the Verse roots are removed"), Object.IsValid());
			}
			// Clean up even if assertions fail.
			Objects.Append(ProbeObjects);
			ClearAsyncAndCollect(Objects);
		});
	}

	It("A flagged worker creates objects without Async in every scope except loading and other threads", [this] {
		// Raw pointers in unscanned storage while GC is blocked, as above.
		TArray<FCreatedObject> Created;
		RunObjectWorker([&](FRunningContext) {
			auto CreateAnyClass = [&] AUTORTFM_ENABLE(const TCHAR* Scope) {
				Created.Add({Scope, NewObject<UVVMValuePrintingTestObject>(), false, false});
				Created.Add({Scope, NewObject<UScriptStruct>(), false, false});
				Created.Add({Scope, NewObject<UEnum>(), false, false});
			};
			CreateAnyClass(TEXT("outside a transaction"));
			AutoRTFM::Transact([&] AUTORTFM_ENABLE { CreateAnyClass(TEXT("inside a transaction")); });
			FDecidesContext::Transact([&](FDecidesContext) -> TOptional<bool> {
				AutoRTFM::OnCommit([&] {
					Created.Add({TEXT("in a commit callback of FDecidesContext::Transact"), NewObject<UVVMValuePrintingTestObject>(), false, false});
				});
				return true;
			});
			AutoRTFM::Transact([&] AUTORTFM_ENABLE {
				AutoRTFM::OnCommit([&] {
					AutoRTFM::Transact([&] AUTORTFM_ENABLE {
						UObject* Object = NewObject<UVVMValuePrintingTestObject>();
						Created.Add({TEXT("in a transaction started from a commit callback"), Object, false, false});
					});
				});
			});
			{
				TGuardValue<bool> NoAsync(NoAsyncFlag(), false);
				Created.Add({TEXT("in a scope that turns the flag off"), NewObject<UVVMValuePrintingTestObject>(), true, false});
			}
			Created.Add({TEXT("after the scope that turns the flag off"), NewObject<UVVMValuePrintingTestObject>(), false, false});
			{
				// Test the loader-context check without package I/O.
				FTaskTagScope LoadingScope(ETaskTag::EParallelLoadingThread);
				AutoRTFM::Transact([&] AUTORTFM_ENABLE {
					Created.Add({TEXT("on a loading thread"), NewObject<UVMyClass>(), true, true});
					Created.Add({TEXT("on a loading thread"), NewObject<UVerseStruct>(), true, true});
					Created.Add({TEXT("on a loading thread"), NewObject<UVerseEnum>(), true, true});
				});
			}
			// The flag is per thread.
			FThread Unflagged(TEXT("VerseAsyncObjectTestUnflagged"), [&] {
				FGCScopeGuard GCGuard;
				Created.Add({TEXT("on another thread"), NewObject<UVVMValuePrintingTestObject>(), true, false});
			});
			Unflagged.Join();
		});
		// One entry per Created.Add above.
		TestEqual(TEXT("Every scope created its objects"), Created.Num(), 14);
		TArray<TWeakObjectPtr<UObject>> Objects;
		for (const FCreatedObject& Entry : Created)
		{
			const FString What = FString::Printf(TEXT("%s created %s"), *Entry.Object->GetClass()->GetName(), Entry.Scope);
			TestEqual(*FString::Printf(TEXT("Async on %s"), *What), Entry.Object->HasAnyInternalFlags(EInternalObjectFlags::Async), Entry.bAsync);
			TestEqual(*FString::Printf(TEXT("Loading flags on %s"), *What),
				Entry.Object->HasAnyInternalFlags(EInternalObjectFlags_AsyncLoading), Entry.bLoading);
			Objects.Add(Entry.Object);
		}
		VerseRuntimeTestsCpp::CollectGarbageOutsideVM();
		for (int32 Index = 0; Index < Created.Num(); ++Index)
		{
			TestEqual(*FString::Printf(TEXT("Only Async keeps an object created %s"), Created[Index].Scope),
				Objects[Index].IsValid(), Created[Index].bAsync);
		}
		ClearAsyncAndCollect(Objects);
		for (const TWeakObjectPtr<UObject>& Object : Objects)
		{
			TestFalse(TEXT("Every object is collectible after Async is cleared"), Object.IsValid());
		}
	});

	It("Without the flag worker objects keep Async, and the game thread and the undo buffer ignore the flag", [this] {
		// Production behaviour: worker objects keep Async until someone clears it.
		TArray<UObject*> Kept;
		RunObjectWorker([&](FRunningContext) {
			Kept.Add(NewObject<UVMyClass>());
			Kept.Add(NewObject<UVerseStruct>());
			Kept.Add(NewObject<UVerseEnum>());
			AutoRTFM::Transact([&] AUTORTFM_ENABLE {
				Kept.Add(NewObject<UVMyClass>());
				Kept.Add(NewObject<UVerseStruct>());
				Kept.Add(NewObject<UVerseEnum>());
			});
		}, false);
		FThread Worker(TEXT("NonVerseAsyncObjectTest"), [&] {
			FGCScopeGuard GCGuard;
			AutoRTFM::Transact([&] AUTORTFM_ENABLE { Kept.Add(NewObject<UVVMValuePrintingTestObject>()); });
		});
		Worker.Join();
		for (UObject* Object : Kept)
		{
			TestTrue(TEXT("An unflagged worker's object keeps Async"), Object->HasAnyInternalFlags(EInternalObjectFlags::Async));
		}
		TArray<TWeakObjectPtr<UObject>> Objects(Kept);
		VerseRuntimeTestsCpp::CollectGarbageOutsideVM();
		for (const TWeakObjectPtr<UObject>& Object : Objects)
		{
			TestTrue(TEXT("Async keeps an unflagged worker's object"), Object.IsValid());
		}
		ClearAsyncAndCollect(Objects);
		for (const TWeakObjectPtr<UObject>& Object : Objects)
		{
			TestFalse(TEXT("An unflagged worker's object is collectible after Async is cleared"), Object.IsValid());
		}

		{
			// Garbage collection is not locked here, so this also proves the game thread skips the guard check.
			TGuardValue<bool> NoAsync(NoAsyncFlag(), true);
			UObject* Object = NewObject<UVVMValuePrintingTestObject>();
			TestFalse(TEXT("Game-thread object has no Async"), Object->HasAnyInternalFlags(EInternalObjectFlags::Async));
		}
		TestFalse(TEXT("The flag is restored"), NoAsyncFlag());

		FCountingTransaction Undo;
		UObject* WorkerObject = nullptr;
		{
			// Set before the worker starts and restored after it joins.
			TGuardValue<ITransaction*> UndoGuard(GUndo, &Undo);
			NewObject<UVVMValuePrintingTestObject>(GetTransientPackage(), NAME_None, RF_Transactional);
			TestEqual(TEXT("A game-thread transactional object is saved to the undo buffer"), Undo.NumSavedObjects, 1);
			RunObjectWorker([&](FRunningContext) {
				WorkerObject = NewObject<UVVMValuePrintingTestObject>(GetTransientPackage(), NAME_None, RF_Transactional);
			});
			TestEqual(TEXT("A flagged worker's transactional object is not saved to the undo buffer"), Undo.NumSavedObjects, 1);
		}
		TestFalse(TEXT("A flagged worker's transactional object has no Async"), WorkerObject->HasAnyInternalFlags(EInternalObjectFlags::Async));
		const TWeakObjectPtr<UObject> WeakWorkerObject(WorkerObject);
		VerseRuntimeTestsCpp::CollectGarbageOutsideVM();
		TestFalse(TEXT("A flagged worker's transactional object is collectible"), WeakWorkerObject.IsValid());
		ClearAsyncAndCollect({WeakWorkerObject});
	});
}
#endif // WITH_VERSE_VM
