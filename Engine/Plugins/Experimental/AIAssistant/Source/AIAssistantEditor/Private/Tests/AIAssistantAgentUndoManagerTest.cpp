// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/SceneComponent.h"
#include "Containers/Array.h"
#include "Editor.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "ScopedTransaction.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "AIAssistantAgentUndoManager.h"
#include "AIAssistantTransactionBufferManager.h"
#include "Tests/AIAssistantAgentUndoTestObjects.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	// Drives the manager's private lifecycle handlers directly. Broadcasting
	// the real engine-global delegates from a test reaches unrelated listeners
	// (e.g. EditorTelemetry's PIE handler) that assert in headless automation;
	// the real subscriptions are exercised end-to-end by the Blueprint
	// reinstance regression test below.
	class FAgentUndoManagerTestAccessor
	{
	public:
		static void PreBeginPIE(FAgentUndoManager& Manager)
		{
			Manager.HandlePreBeginPIE(false);
		}

		static void MapChange(FAgentUndoManager& Manager)
		{
			Manager.HandleMapChange(0);
		}

		static void ObjectsReinstanced(
			FAgentUndoManager& Manager, const TMap<UObject*, UObject*>& OldToNewInstances)
		{
			Manager.HandleObjectsReinstanced(OldToNewInstances);
		}
	};

	BEGIN_DEFINE_SPEC(
		FAIAssistantAgentUndoManagerSpec,
		"AIAssistant.Assistant.AgentUndoManager",
		AIAssistantTest::Flags)
		TUniquePtr<FAgentUndoManager> Manager;
		TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Object;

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

		void ExpectMutatedState()
		{
			(void)TestEqual(TEXT("IntValue"), Object->IntValue, 42);
			(void)TestEqual(TEXT("StringValue"), Object->StringValue, TEXT("mutated"));
			(void)TestEqual(TEXT("IntArrayNum"), Object->IntArray.Num(), 2);
		}

		// Open a window, modify the test object, and commit an entry.
		bool CommitOneMutation(const FString& ConversationId)
		{
			if (!Manager->OpenCaptureWindow(ConversationId, TEXT("test-tool")).HasValue())
			{
				return false;
			}
			Object->Modify();
			MutateState();
			Manager->CommitCaptureWindow();
			return true;
		}

		// Replace the fixture manager with one in global-stack mode.
		void UseGlobalStackManager()
		{
			Manager = MakeUnique<FAgentUndoManager>(EAgentUndoMode::GlobalStack);
		}

		// Active (non-undone) transaction count of the editor's global undo buffer.
		int32 GlobalActiveCount() const
		{
			if (GEditor)
			{
				if (const UTransBuffer* TransBuffer = Cast<UTransBuffer>(GEditor->Trans))
				{
					return TransBuffer->GetQueueLength() - TransBuffer->GetUndoCount();
				}
			}
			return 0;
		}

		// Clear the editor undo buffer without flipping anything (safe even when a
		// spec left a reinstance-poisoned transaction on the stack).
		void ResetEditorUndoBuffer()
		{
			if (GEditor)
			{
				if (UTransBuffer* TransBuffer = Cast<UTransBuffer>(GEditor->Trans))
				{
					TransBuffer->Reset(
						NSLOCTEXT("AIAssistantTest", "SpecCleanup", "Agent undo spec cleanup"));
				}
			}
		}
	END_DEFINE_SPEC(FAIAssistantAgentUndoManagerSpec)

	void FAIAssistantAgentUndoManagerSpec::Define()
	{
		BeforeEach([this]
		{
			Manager = MakeUnique<FAgentUndoManager>();
			Object.Reset(NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
			Object->SetFlags(RF_Transactional);
			SetInitialState();
		});

		AfterEach([this]
		{
			Manager.Reset();
			Object.Reset();
			(void)TestFalse(
				TEXT("NoOverrideLeaked"), FTransactionBufferManager::IsOverrideActive());
		});

		Describe(TEXT("capture windows"), [this]
		{
			It(TEXT("rolls back modifications made in the window when aborted"), [this]
			{
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();

				TArray<FAgentRecordRestoreReport> Reports = Manager->AbortCaptureWindow();

				(void)TestEqual(TEXT("ReportCount"), Reports.Num(), 1);
				ExpectInitialState();
				(void)TestFalse(TEXT("WindowClosed"), Manager->IsCaptureWindowOpen());
				(void)TestEqual(
					TEXT("NothingQueued"), Manager->GetEntryCount(TEXT("conv-1")), 0);
			});

			It(TEXT("destroys objects created in the window when aborted"), [this]
			{
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				UAIAssistantAgentUndoTestObject* Created =
					NewObject<UAIAssistantAgentUndoTestObject>(
						GetTransientPackage(), NAME_None, RF_Transactional);

				(void)Manager->AbortCaptureWindow();

				(void)TestFalse(TEXT("CreatedDestroyed"), IsValid(Created));
			});

			It(TEXT("queues an entry and keeps the modifications when committed"), [this]
			{
				if (!TestTrue(TEXT("Committed"), CommitOneMutation(TEXT("conv-1")))) return;

				ExpectMutatedState();
				(void)TestEqual(TEXT("EntryCount"), Manager->GetEntryCount(TEXT("conv-1")), 1);
				(void)TestEqual(
					TEXT("OtherConversationEmpty"), Manager->GetEntryCount(TEXT("conv-2")), 0);
			});

			It(TEXT("queues nothing when a window with no modifications is committed"), [this]
			{
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				Manager->CommitCaptureWindow();
				(void)TestEqual(TEXT("EntryCount"), Manager->GetEntryCount(TEXT("conv-1")), 0);
			});

			It(TEXT("refuses to open a second window"), [this]
			{
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				(void)TestTrue(
					TEXT("SecondOpenFails"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("other-tool")).HasError());
				(void)Manager->AbortCaptureWindow();
			});

			It(TEXT("overrides the editor buffer in a window by default (per-agent mode)"),
				[this]
			{
				// The fixture manager is bare (default per-agent mode): a window
				// swaps in the isolated buffer. Global-stack mode does not (above).
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				(void)TestTrue(
					TEXT("OverrideActive"), FTransactionBufferManager::IsOverrideActive());
				(void)Manager->AbortCaptureWindow();
			});

			It(TEXT("discards the open window without rolling back or queueing anything"), [this]
			{
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();

				Manager->DiscardCaptureWindow();

				(void)TestFalse(TEXT("WindowClosed"), Manager->IsCaptureWindowOpen());
				(void)TestFalse(
					TEXT("OverrideRestored"), FTransactionBufferManager::IsOverrideActive());
				ExpectMutatedState();
				(void)TestEqual(
					TEXT("NothingQueued"), Manager->GetEntryCount(TEXT("conv-1")), 0);
			});
		});

		Describe(TEXT("UndoLastEntry"), [this]
		{
			It(TEXT("restores the newest committed entry"), [this]
			{
				if (!TestTrue(TEXT("Committed"), CommitOneMutation(TEXT("conv-1")))) return;

				TOptional<TArray<FAgentRecordRestoreReport>> Reports =
					Manager->UndoLastEntry(TEXT("conv-1"));

				(void)TestTrue(TEXT("ReportsReturned"), Reports.IsSet());
				ExpectInitialState();
				(void)TestEqual(TEXT("EntryCount"), Manager->GetEntryCount(TEXT("conv-1")), 0);
			});

			It(TEXT("skips objects the user modified after the commit"), [this]
			{
				if (!TestTrue(TEXT("Committed"), CommitOneMutation(TEXT("conv-1")))) return;
				Object->IntValue = 7777;

				TOptional<TArray<FAgentRecordRestoreReport>> Reports =
					Manager->UndoLastEntry(TEXT("conv-1"));

				if (TestTrue(TEXT("ReportsReturned"), Reports.IsSet())
					&& TestEqual(TEXT("ReportCount"), Reports->Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						(*Reports)[0].Outcome, EAgentRecordRestoreOutcome::SkippedConflict);
				}
				(void)TestEqual(TEXT("UserValueKept"), Object->IntValue, 7777);
			});

			It(TEXT("returns unset for a conversation with no entries"), [this]
			{
				(void)TestFalse(
					TEXT("NoEntries"), Manager->UndoLastEntry(TEXT("conv-none")).IsSet());
			});
		});

		Describe(TEXT("UndoAllEntries"), [this]
		{
			It(TEXT("undoes every committed entry for a conversation and empties its queue"),
				[this]
			{
				if (!TestTrue(TEXT("Committed1"), CommitOneMutation(TEXT("conv-1")))) return;
				SetInitialState();
				if (!TestTrue(TEXT("Committed2"), CommitOneMutation(TEXT("conv-1")))) return;
				(void)TestEqual(TEXT("TwoEntries"), Manager->GetEntryCount(TEXT("conv-1")), 2);

				TArray<FAgentRecordRestoreReport> Reports =
					Manager->UndoAllEntries(TEXT("conv-1"));

				(void)TestTrue(TEXT("ReportsReturned"), Reports.Num() >= 1);
				(void)TestEqual(
					TEXT("QueueEmptied"), Manager->GetEntryCount(TEXT("conv-1")), 0);
				ExpectInitialState();
			});

			It(TEXT("leaves other conversations untouched"), [this]
			{
				if (!TestTrue(TEXT("Committed1"), CommitOneMutation(TEXT("conv-1")))) return;
				SetInitialState();
				if (!TestTrue(TEXT("Committed2"), CommitOneMutation(TEXT("conv-2")))) return;

				(void)Manager->UndoAllEntries(TEXT("conv-1"));

				(void)TestEqual(TEXT("Conv1Emptied"), Manager->GetEntryCount(TEXT("conv-1")), 0);
				(void)TestEqual(TEXT("Conv2Kept"), Manager->GetEntryCount(TEXT("conv-2")), 1);
			});
		});

		Describe(TEXT("SetOnEntriesChanged"), [this]
		{
			It(TEXT("notifies with the conversation id on commit and on undo"), [this]
			{
				TArray<FString> Notified;
				Manager->SetOnEntriesChanged(
					[&Notified](const TArray<FString>& ConversationIds)
					{
						Notified.Append(ConversationIds);
					});

				if (!TestTrue(TEXT("Committed"), CommitOneMutation(TEXT("conv-1"))))
				{
					return;
				}
				(void)TestTrue(TEXT("NotifiedOnCommit"), Notified.Contains(TEXT("conv-1")));

				Notified.Reset();
				(void)Manager->UndoAllEntries(TEXT("conv-1"));
				(void)TestTrue(TEXT("NotifiedOnUndo"), Notified.Contains(TEXT("conv-1")));
			});

			It(TEXT("does not notify from the destructor while entries are dropped"), [this]
			{
				bool bNotified = false;
				Manager->SetOnEntriesChanged(
					[&bNotified](const TArray<FString>&)
					{
						bNotified = true;
					});
				if (!TestTrue(TEXT("Committed"), CommitOneMutation(TEXT("conv-1"))))
				{
					return;
				}
				bNotified = false;

				// Destroying the manager with queued entries must not call back
				// into a client that may itself be mid-teardown.
				Manager.Reset();

				(void)TestFalse(TEXT("NoTeardownNotify"), bNotified);
				Manager = MakeUnique<FAgentUndoManager>();
			});
		});

		Describe(TEXT("queue lifecycle"), [this]
		{
			It(TEXT("drops queues when PIE starts"), [this]
			{
				if (!TestTrue(TEXT("Committed"), CommitOneMutation(TEXT("conv-1")))) return;

				FAgentUndoManagerTestAccessor::PreBeginPIE(*Manager);

				(void)TestEqual(TEXT("EntryCount"), Manager->GetEntryCount(TEXT("conv-1")), 0);
			});

			It(TEXT("drops queues when the map changes"), [this]
			{
				if (!TestTrue(TEXT("Committed"), CommitOneMutation(TEXT("conv-1")))) return;

				FAgentUndoManagerTestAccessor::MapChange(*Manager);

				(void)TestEqual(TEXT("EntryCount"), Manager->GetEntryCount(TEXT("conv-1")), 0);
			});

			It(TEXT("discards an open window when a drop trigger fires"), [this]
			{
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();

				FAgentUndoManagerTestAccessor::MapChange(*Manager);

				// The window is gone and its changes stay applied (never restore
				// into a world that is changing underneath us).
				(void)TestFalse(TEXT("WindowClosed"), Manager->IsCaptureWindowOpen());
				(void)TestFalse(
					TEXT("OverrideRestored"), FTransactionBufferManager::IsOverrideActive());
				ExpectMutatedState();
			});

			It(TEXT("drops a single conversation on request"), [this]
			{
				if (!TestTrue(TEXT("Committed1"), CommitOneMutation(TEXT("conv-1")))) return;
				SetInitialState();
				if (!TestTrue(TEXT("Committed2"), CommitOneMutation(TEXT("conv-2")))) return;

				Manager->DropConversation(TEXT("conv-1"));

				(void)TestEqual(TEXT("Conv1Empty"), Manager->GetEntryCount(TEXT("conv-1")), 0);
				(void)TestEqual(TEXT("Conv2Kept"), Manager->GetEntryCount(TEXT("conv-2")), 1);
			});

			It(TEXT("evicts the oldest entry but keeps the newest when over the byte budget"),
				[this]
			{
				if (!TestNotNull(TEXT("GConfig"), GConfig) || !GConfig)
				{
					return;
				}
				// Every committed entry busts a zero budget, so it is warned about
				// on commit and evicted by the commit after it.
				AddExpectedMessage(
					TEXT("alone exceeds the"), ELogVerbosity::Warning,
					EAutomationExpectedMessageFlags::Contains, 0);

				int32 SavedMaxMb = 0;
				const bool bHadConfiguredBudget = GConfig->GetInt(
					TEXT("AIAssistant"), TEXT("AgentUndoQueueMaxMB"),
					SavedMaxMb, GEditorPerProjectIni);
				GConfig->SetInt(
					TEXT("AIAssistant"), TEXT("AgentUndoQueueMaxMB"), 0, GEditorPerProjectIni);
				Manager = MakeUnique<FAgentUndoManager>();
				if (bHadConfiguredBudget)
				{
					GConfig->SetInt(
						TEXT("AIAssistant"), TEXT("AgentUndoQueueMaxMB"),
						SavedMaxMb, GEditorPerProjectIni);
				}
				else
				{
					GConfig->RemoveKey(
						TEXT("AIAssistant"), TEXT("AgentUndoQueueMaxMB"), GEditorPerProjectIni);
				}

				TArray<FString> Notified;
				Manager->SetOnEntriesChanged(
					[&Notified](const TArray<FString>& ConversationIds)
					{
						Notified.Append(ConversationIds);
					});

				if (!TestTrue(TEXT("Committed1"), CommitOneMutation(TEXT("conv-1")))) return;
				SetInitialState();
				if (!TestTrue(TEXT("Committed2"), CommitOneMutation(TEXT("conv-2")))) return;

				(void)TestEqual(
					TEXT("OldestEvicted"), Manager->GetEntryCount(TEXT("conv-1")), 0);
				(void)TestEqual(
					TEXT("NewestKept"), Manager->GetEntryCount(TEXT("conv-2")), 1);
				(void)TestTrue(TEXT("EvictionNotified"), Notified.Contains(TEXT("conv-1")));
			});
		});

		Describe(TEXT("GetTouchedPackageNames"), [this]
		{
			It(TEXT("reports the packages of objects modified in committed entries"), [this]
			{
				UPackage* Package = CreatePackage(TEXT("/Temp/AIAssistantAgentUndoSpec"));
				if (!TestNotNull(TEXT("Package"), Package) || !Package)
				{
					return;
				}
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> PackagedObject(
					NewObject<UAIAssistantAgentUndoTestObject>(
						Package, NAME_None, RF_Transactional));

				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				PackagedObject->Modify();
				PackagedObject->IntValue = 42;
				Manager->CommitCaptureWindow();

				const TSet<FString> Packages = Manager->GetTouchedPackageNames(TEXT("conv-1"));
				(void)TestTrue(TEXT("ContainsPackage"),
					Packages.Contains(TEXT("/Temp/AIAssistantAgentUndoSpec")));
				(void)TestTrue(TEXT("OtherConversationEmpty"),
					Manager->GetTouchedPackageNames(TEXT("conv-2")).IsEmpty());
				Package->SetDirtyFlag(false);
			});
		});

		Describe(TEXT("reinstance handling"), [this]
		{
			It(TEXT("remaps window records to replacement instances"), [this]
			{
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Replacement(
					NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
				Replacement->SetFlags(RF_Transactional);

				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-1"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();

				// Simulate the reinstancer replacing Object: state moves to the
				// replacement, then the old-to-new map is broadcast.
				Replacement->IntValue = Object->IntValue;
				Replacement->StringValue = Object->StringValue;
				Replacement->IntArray = Object->IntArray;
				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Object.Get(), Replacement.Get());
				FAgentUndoManagerTestAccessor::ObjectsReinstanced(*Manager, OldToNew);

				(void)Manager->AbortCaptureWindow();

				(void)TestEqual(TEXT("ReplacementIntValue"), Replacement->IntValue, 1);
				(void)TestEqual(
					TEXT("ReplacementStringValue"),
					Replacement->StringValue, TEXT("original"));
				(void)TestEqual(TEXT("ReplacementArrayNum"), Replacement->IntArray.Num(), 3);
			});

			It(TEXT("survives a Blueprint reinstance inside the window"),
				[this]
			{
				UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				if (!TestNotNull(TEXT("EditorWorld"), World) || !World) return;

				// A Blueprint actor with a native-classed component: the shape
				// whose binary transaction snapshot crashed the old design when
				// the Blueprint reinstanced mid-transaction.
				const FName BlueprintName = MakeUniqueObjectName(
					GetTransientPackage(), UBlueprint::StaticClass(), TEXT("AgentUndoSpecBP"));
				UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
					AActor::StaticClass(), GetTransientPackage(), BlueprintName,
					BPTYPE_Normal, UBlueprint::StaticClass(),
					UBlueprintGeneratedClass::StaticClass());
				if (!TestNotNull(TEXT("Blueprint"), Blueprint) || !Blueprint) return;
				FKismetEditorUtilities::CompileBlueprint(Blueprint);

				AActor* Actor = World->SpawnActor(Blueprint->GeneratedClass);
				if (!TestNotNull(TEXT("Actor"), Actor) || !Actor) return;
				USceneComponent* Component = NewObject<USceneComponent>(
					Actor, TEXT("AgentUndoSpecComponent"));
				Component->SetFlags(RF_Transactional);
				Actor->AddInstanceComponent(Component);
				Component->RegisterComponent();
				const FVector OriginalLocation(0.0, 0.0, 0.0);
				Component->SetRelativeLocation(OriginalLocation);

				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-bp"), TEXT("bp-tool")).HasValue()))
				{
					return;
				}

				Component->Modify();
				Component->SetRelativeLocation(FVector(123.0, 45.0, 6.0));

				// Change the class layout and recompile: this reinstances the
				// actor while the capture window is open.
				FEdGraphPinType BoolPinType;
				BoolPinType.PinCategory = TEXT("bool");
				(void)FBlueprintEditorUtils::AddMemberVariable(
					Blueprint, TEXT("AgentUndoSpecVar"), BoolPinType);
				FKismetEditorUtilities::CompileBlueprint(Blueprint);

				// The line that crashed the old design.
				TArray<FAgentRecordRestoreReport> Reports = Manager->AbortCaptureWindow();

				(void)TestTrue(TEXT("RollbackRan"), Reports.Num() > 0);

				// Find the surviving actor instance and its component.
				AActor* SurvivingActor = nullptr;
				for (TActorIterator<AActor> It(World); It; ++It)
				{
					if (IsValid(*It) && It->GetClass() == Blueprint->GeneratedClass.Get())
					{
						SurvivingActor = *It;
						break;
					}
				}
				if (TestNotNull(TEXT("SurvivingActor"), SurvivingActor) && SurvivingActor)
				{
					USceneComponent* SurvivingComponent = nullptr;
					for (UActorComponent* InstanceComponent :
						SurvivingActor->GetInstanceComponents())
					{
						if (InstanceComponent
							&& InstanceComponent->GetFName() == TEXT("AgentUndoSpecComponent"))
						{
							SurvivingComponent = Cast<USceneComponent>(InstanceComponent);
							break;
						}
					}
					if (TestNotNull(TEXT("SurvivingComponent"), SurvivingComponent)
						&& SurvivingComponent)
					{
						(void)TestEqual(
							TEXT("ComponentLocationRestored"),
							SurvivingComponent->GetRelativeLocation(), OriginalLocation);
					}
					(void)World->EditorDestroyActor(SurvivingActor, false);
				}
			});
		});

		Describe(TEXT("global stack mode"), [this]
		{
			AfterEach([this]
			{
				// The editor undo buffer is shared global state; clear the agent
				// transactions these specs put on it even when an assertion
				// failure exits the test body early.
				ResetEditorUndoBuffer();
			});

			It(TEXT("does not override the editor transaction buffer"), [this]
			{
				UseGlobalStackManager();
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				// The distinguishing property: no buffer swap in global mode.
				(void)TestFalse(
					TEXT("NoOverride"), FTransactionBufferManager::IsOverrideActive());
				Manager->CommitCaptureWindow();
			});

			It(TEXT("commits a tool call as a native, Ctrl+Z-able editor undo step"), [this]
			{
				UseGlobalStackManager();
				const int32 Baseline = GlobalActiveCount();
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				(void)TestEqual(TEXT("ActiveCountRose"), GlobalActiveCount(), Baseline + 1);
				ExpectMutatedState();

				// The step is on the editor's own stack, so a native undo reverts it.
				(void)TestTrue(TEXT("NativeUndoRan"), GEditor->UndoTransaction());
				ExpectInitialState();
			});

			It(TEXT("captures a single anchor at first activity; reject undoes back to it"),
				[this]
			{
				UseGlobalStackManager();
				const int32 Baseline = GlobalActiveCount();
				if (!TestTrue(TEXT("Open1"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("tool-1")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				if (!TestTrue(TEXT("Open2"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("tool-2")).HasValue()))
				{
					return;
				}
				Object->Modify();
				Object->IntValue = 4242;
				Manager->CommitCaptureWindow();

				(void)TestEqual(TEXT("TwoSteps"), GlobalActiveCount(), Baseline + 2);

				(void)Manager->UndoAllEntries(TEXT("conv-g"));

				// Undone all the way to the first window's anchor, not just tool-2.
				(void)TestEqual(TEXT("UndoneToAnchor"), GlobalActiveCount(), Baseline);
				ExpectInitialState();
			});

			It(TEXT("undoes the editor stack back to the anchor when undoing the last entry"),
				[this]
			{
				UseGlobalStackManager();
				const int32 Baseline = GlobalActiveCount();
				if (!TestTrue(TEXT("Open1"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("tool-1")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				if (!TestTrue(TEXT("Open2"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("tool-2")).HasValue()))
				{
					return;
				}
				Object->Modify();
				Object->IntValue = 4242;
				Manager->CommitCaptureWindow();

				TOptional<TArray<FAgentRecordRestoreReport>> Reports =
					Manager->UndoLastEntry(TEXT("conv-g"));

				// The shared stack has no per-entry granularity: undoing the
				// "last entry" takes everything back to the anchor.
				(void)TestTrue(TEXT("ReportsReturned"), Reports.IsSet());
				(void)TestEqual(TEXT("UndoneToAnchor"), GlobalActiveCount(), Baseline);
				ExpectInitialState();
			});

			It(TEXT("reports the packages touched above the anchor"), [this]
			{
				UseGlobalStackManager();
				UPackage* Package = CreatePackage(TEXT("/Temp/AIAssistantAgentUndoSpec"));
				if (!TestNotNull(TEXT("Package"), Package) || !Package)
				{
					return;
				}
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> PackagedObject(
					NewObject<UAIAssistantAgentUndoTestObject>(
						Package, NAME_None, RF_Transactional));

				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("test-tool")).HasValue()))
				{
					return;
				}
				PackagedObject->Modify();
				PackagedObject->IntValue = 42;
				Manager->CommitCaptureWindow();

				const TSet<FString> Packages = Manager->GetTouchedPackageNames(TEXT("conv-g"));
				(void)TestTrue(TEXT("ContainsPackage"),
					Packages.Contains(TEXT("/Temp/AIAssistantAgentUndoSpec")));
				(void)TestTrue(TEXT("OtherConversationEmpty"),
					Manager->GetTouchedPackageNames(TEXT("conv-other")).IsEmpty());
				Package->SetDirtyFlag(false);
			});

			It(TEXT("undoes interleaved human work back to the anchor on reject"), [this]
			{
				UseGlobalStackManager();
				const int32 Baseline = GlobalActiveCount();
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("agent-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				// A human edit after the agent, as its own transaction on the stack.
				{
					const FScopedTransaction HumanTxn(
						NSLOCTEXT("AIAssistantTest", "Human", "Human edit"));
					Object->Modify();
					Object->IntValue = 999;
				}
				(void)TestEqual(TEXT("AgentPlusHuman"), GlobalActiveCount(), Baseline + 2);

				(void)Manager->UndoAllEntries(TEXT("conv-g"));

				(void)TestEqual(TEXT("UndoneToAnchor"), GlobalActiveCount(), Baseline);
				ExpectInitialState();
			});

			It(TEXT("refuses reject and preserves changes when a reinstance occurred"), [this]
			{
				UseGlobalStackManager();
				const int32 Baseline = GlobalActiveCount();
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("agent-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				// A Blueprint reinstance during the agent's work poisons the stack.
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Dummy(
					NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Object.Get(), Dummy.Get());
				FAgentUndoManagerTestAccessor::ObjectsReinstanced(*Manager, OldToNew);

				// Reject must refuse to flip rather than risk a crash.
				(void)Manager->UndoAllEntries(TEXT("conv-g"));

				(void)TestEqual(TEXT("NothingUndone"), GlobalActiveCount(), Baseline + 1);
				ExpectMutatedState();
			});

			It(TEXT("notifies both the committing conversation and the anchor owner"), [this]
			{
				UseGlobalStackManager();
				if (!TestTrue(TEXT("Open1"),
					Manager->OpenCaptureWindow(TEXT("conv-owner"), TEXT("tool-1")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				TArray<FString> Notified;
				Manager->SetOnEntriesChanged(
					[&Notified](const TArray<FString>& ConversationIds)
					{
						Notified.Append(ConversationIds);
					});

				// A second conversation commits while the first owns the anchor.
				if (!TestTrue(TEXT("Open2"),
					Manager->OpenCaptureWindow(TEXT("conv-other"), TEXT("tool-2")).HasValue()))
				{
					return;
				}
				Object->Modify();
				Object->IntValue = 4242;
				Manager->CommitCaptureWindow();

				// The committing conversation's view changed, and so did the
				// anchor owner's - its rejectable range absorbed these edits.
				(void)TestTrue(
					TEXT("CommitterNotified"), Notified.Contains(TEXT("conv-other")));
				(void)TestTrue(
					TEXT("OwnerNotified"), Notified.Contains(TEXT("conv-owner")));
			});

			It(TEXT("aborts a window opened after a reinstance even though reject is poisoned"),
				[this]
			{
				UseGlobalStackManager();
				const int32 Baseline = GlobalActiveCount();
				if (!TestTrue(TEXT("Open1"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("tool-1")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				// A reinstance after the first tool call poisons the anchored
				// range, but not transactions begun afterwards.
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Dummy(
					NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Object.Get(), Dummy.Get());
				FAgentUndoManagerTestAccessor::ObjectsReinstanced(*Manager, OldToNew);

				if (!TestTrue(TEXT("Open2"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("tool-2")).HasValue()))
				{
					return;
				}
				Object->Modify();
				Object->IntValue = 4242;

				(void)Manager->AbortCaptureWindow();

				// The clean post-reinstance transaction is rolled back...
				(void)TestEqual(TEXT("WindowUndone"), GlobalActiveCount(), Baseline + 1);
				ExpectMutatedState();

				// ...while the poisoned anchored range still refuses a reject.
				(void)Manager->UndoAllEntries(TEXT("conv-g"));
				(void)TestEqual(TEXT("RejectRefused"), GlobalActiveCount(), Baseline + 1);
				ExpectMutatedState();
			});

			It(TEXT("refuses to abort a window when a reinstance occurred inside it"), [this]
			{
				UseGlobalStackManager();
				const int32 Baseline = GlobalActiveCount();
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("agent-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();

				// The reinstance lands inside the open window: the window's
				// transaction spans it and must not be flipped.
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Dummy(
					NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Object.Get(), Dummy.Get());
				FAgentUndoManagerTestAccessor::ObjectsReinstanced(*Manager, OldToNew);

				(void)Manager->AbortCaptureWindow();

				(void)TestEqual(TEXT("NothingUndone"), GlobalActiveCount(), Baseline + 1);
				ExpectMutatedState();
			});

			It(TEXT("refuses reject when the anchored transaction is gone from the buffer"),
				[this]
			{
				UseGlobalStackManager();
				// User work for the anchor to sit on, so the anchor marks a
				// real transaction (not the empty-stack bottom).
				{
					const FScopedTransaction UserTxn(
						NSLOCTEXT("AIAssistantTest", "UserBefore", "User edit before agent"));
					Object->Modify();
					Object->IntValue = 5;
				}
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("agent-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				// Simulate the buffer trimming the anchored range away (its
				// memory budget drops oldest transactions, shifting indices):
				// the marked transaction disappears without the manager's
				// lifecycle triggers firing, and new user work takes over the
				// same numeric index range.
				ResetEditorUndoBuffer();
				{
					const FScopedTransaction UserTxn(
						NSLOCTEXT("AIAssistantTest", "UserAfter", "User edit after trim"));
					Object->Modify();
					Object->IntValue = 999;
				}
				const int32 ActiveAfterTrim = GlobalActiveCount();

				AddExpectedMessage(
					TEXT("no longer in the editor's undo buffer"), ELogVerbosity::Warning,
					EAutomationExpectedMessageFlags::Contains, 0);
				(void)Manager->UndoAllEntries(TEXT("conv-g"));

				// A stale anchor must never undo work it did not span.
				(void)TestEqual(
					TEXT("NothingUndone"), GlobalActiveCount(), ActiveAfterTrim);
				(void)TestEqual(TEXT("UserValueKept"), Object->IntValue, 999);
			});

			It(TEXT("clears the anchor on a lifecycle drop so a later reject is a no-op"), [this]
			{
				UseGlobalStackManager();
				const int32 Baseline = GlobalActiveCount();
				if (!TestTrue(TEXT("Opened"),
					Manager->OpenCaptureWindow(TEXT("conv-g"), TEXT("agent-tool")).HasValue()))
				{
					return;
				}
				Object->Modify();
				MutateState();
				Manager->CommitCaptureWindow();

				FAgentUndoManagerTestAccessor::MapChange(*Manager);

				// Anchor gone: reject no longer knows where to undo to.
				(void)Manager->UndoAllEntries(TEXT("conv-g"));
				(void)TestEqual(TEXT("NoUndoAfterDrop"), GlobalActiveCount(), Baseline + 1);
				ExpectMutatedState();
			});
		});
	}
}

#endif
