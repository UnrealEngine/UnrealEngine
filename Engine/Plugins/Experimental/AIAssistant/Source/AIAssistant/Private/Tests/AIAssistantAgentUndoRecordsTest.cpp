// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/SceneComponent.h"
#include "Containers/Array.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Model.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "AIAssistantAgentUndoRecords.h"
#include "Tests/AIAssistantAgentUndoTestObjects.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	// Reference collector that records every object reported to it.
	class FAgentUndoTestReferenceCollector final : public FReferenceCollector
	{
	public:
		virtual bool IsIgnoringArchetypeRef() const override
		{
			return false;
		}

		virtual bool IsIgnoringTransient() const override
		{
			return false;
		}

		virtual void HandleObjectReference(
			UObject*& Object, const UObject* ReferencingObject,
			const FProperty* ReferencingProperty) override
		{
			if (Object)
			{
				CollectedObjects.Add(Object);
			}
		}

		TArray<UObject*> CollectedObjects;
	};

	BEGIN_DEFINE_SPEC(
		FAIAssistantAgentUndoRecordsSpec,
		"AIAssistant.Assistant.AgentUndoRecords",
		AIAssistantTest::Flags)
		TUniquePtr<FAgentUndoRecordStore> Store;
		TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Object;
		TStrongObjectPtr<UAIAssistantAgentUndoTestObject> ReferencedObject;

		// Set the test object to a known pre-capture state.
		void SetInitialState()
		{
			Object->IntValue = 1;
			Object->StringValue = TEXT("original");
			Object->IntArray = {1, 2, 3};
			Object->ObjectRef = ReferencedObject.Get();
		}

		// Mutate every property away from the pre-capture state.
		void MutateState()
		{
			Object->IntValue = 42;
			Object->StringValue = TEXT("mutated");
			Object->IntArray = {9, 8};
			Object->ObjectRef = nullptr;
		}

		// Assert every property matches the pre-capture state.
		void ExpectInitialState()
		{
			(void)TestEqual(TEXT("IntValue"), Object->IntValue, 1);
			(void)TestEqual(TEXT("StringValue"), Object->StringValue, TEXT("original"));
			(void)TestEqual(TEXT("IntArrayNum"), Object->IntArray.Num(), 3);
			if (Object->IntArray.Num() == 3)
			{
				(void)TestEqual(TEXT("IntArray0"), Object->IntArray[0], 1);
				(void)TestEqual(TEXT("IntArray2"), Object->IntArray[2], 3);
			}
			(void)TestEqual(
				TEXT("ObjectRef"),
				Object->ObjectRef.Get(), static_cast<UObject*>(ReferencedObject.Get()));
		}

		// Assert every property matches the post-mutation state.
		void ExpectMutatedState()
		{
			(void)TestEqual(TEXT("IntValue"), Object->IntValue, 42);
			(void)TestEqual(TEXT("StringValue"), Object->StringValue, TEXT("mutated"));
			(void)TestEqual(TEXT("IntArrayNum"), Object->IntArray.Num(), 2);
			(void)TestTrue(TEXT("ObjectRefCleared"), Object->ObjectRef == nullptr);
		}
	END_DEFINE_SPEC(FAIAssistantAgentUndoRecordsSpec)

	void FAIAssistantAgentUndoRecordsSpec::Define()
	{
		BeforeEach([this]
		{
			Store = MakeUnique<FAgentUndoRecordStore>();
			Object.Reset(NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
			ReferencedObject.Reset(
				NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
			SetInitialState();
		});

		AfterEach([this]
		{
			Store.Reset();
			Object.Reset();
			ReferencedObject.Reset();
		});

		Describe(TEXT("CaptureObject"), [this]
		{
			It(TEXT("captures an object once; later captures do not overwrite the pre-state"),
				[this]
			{
				(void)TestTrue(TEXT("FirstCapture"), Store->CaptureObject(Object.Get()));
				MutateState();
				(void)TestFalse(TEXT("SecondCapture"), Store->CaptureObject(Object.Get()));
				Object->IntValue = 1000;

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::Restored);
				}
				ExpectInitialState();
			});

			It(TEXT("rejects null objects"), [this]
			{
				(void)TestFalse(TEXT("NullCapture"), Store->CaptureObject(nullptr));
				(void)TestTrue(TEXT("StoreEmpty"), Store->IsEmpty());
			});

			It(TEXT("counts each captured object once"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				(void)Store->CaptureObject(Object.Get());
				(void)Store->CaptureObject(ReferencedObject.Get());
				(void)TestEqual(TEXT("Num"), Store->Num(), 2);
			});
		});

		Describe(TEXT("RestoreAll"), [this]
		{
			It(TEXT("restores all properties to the pre-capture state"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				MutateState();
				ExpectMutatedState();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::Restored);
				}
				ExpectInitialState();
			});

			It(TEXT("destroys objects marked as created during the window"), [this]
			{
				Store->MarkCreated(Object.Get());

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::DestroyedCreated);
				}
				(void)TestFalse(TEXT("ObjectDestroyed"), IsValid(Object.Get()));
			});

			It(TEXT("destroys created objects even when they were also captured"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				Store->MarkCreated(Object.Get());
				MutateState();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::DestroyedCreated);
				}
				(void)TestFalse(TEXT("ObjectDestroyed"), IsValid(Object.Get()));
			});

			It(TEXT("skips destroying a created object the user modified after commit"), [this]
			{
				Store->MarkCreated(Object.Get());
				Store->CapturePostStates();
				Object->IntValue = 7777;

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::SkippedConflict);
				}
				(void)TestTrue(TEXT("ObjectAlive"), IsValid(Object.Get()));
				(void)TestEqual(TEXT("UserValueKept"), Object->IntValue, 7777);
			});

			It(TEXT("destroys a created object left unmodified since commit"), [this]
			{
				Store->MarkCreated(Object.Get());
				Store->CapturePostStates();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::DestroyedCreated);
				}
				(void)TestFalse(TEXT("ObjectDestroyed"), IsValid(Object.Get()));
			});

			It(TEXT("resurrects objects marked garbage during the window"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				MutateState();
				Object->MarkAsGarbage();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::Restored);
				}
				(void)TestTrue(TEXT("ObjectAlive"), IsValid(Object.Get()));
				ExpectInitialState();
			});

			It(TEXT("skips objects the user modified after the recorded post-state"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				MutateState();
				Store->CapturePostStates();
				Object->IntValue = 7777;

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::SkippedConflict);
				}
				(void)TestEqual(TEXT("UserValueKept"), Object->IntValue, 7777);
			});

			It(TEXT("restores when the post-state still matches the current state"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				MutateState();
				Store->CapturePostStates();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::Restored);
				}
				ExpectInitialState();
			});

			It(TEXT("reports excluded classes without restoring them"), [this]
			{
				Store = MakeUnique<FAgentUndoRecordStore>(
					TArray<const UClass*>{UAIAssistantAgentUndoTestObject::StaticClass()});
				(void)TestTrue(TEXT("Captured"), Store->CaptureObject(Object.Get()));
				MutateState();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::SkippedExcluded);
				}
				ExpectMutatedState();
			});

			It(TEXT("reports a created object of an excluded class instead of destroying it"),
				[this]
			{
				Store = MakeUnique<FAgentUndoRecordStore>(
					TArray<const UClass*>{UAIAssistantAgentUndoTestObject::StaticClass()});
				Store->MarkCreated(Object.Get());

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::SkippedExcluded);
				}
				(void)TestTrue(TEXT("ObjectAlive"), IsValid(Object.Get()));
			});
		});

		Describe(TEXT("pending-kill rollback"), [this]
		{
			It(TEXT("skips an object that was garbage at capture but is alive at restore"),
				[this]
			{
				// Reinstancing transiently marks replacement objects garbage
				// while they are captured, so a garbage-at-capture snapshot must
				// not be applied to (or destroy) the now-live object.
				Object->MarkAsGarbage();
				(void)Store->CaptureObject(Object.Get());
				Object->ClearGarbage();
				MutateState();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::SkippedInvalid);
				}
				(void)TestTrue(TEXT("ObjectAlive"), IsValid(Object.Get()));
				ExpectMutatedState();
			});

			It(TEXT("leaves an object that stayed garbage since capture untouched"), [this]
			{
				Object->MarkAsGarbage();
				(void)Store->CaptureObject(Object.Get());
				MutateState();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::Restored);
				}
				(void)TestFalse(TEXT("StillGarbage"), IsValid(Object.Get()));
				// No property data is deserialized into a non-live object.
				ExpectMutatedState();
			});
		});

		Describe(TEXT("world object rollback"), [this]
		{
			It(TEXT("destroys a created actor through the level, not just the garbage flag"),
				[this]
			{
				UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				if (!TestNotNull(TEXT("EditorWorld"), World) || !World)
				{
					return;
				}
				AActor* Actor = World->SpawnActor<AActor>();
				if (!TestNotNull(TEXT("Actor"), Actor) || !Actor)
				{
					return;
				}
				Store->MarkCreated(Actor);

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::DestroyedCreated);
				}
				// The property that distinguishes this from a bare MarkAsGarbage:
				// the actor is pulled from the level now, not left registered with
				// the scene until an unrelated GC sweeps it.
				(void)TestFalse(
					TEXT("RemovedFromLevel"),
					World->GetCurrentLevel()->Actors.Contains(Actor));
			});

			It(TEXT("unregisters a created component instead of only flagging it garbage"),
				[this]
			{
				UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				if (!TestNotNull(TEXT("EditorWorld"), World) || !World)
				{
					return;
				}
				AActor* Owner = World->SpawnActor<AActor>();
				if (!TestNotNull(TEXT("Owner"), Owner) || !Owner)
				{
					return;
				}
				USceneComponent* Component =
					NewObject<USceneComponent>(Owner, TEXT("CreatedComponent"));
				Owner->AddInstanceComponent(Component);
				Component->RegisterComponent();
				if (!TestTrue(TEXT("Registered"), Component->IsRegistered()))
				{
					return;
				}
				Store->MarkCreated(Component);

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::DestroyedCreated);
				}
				(void)TestFalse(TEXT("Unregistered"), Component->IsRegistered());
				World->EditorDestroyActor(Owner, /*bShouldModifyLevel=*/false);
			});

			It(TEXT("reports a deleted actor as an unsupported revive rather than reviving it"),
				[this]
			{
				UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				if (!TestNotNull(TEXT("EditorWorld"), World) || !World)
				{
					return;
				}
				AActor* Actor = World->SpawnActor<AActor>();
				if (!TestNotNull(TEXT("Actor"), Actor) || !Actor)
				{
					return;
				}
				Actor->SetFlags(RF_Transactional);
				(void)Store->CaptureObject(Actor);
				// Emulate a delete during the window; the store's hard reference
				// keeps the UObject resolvable at restore time.
				Actor->MarkAsGarbage();

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome,
						EAgentRecordRestoreOutcome::SkippedDeletedWorldObject);
				}
				// Not revived into a live object that is absent from the world.
				(void)TestFalse(TEXT("NotRevived"), IsValid(Actor));

				// The garbage flag alone leaves a stale entry in the level's actor
				// list until an unrelated GC pass; tear the actor down properly so
				// no residue leaks into later tests.
				Actor->ClearGarbage();
				World->EditorDestroyActor(Actor, /*bShouldModifyLevel=*/false);
			});
		});

		Describe(TEXT("IsClassExcluded"), [this]
		{
			It(TEXT("excludes world-structure classes by default"), [this]
			{
				(void)TestTrue(
					TEXT("World"), Store->IsClassExcluded(UWorld::StaticClass()));
				(void)TestTrue(
					TEXT("Level"), Store->IsClassExcluded(ULevel::StaticClass()));
				(void)TestTrue(
					TEXT("Model"), Store->IsClassExcluded(UModel::StaticClass()));
				(void)TestFalse(
					TEXT("PlainObject"),
					Store->IsClassExcluded(UAIAssistantAgentUndoTestObject::StaticClass()));
			});

			It(TEXT("excludes subclasses of excluded classes"), [this]
			{
				Store = MakeUnique<FAgentUndoRecordStore>(
					TArray<const UClass*>{UObject::StaticClass()});
				(void)TestTrue(
					TEXT("Subclass"),
					Store->IsClassExcluded(UAIAssistantAgentUndoTestObject::StaticClass()));
			});
		});

		Describe(TEXT("AddReferencedObjects"), [this]
		{
			It(TEXT("keeps captured objects and their referenced objects reachable"), [this]
			{
				(void)Store->CaptureObject(Object.Get());

				FAgentUndoTestReferenceCollector Collector;
				Store->AddReferencedObjects(Collector);

				(void)TestTrue(
					TEXT("ObjectCollected"),
					Collector.CollectedObjects.Contains(Object.Get()));
				(void)TestTrue(
					TEXT("ReferencedObjectCollected"),
					Collector.CollectedObjects.Contains(ReferencedObject.Get()));
			});

			It(TEXT("keeps extra excluded classes reachable"), [this]
			{
				// An extra excluded class may be Blueprint-generated; without a
				// GC reference it could be collected and leave IsClassExcluded
				// comparing against a dangling pointer.
				Store = MakeUnique<FAgentUndoRecordStore>(
					TArray<const UClass*>{UAIAssistantAgentUndoTestObject::StaticClass()});

				FAgentUndoTestReferenceCollector Collector;
				Store->AddReferencedObjects(Collector);

				(void)TestTrue(
					TEXT("ExcludedClassCollected"),
					Collector.CollectedObjects.Contains(
						UAIAssistantAgentUndoTestObject::StaticClass()));
			});
		});

		Describe(TEXT("RemapReinstancedObjects"), [this]
		{
			It(TEXT("remaps a record so restore targets the replacement instance"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				MutateState();

				// Stand-in for the reinstanced object; the reinstancer carries the
				// current (mutated) state onto the replacement instance.
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Replacement(
					NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
				Replacement->IntValue = Object->IntValue;
				Replacement->StringValue = Object->StringValue;
				Replacement->IntArray = Object->IntArray;
				Replacement->ObjectRef = Object->ObjectRef;

				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Object.Get(), Replacement.Get());
				const int32 NumRemapped = Store->RemapReinstancedObjects(OldToNew);

				(void)TestEqual(TEXT("NumRemapped"), NumRemapped, 1);

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::Restored);
				}
				// The pre-capture state was applied to the replacement, not the old object.
				(void)TestEqual(TEXT("ReplacementIntValue"), Replacement->IntValue, 1);
				(void)TestEqual(
					TEXT("ReplacementStringValue"),
					Replacement->StringValue, TEXT("original"));
				(void)TestEqual(TEXT("ReplacementArrayNum"), Replacement->IntArray.Num(), 3);
			});

			It(TEXT("restores by property name across a changed class layout"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				MutateState();

				// Replacement whose class renamed StringValue, retyped IntArray,
				// dropped ObjectRef, and added bBoolValue relative to the captured
				// layout; only IntValue still matches the pre-state by name and type.
				TStrongObjectPtr<UAIAssistantAgentUndoTestReinstancedObject> Replacement(
					NewObject<UAIAssistantAgentUndoTestReinstancedObject>(
						GetTransientPackage()));
				Replacement->IntValue = 42;
				Replacement->RenamedStringValue = TEXT("live");
				Replacement->IntArray = 99;
				Replacement->bBoolValue = true;

				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Object.Get(), Replacement.Get());
				(void)TestEqual(
					TEXT("NumRemapped"), Store->RemapReinstancedObjects(OldToNew), 1);

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::Restored);
				}
				// The matching property took the pre-capture value; every property
				// the layout change orphaned kept its live value instead of being
				// clobbered by the stale snapshot.
				(void)TestEqual(TEXT("MatchedRestored"), Replacement->IntValue, 1);
				(void)TestEqual(
					TEXT("RenamedKeptLive"),
					Replacement->RenamedStringValue, TEXT("live"));
				(void)TestEqual(TEXT("RetypedKeptLive"), Replacement->IntArray, 99);
				(void)TestTrue(TEXT("AddedKeptLive"), Replacement->bBoolValue);
			});

			It(TEXT("returns zero when no captured object matches the map"), [this]
			{
				(void)Store->CaptureObject(Object.Get());

				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Unrelated(
					NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> UnrelatedReplacement(
					NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Unrelated.Get(), UnrelatedReplacement.Get());

				(void)TestEqual(
					TEXT("NumRemapped"), Store->RemapReinstancedObjects(OldToNew), 0);
			});

			It(TEXT("restores a remapped record despite post-state drift"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				MutateState();
				Store->CapturePostStates();

				// After a reinstance the replacement's live state differs from the
				// recorded post-state. A non-reinstanced record would report
				// SkippedConflict; the remap relaxes that check so rollback proceeds.
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Replacement(
					NewObject<UAIAssistantAgentUndoTestObject>(GetTransientPackage()));
				Replacement->IntValue = 5555;

				TMap<UObject*, UObject*> OldToNew;
				OldToNew.Add(Object.Get(), Replacement.Get());
				(void)Store->RemapReinstancedObjects(OldToNew);

				TArray<FAgentRecordRestoreReport> Reports = Store->RestoreAll();

				if (TestEqual(TEXT("ReportCount"), Reports.Num(), 1))
				{
					(void)TestEqual(
						TEXT("Outcome"),
						Reports[0].Outcome, EAgentRecordRestoreOutcome::Restored);
				}
				(void)TestEqual(TEXT("ReplacementRestored"), Replacement->IntValue, 1);
			});
		});

		Describe(TEXT("GetTouchedPackageNames"), [this]
		{
			It(TEXT("excludes transient-package objects"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				// The fixture objects live in the transient package, which is excluded.
				(void)TestEqual(
					TEXT("NoPackages"), Store->GetTouchedPackageNames().Num(), 0);
			});

			It(TEXT("returns the package name of a captured asset object"), [this]
			{
				UPackage* Package = CreatePackage(TEXT("/Temp/AIAssistantAgentUndoRecordsTest"));
				if (!TestNotNull(TEXT("Package"), Package) || !Package)
				{
					return;
				}
				TStrongObjectPtr<UAIAssistantAgentUndoTestObject> Asset(
					NewObject<UAIAssistantAgentUndoTestObject>(Package));
				(void)Store->CaptureObject(Asset.Get());

				(void)TestTrue(
					TEXT("PackageReported"),
					Store->GetTouchedPackageNames().Contains(
						TEXT("/Temp/AIAssistantAgentUndoRecordsTest")));
			});
		});

		Describe(TEXT("GetApproximateSizeBytes"), [this]
		{
			It(TEXT("grows after an object is captured"), [this]
			{
				const SIZE_T Before = Store->GetApproximateSizeBytes();
				(void)Store->CaptureObject(Object.Get());
				(void)TestTrue(
					TEXT("SizeGrew"), Store->GetApproximateSizeBytes() > Before);
			});
		});

		Describe(TEXT("Reset"), [this]
		{
			It(TEXT("empties the store"), [this]
			{
				(void)Store->CaptureObject(Object.Get());
				Store->Reset();
				(void)TestTrue(TEXT("Empty"), Store->IsEmpty());
				(void)TestEqual(TEXT("NoReports"), Store->RestoreAll().Num(), 0);
			});
		});
	}
}

#endif
