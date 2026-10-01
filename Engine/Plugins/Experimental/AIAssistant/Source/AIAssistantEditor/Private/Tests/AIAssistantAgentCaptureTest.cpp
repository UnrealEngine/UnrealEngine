// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/ScriptArray.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "AIAssistantAgentCaptureTransaction.h"
#include "AsyncFunctionResult/AsyncFunctionResultTransactionBufferOverride.h"

#include "AIAssistantAgentTransBuffer.h"
#include "AIAssistantAgentUndoRecords.h"
#include "AIAssistantTransactionBufferManager.h"
#include "Tests/AIAssistantAgentUndoTestObjects.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	BEGIN_DEFINE_SPEC(
		FAIAssistantAgentCaptureSpec,
		"AIAssistant.Assistant.AgentCapture",
		AIAssistantTest::Flags)
		TSharedPtr<FAgentUndoRecordStore> Store;
		TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Object;
		UAIAssistantAgentTransBuffer* Buffer = nullptr;

		// A buffer for the tracker specs, which have to install one: a tracker
		// claims a creation only while its own buffer is the editor's.
		TStrongObjectPtr<UAIAssistantAgentTransBuffer> TrackerBuffer;

		static constexpr const TCHAR* BufferName = TEXT("AgentCaptureSpecBuffer");

		void SetInitialState()
		{
			Object->IntValue = 1;
			Object->StringValue = TEXT("original");
			Object->IntArray = {1, 2, 3};
		}

		void MutateState()
		{
			Object->IntValue = 42;
			Object->StringValue = TEXT("mutated");
			Object->IntArray = {9, 8};
		}

		void ExpectInitialState()
		{
			(void)TestEqual(TEXT("IntValue"), Object->IntValue, 1);
			(void)TestEqual(TEXT("StringValue"), Object->StringValue, TEXT("original"));
			(void)TestEqual(TEXT("IntArrayNum"), Object->IntArray.Num(), 3);
		}
	END_DEFINE_SPEC(FAIAssistantAgentCaptureSpec)

	void FAIAssistantAgentCaptureSpec::Define()
	{
		BeforeEach([this]
		{
			Store = MakeShared<FAgentUndoRecordStore>();
			Object.Reset(NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
			Object->SetFlags(RF_Transactional);
			SetInitialState();
		});

		AfterEach([this]
		{
			if (Buffer)
			{
				(void)FTransactionBufferManager::DestroyTransactionBuffer(BufferName);
				Buffer = nullptr;
			}
			TrackerBuffer.Reset();
			Store.Reset();
			Object.Reset();
		});

		Describe(TEXT("FAgentCaptureTransaction"), [this]
		{
			It(TEXT("captures a safe record on SaveObject and keeps base bookkeeping"), [this]
			{
				FAgentCaptureTransaction Transaction(TEXT("AgentCaptureSpec"));
				Transaction.SetRecordStore(Store);

				Transaction.SaveObject(Object.Get());
				MutateState();

				(void)TestEqual(TEXT("StoreNum"), Store->Num(), 1);
				(void)TestTrue(
					TEXT("BaseContainsObject"), Transaction.ContainsObject(Object.Get()));

				(void)Store->RestoreAll();
				ExpectInitialState();
			});

			It(TEXT("captures a full-object record on SaveArray"), [this]
			{
				FAgentCaptureTransaction Transaction(TEXT("AgentCaptureSpec"));
				Transaction.SetRecordStore(Store);

				// Mirrors a TTransArray-style notification. The null struct
				// callbacks would crash the engine's array-delta record; the
				// capture transaction must take the full-object path instead.
				Transaction.SaveArray(
					Object.Get(), reinterpret_cast<FScriptArray*>(&Object->IntArray),
					/*Index=*/0, /*Count=*/1, /*Oper=*/0,
					/*ElementSize=*/sizeof(int32), /*ElementAlignment=*/alignof(int32),
					/*DefaultConstructor=*/nullptr, /*Serializer=*/nullptr,
					/*Destructor=*/nullptr);
				Object->IntArray = {9, 8};

				(void)TestEqual(TEXT("StoreNum"), Store->Num(), 1);
				(void)TestTrue(
					TEXT("BaseContainsObject"), Transaction.ContainsObject(Object.Get()));

				(void)Store->RestoreAll();
				ExpectInitialState();
			});

			It(TEXT("captures each object once across repeated saves"), [this]
			{
				FAgentCaptureTransaction Transaction(TEXT("AgentCaptureSpec"));
				Transaction.SetRecordStore(Store);

				Transaction.SaveObject(Object.Get());
				MutateState();
				Transaction.SaveObject(Object.Get());

				(void)TestEqual(TEXT("StoreNum"), Store->Num(), 1);

				(void)Store->RestoreAll();
				ExpectInitialState();
			});

			It(TEXT("tolerates a missing record store"), [this]
			{
				FAgentCaptureTransaction Transaction(TEXT("AgentCaptureSpec"));
				Transaction.SaveObject(Object.Get());
				(void)TestTrue(
					TEXT("BaseContainsObject"), Transaction.ContainsObject(Object.Get()));
			});
		});

		Describe(TEXT("UAIAssistantAgentTransBuffer"), [this]
		{
			BeforeEach([this]
			{
				Buffer = NewObject<UAIAssistantAgentTransBuffer>();
				(void)TestTrue(
					TEXT("Registered"),
					FTransactionBufferManager::RegisterTransactionBuffer(BufferName, Buffer));
				Buffer->SetRecordStore(Store);
			});

			It(TEXT("routes Modify() into the record store during a transaction"), [this]
			{
				(void)Buffer->Begin(TEXT("AgentCaptureSpec"), FText::GetEmpty());
				Object->Modify();
				MutateState();
				(void)Buffer->End();

				(void)TestEqual(TEXT("StoreNum"), Store->Num(), 1);

				(void)Store->RestoreAll();
				ExpectInitialState();
			});

			It(TEXT("stops capturing when the store is cleared mid-transaction"), [this]
			{
				// Clearing has to reach the transaction already begun, not just
				// the member later ones copy, so a transaction left open by work
				// still in flight stops teeing into a store nobody owns.
				(void)Buffer->Begin(TEXT("AgentCaptureSpec"), FText::GetEmpty());
				Buffer->SetRecordStore({});
				Object->Modify();
				MutateState();
				(void)Buffer->End();

				TestEqual(TEXT("StoreNum"), Store->Num(), 0);
			});

			It(TEXT("captures through nested begins"), [this]
			{
				(void)Buffer->Begin(TEXT("AgentCaptureSpec"), FText::GetEmpty());
				(void)Buffer->Begin(TEXT("AgentCaptureSpec"), FText::GetEmpty());
				Object->Modify();
				MutateState();
				(void)Buffer->End();
				(void)Buffer->End();

				(void)TestEqual(TEXT("StoreNum"), Store->Num(), 1);
				(void)TestFalse(TEXT("NoActiveTransaction"), Buffer->IsActive());

				(void)Store->RestoreAll();
				ExpectInitialState();
			});

			It(TEXT("refuses undo and redo requests"), [this]
			{
				AddExpectedMessage(
					TEXT("ignoring an undo request made during an agent tool call"),
					ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains,
					/*Occurrences=*/1, /*IsRegex=*/false);
				AddExpectedMessage(
					TEXT("ignoring a redo request made during an agent tool call"),
					ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains,
					/*Occurrences=*/1, /*IsRegex=*/false);

				(void)Buffer->Begin(TEXT("AgentCaptureSpec"), FText::GetEmpty());
				Object->Modify();
				MutateState();
				(void)Buffer->End();

				(void)TestFalse(TEXT("UndoRefused"), Buffer->Undo(/*bCanRedo=*/true));
				(void)TestFalse(TEXT("RedoRefused"), Buffer->Redo());
				// The refused undo must not have flip-applied the engine record.
				(void)TestEqual(TEXT("IntValueUntouched"), Object->IntValue, 42);
			});
		});

		Describe(TEXT("FAgentCreatedObjectTracker"), [this]
		{
			It(TEXT("tracks transactional objects created while active"), [this]
			{
				TrackerBuffer.Reset(NewObject<UAIAssistantAgentTransBuffer>());
				const UE::AsyncFunctionResult::FTransactionBufferOverride Span(
					TrackerBuffer.Get());
				FAgentCreatedObjectTracker Tracker(TrackerBuffer.Get());
				UAIAssistantAgentUndoTestObject* Created =
					NewObject<UAIAssistantAgentUndoTestObject>(
						GetTransientPackage(), NAME_None, RF_Transactional);
				Tracker.FlushTo(*Store);

				(void)TestEqual(TEXT("StoreNum"), Store->Num(), 1);

				(void)Store->RestoreAll();
				(void)TestFalse(TEXT("CreatedDestroyed"), IsValid(Created));
			});

			It(TEXT("ignores objects without RF_Transactional"), [this]
			{
				TrackerBuffer.Reset(NewObject<UAIAssistantAgentTransBuffer>());
				const UE::AsyncFunctionResult::FTransactionBufferOverride Span(
					TrackerBuffer.Get());
				FAgentCreatedObjectTracker Tracker(TrackerBuffer.Get());
				(void)NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage());
				Tracker.FlushTo(*Store);

				(void)TestTrue(TEXT("StoreEmpty"), Store->IsEmpty());
			});

			It(TEXT("ignores transient objects"), [this]
			{
				TrackerBuffer.Reset(NewObject<UAIAssistantAgentTransBuffer>());
				const UE::AsyncFunctionResult::FTransactionBufferOverride Span(
					TrackerBuffer.Get());
				FAgentCreatedObjectTracker Tracker(TrackerBuffer.Get());
				(void)NewObject<UAIAssistantAgentUndoTestObject>(
					GetTransientPackage(), NAME_None, RF_Transactional | RF_Transient);
				Tracker.FlushTo(*Store);

				(void)TestTrue(TEXT("StoreEmpty"), Store->IsEmpty());
			});

			It(TEXT("ignores objects that died before the flush"), [this]
			{
				TrackerBuffer.Reset(NewObject<UAIAssistantAgentTransBuffer>());
				const UE::AsyncFunctionResult::FTransactionBufferOverride Span(
					TrackerBuffer.Get());
				FAgentCreatedObjectTracker Tracker(TrackerBuffer.Get());
				UAIAssistantAgentUndoTestObject* Created =
					NewObject<UAIAssistantAgentUndoTestObject>(
						GetTransientPackage(), NAME_None, RF_Transactional);
				Created->MarkAsGarbage();
				Tracker.FlushTo(*Store);

				(void)TestTrue(TEXT("StoreEmpty"), Store->IsEmpty());
			});

			It(TEXT("transfers tracking from a replaced instance to its replacement"), [this]
			{
				TrackerBuffer.Reset(NewObject<UAIAssistantAgentTransBuffer>());
				const UE::AsyncFunctionResult::FTransactionBufferOverride Span(
					TrackerBuffer.Get());
				FAgentCreatedObjectTracker Tracker(TrackerBuffer.Get());
				UAIAssistantAgentUndoTestObject* Old =
					NewObject<UAIAssistantAgentUndoTestObject>(
						GetTransientPackage(), NAME_None, RF_Transactional);
				UAIAssistantAgentUndoTestObject* Replacement =
					NewObject<UAIAssistantAgentUndoTestObject>(
						GetTransientPackage(), NAME_None, RF_Transactional);

				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Old, Replacement);
				Tracker.HandleObjectsReinstanced(OldToNew);
				Old->MarkAsGarbage();
				Tracker.FlushTo(*Store);

				(void)TestEqual(TEXT("StoreNum"), Store->Num(), 1);

				(void)Store->RestoreAll();
				(void)TestFalse(TEXT("ReplacementDestroyed"), IsValid(Replacement));
			});

			It(TEXT("drops replacements of instances that predate the window"), [this]
			{
				UAIAssistantAgentUndoTestObject* PreExisting =
					NewObject<UAIAssistantAgentUndoTestObject>(
						GetTransientPackage(), NAME_None, RF_Transactional);

				TrackerBuffer.Reset(NewObject<UAIAssistantAgentTransBuffer>());
				const UE::AsyncFunctionResult::FTransactionBufferOverride Span(
					TrackerBuffer.Get());
				FAgentCreatedObjectTracker Tracker(TrackerBuffer.Get());
				UAIAssistantAgentUndoTestObject* Replacement =
					NewObject<UAIAssistantAgentUndoTestObject>(
						GetTransientPackage(), NAME_None, RF_Transactional);

				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(PreExisting, Replacement);
				Tracker.HandleObjectsReinstanced(OldToNew);
				Tracker.FlushTo(*Store);

				(void)TestTrue(TEXT("StoreEmpty"), Store->IsEmpty());
				(void)TestTrue(TEXT("ReplacementAlive"), IsValid(Replacement));
			});
		});

		Describe(TEXT("RegisterTransactionBuffer"), [this]
		{
			It(TEXT("registers an external buffer and refuses duplicate names"), [this]
			{
				AddExpectedMessage(
					TEXT("already exists"), ELogVerbosity::Warning,
					EAutomationExpectedMessageFlags::Contains,
					/*Occurrences=*/1, /*IsRegex=*/false);

				Buffer = NewObject<UAIAssistantAgentTransBuffer>();
				(void)TestTrue(
					TEXT("FirstRegister"),
					FTransactionBufferManager::RegisterTransactionBuffer(BufferName, Buffer));
				(void)TestEqual(
					TEXT("Lookup"),
					static_cast<UTransBuffer*>(
						FTransactionBufferManager::GetTransactionBuffer(BufferName)),
					static_cast<UTransBuffer*>(Buffer));

				UAIAssistantAgentTransBuffer* Other = NewObject<UAIAssistantAgentTransBuffer>();
				(void)TestFalse(
					TEXT("DuplicateRefused"),
					FTransactionBufferManager::RegisterTransactionBuffer(BufferName, Other));
			});

			It(TEXT("refuses registering one buffer under a second name"), [this]
			{
				AddExpectedMessage(
					TEXT("already registered as"), ELogVerbosity::Warning,
					EAutomationExpectedMessageFlags::Contains,
					/*Occurrences=*/1, /*IsRegex=*/false);

				Buffer = NewObject<UAIAssistantAgentTransBuffer>();
				(void)TestTrue(
					TEXT("FirstRegister"),
					FTransactionBufferManager::RegisterTransactionBuffer(BufferName, Buffer));
				(void)TestFalse(
					TEXT("SecondNameRefused"),
					FTransactionBufferManager::RegisterTransactionBuffer(
						TEXT("AgentCaptureSpecBufferAlias"), Buffer));
			});

			It(TEXT("rejects null buffers"), [this]
			{
				AddExpectedMessage(
					TEXT("buffer is null"), ELogVerbosity::Warning,
					EAutomationExpectedMessageFlags::Contains,
					/*Occurrences=*/1, /*IsRegex=*/false);

				(void)TestFalse(
					TEXT("NullRefused"),
					FTransactionBufferManager::RegisterTransactionBuffer(BufferName, nullptr));
			});
		});
	}
}

#endif
