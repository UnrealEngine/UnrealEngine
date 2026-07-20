// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantAgentUndoRecords.h"

#include "Components/ActorComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/TransactionObjectEvent.h"
#include "Model.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/Package.h"

#include "AIAssistantLog.h"

namespace UE::AIAssistant
{
	namespace AgentUndoRecords
	{
		// Tagged-only serialization mirrors FTransaction::FObjectRecord::FWriter /
		// FReader, minus the binary mode: property data is written name-keyed so a
		// restore tolerates class-layout changes from Blueprint reinstancing.
		class FAgentTaggedWriter final : public UE::Transaction::FSerializedObjectDataWriter
		{
		public:
			explicit FAgentTaggedWriter(UE::Transaction::FSerializedObject& InSerializedObject)
				: UE::Transaction::FSerializedObjectDataWriter(InSerializedObject)
			{
				SetWantBinaryPropertySerialization(false);
				SetIsTransacting(true);
			}
		};

		class FAgentTaggedReader final : public UE::Transaction::FSerializedObjectDataReader
		{
		public:
			explicit FAgentTaggedReader(
				const UE::Transaction::FSerializedObject& InSerializedObject)
				: UE::Transaction::FSerializedObjectDataReader(InSerializedObject)
			{
				SetWantBinaryPropertySerialization(false);
				SetIsTransacting(true);
			}
		};

		// Serialize the object into or out of a record, mirroring
		// FTransaction::FObjectRecord::SerializeObject's outer-ref handling for
		// sub-object references.
		static void SerializeRecordObject(
			FArchive& Ar, UObject& Object, const UE::Transaction::FPersistentObjectRef& ObjectRef)
		{
			const bool bWasArIgnoreOuterRef = Ar.ArIgnoreOuterRef;
			if (ObjectRef.IsSubObjectReference())
			{
				Ar.ArIgnoreOuterRef = true;
			}
			Object.Serialize(Ar);
			Ar.ArIgnoreOuterRef = bWasArIgnoreOuterRef;
		}

		static bool HasAnyChange(const FTransactionObjectDeltaChange& Delta)
		{
			return Delta.bHasNameChange
				|| Delta.bHasOuterChange
				|| Delta.bHasExternalPackageChange
				|| Delta.bHasPendingKillChange
				|| Delta.bHasNonPropertyChanges
				|| Delta.ChangedProperties.Num() > 0;
		}

		static TArray<TObjectPtr<const UClass>> GetDefaultExcludedClasses()
		{
			// World-structure objects are unsafe to restore from snapshots
			// regardless of reinstancing: ULevel/UModel restores have crashed on
			// render-resource state. Identity-only records let the rollback report
			// the gap instead of applying a stale snapshot.
			return {UWorld::StaticClass(), ULevel::StaticClass(), UModel::StaticClass()};
		}

		// Owning long package name for pending-file reporting; empty for objects
		// whose package is not user content (transient, script).
		static FString GetReportablePackageName(const UObject& Object)
		{
			const UPackage* Package = Object.GetPackage();
			if (!Package || Package == GetTransientPackage())
			{
				return FString();
			}
			FString PackageName = Package->GetPathName();
			if (PackageName.StartsWith(TEXT("/Script/")))
			{
				return FString();
			}
			return PackageName;
		}

		// Destroy an object to roll back its existence. Actors and components
		// need lifecycle-aware teardown - a bare MarkAsGarbage leaves them in
		// the level and registered with the render/physics scenes (a live
		// zombie until the next GC); route them through the editor teardown
		// that unregisters and removes them. A plain object has no existence
		// beyond its property block, so the flag suffices.
		static void DestroyObjectForRollback(UObject& Object)
		{
			if (!IsValid(&Object))
			{
				return;
			}
			if (AActor* Actor = Cast<AActor>(&Object))
			{
				if (UWorld* World = Actor->GetWorld())
				{
					World->EditorDestroyActor(Actor, /*bShouldModifyLevel=*/false);
				}
				else
				{
					Actor->MarkAsGarbage();
				}
			}
			else if (UActorComponent* Component = Cast<UActorComponent>(&Object))
			{
				Component->DestroyComponent();
			}
			else
			{
				Object.MarkAsGarbage();
			}
		}

		// Rewrites references at replaced instances, mirroring the collector
		// UTransBuffer::OnObjectsReinstanced runs over its own records.
		class FAgentReinstanceRemapCollector final : public FReferenceCollector
		{
		public:
			explicit FAgentReinstanceRemapCollector(
				const TMap<UObject*, UObject*>& InOldToNewInstances)
				: OldToNewInstances(InOldToNewInstances)
			{
			}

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
				if (UObject* const* Replacement = OldToNewInstances.Find(Object))
				{
					Object = *Replacement;
					++NumRemapped;
				}
			}

			int32 NumRemapped = 0;

		private:
			const TMap<UObject*, UObject*>& OldToNewInstances;
		};
	}

	FAgentUndoRecordStore::FAgentUndoRecordStore()
		: ExcludedClasses(AgentUndoRecords::GetDefaultExcludedClasses())
	{
	}

	FAgentUndoRecordStore::FAgentUndoRecordStore(TArray<const UClass*> InExtraExcludedClasses)
		: ExcludedClasses(AgentUndoRecords::GetDefaultExcludedClasses())
	{
		ExcludedClasses.Append(InExtraExcludedClasses);
	}

	bool FAgentUndoRecordStore::CaptureObject(UObject* Object)
	{
		check(IsInGameThread());
		if (!Object)
		{
			return false;
		}
		if (RecordIndexByObject.Contains(FObjectKey(Object)))
		{
			return false;
		}

		FAgentObjectRecord& Record = AddRecord(*Object);
		if (!Record.bExcluded)
		{
			AgentUndoRecords::FAgentTaggedWriter Writer(Record.PreState);
			AgentUndoRecords::SerializeRecordObject(Writer, *Object, Record.ObjectRef);
		}
		return true;
	}

	void FAgentUndoRecordStore::MarkCreated(UObject* Object)
	{
		check(IsInGameThread());
		if (!Object)
		{
			return;
		}

		if (FAgentObjectRecord* Existing = FindRecord(Object))
		{
			Existing->bCreatedInWindow = true;
			return;
		}

		AddRecord(*Object).bCreatedInWindow = true;
	}

	FAgentUndoRecordStore::FAgentObjectRecord& FAgentUndoRecordStore::AddRecord(UObject& Object)
	{
		TUniquePtr<FAgentObjectRecord> Record = MakeUnique<FAgentObjectRecord>();
		Record->ObjectRef = UE::Transaction::FPersistentObjectRef(&Object);
		Record->Info.SetObject(&Object);
		Record->ObjectPathAtCapture = Object.GetPathName();
		Record->PackageNameAtCapture = AgentUndoRecords::GetReportablePackageName(Object);
		Record->bExcluded = IsClassExcluded(Object.GetClass());
		RecordIndexByObject.Add(FObjectKey(&Object), Records.Num());
		return *Records.Add_GetRef(MoveTemp(Record));
	}

	void FAgentUndoRecordStore::CapturePostStates()
	{
		check(IsInGameThread());
		for (const TUniquePtr<FAgentObjectRecord>& Record : Records)
		{
			if (Record->bExcluded)
			{
				continue;
			}
			UObject* Object = Record->ObjectRef.Get();
			if (!Object)
			{
				continue;
			}
			Record->PostState = UE::Transaction::DiffUtil::GetDiffableObject(Object);
		}
	}

	TArray<FAgentRecordRestoreReport> FAgentUndoRecordStore::RestoreAll()
	{
		check(IsInGameThread());
		TArray<FAgentRecordRestoreReport> Reports;
		Reports.Reserve(Records.Num());
		for (int32 RecordIndex = Records.Num() - 1; RecordIndex >= 0; --RecordIndex)
		{
			Reports.Add(RestoreRecord(*Records[RecordIndex]));
		}
		return Reports;
	}

	FAgentRecordRestoreReport FAgentUndoRecordStore::RestoreRecord(FAgentObjectRecord& Record)
	{
		FAgentRecordRestoreReport Report;
		Report.ObjectPath = Record.ObjectPathAtCapture;

		UObject* Object = Record.ObjectRef.Get();
		if (!Object)
		{
			UE_LOGF(LogAIAssistant, Warning,
				"Agent undo: could not resolve '%ls'; skipping restore",
				*Record.ObjectPathAtCapture);
			Report.Outcome = EAgentRecordRestoreOutcome::SkippedInvalid;
			return Report;
		}

		// Exclusion wins over every other disposition - including creation in
		// the window. Destroying a live world-structure object (e.g. a level a
		// tool created) without its proper teardown is exactly the unsafety
		// the exclusion exists to prevent.
		if (Record.bExcluded)
		{
			UE_LOGF(LogAIAssistant, Warning,
				"Agent undo: '%ls' has an excluded class (%ls); its changes were not rolled back",
				*Record.ObjectPathAtCapture, *Object->GetClass()->GetName());
			Report.Outcome = EAgentRecordRestoreOutcome::SkippedExcluded;
			return Report;
		}

		if (Record.bCreatedInWindow)
		{
			// A created object the user modified after commit is theirs now;
			// destroying it would take their edits with it.
			if (HasEditsSincePostState(Record, *Object))
			{
				UE_LOGF(LogAIAssistant, Log,
					"Agent undo: created object '%ls' was modified after the agent's "
					"change; skipping its destruction to protect those edits",
					*Record.ObjectPathAtCapture);
				Report.Outcome = EAgentRecordRestoreOutcome::SkippedConflict;
				return Report;
			}
			AgentUndoRecords::DestroyObjectForRollback(*Object);
			Report.Outcome = EAgentRecordRestoreOutcome::DestroyedCreated;
			return Report;
		}

		// A class left behind by reinstancing (REINST_/SKEL_) must never be
		// deserialized into; the replacement instance has its own record via the
		// reinstance remap.
		if (Object->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			UE_LOGF(LogAIAssistant, Warning,
				"Agent undo: '%ls' has a superseded class (%ls); skipping restore",
				*Record.ObjectPathAtCapture, *Object->GetClass()->GetName());
			Report.Outcome = EAgentRecordRestoreOutcome::SkippedInvalid;
			return Report;
		}

		// Protect user edits: with a committed post-state on record, any drift
		// between it and the current state means someone else touched the object.
		if (HasEditsSincePostState(Record, *Object))
		{
			UE_LOGF(LogAIAssistant, Log,
				"Agent undo: '%ls' was modified after the agent's change; "
				"skipping restore to protect those edits",
				*Record.ObjectPathAtCapture);
			Report.Outcome = EAgentRecordRestoreOutcome::SkippedConflict;
			return Report;
		}

		// A record captured while its object was garbage is never deserialized.
		// A still-garbage object already matches the snapshot, and one alive at
		// restore must be left alone: garbage-at-capture does not mean the
		// object should be garbage after rollback (Blueprint reinstancing
		// transiently marks replacement objects garbage while they are
		// captured), so the snapshot cannot be applied or acted on safely.
		if (Record.Info.bIsPendingKill)
		{
			if (IsValid(Object))
			{
				UE_LOGF(LogAIAssistant, Log,
					"Agent undo: '%ls' was garbage when captured but is alive now; "
					"skipping restore",
					*Record.ObjectPathAtCapture);
				Report.Outcome = EAgentRecordRestoreOutcome::SkippedInvalid;
				return Report;
			}
			Report.Outcome = EAgentRecordRestoreOutcome::Restored;
			return Report;
		}

		// An object deleted during the window is still alive here (this store
		// holds a hard reference); bring it back before applying state.
		if (!IsValid(Object))
		{
			// Reviving a plain object is just clearing the garbage flag. An actor
			// or component would also need re-adding to its level and re-running
			// registration/construction, which this store cannot do (the level is
			// on the excluded world-structure classes). Report the gap rather than
			// leave a live object that is absent from the world.
			if (Object->IsA<AActor>() || Object->IsA<UActorComponent>())
			{
				UE_LOGF(LogAIAssistant, Warning,
					"Agent undo: '%ls' is a deleted %ls; reviving world objects is not "
					"supported, leaving it removed",
					*Record.ObjectPathAtCapture, *Object->GetClass()->GetName());
				Report.Outcome = EAgentRecordRestoreOutcome::SkippedDeletedWorldObject;
				return Report;
			}
			Object->ClearGarbage();
		}

		Object->PreEditUndo();
		{
			AgentUndoRecords::FAgentTaggedReader Reader(Record.PreState);
			AgentUndoRecords::SerializeRecordObject(Reader, *Object, Record.ObjectRef);
		}
		Object->PostEditUndo();

		Report.Outcome = EAgentRecordRestoreOutcome::Restored;
		return Report;
	}

	bool FAgentUndoRecordStore::HasEditsSincePostState(
		const FAgentObjectRecord& Record, UObject& Object) const
	{
		// After a reinstance the layout change itself produces drift, so the
		// check would always fire; treat remapped records as conflict-free (the
		// tagged pre-state applies by name against the replacement's layout).
		if (!Record.PostState.IsSet() || Record.bReinstancedSinceCapture)
		{
			return false;
		}
		const UE::Transaction::FDiffableObject CurrentState =
			UE::Transaction::DiffUtil::GetDiffableObject(&Object);
		const FTransactionObjectDeltaChange Delta =
			UE::Transaction::DiffUtil::GenerateObjectDiff(
				Record.PostState.GetValue(), CurrentState);
		return AgentUndoRecords::HasAnyChange(Delta);
	}

	int32 FAgentUndoRecordStore::Num() const
	{
		return Records.Num();
	}

	bool FAgentUndoRecordStore::IsEmpty() const
	{
		return Records.IsEmpty();
	}

	void FAgentUndoRecordStore::Reset()
	{
		check(IsInGameThread());
		Records.Reset();
		RecordIndexByObject.Reset();
	}

	bool FAgentUndoRecordStore::IsClassExcluded(const UClass* Class) const
	{
		if (!Class)
		{
			return false;
		}
		for (const UClass* ExcludedClass : ExcludedClasses)
		{
			if (Class->IsChildOf(ExcludedClass))
			{
				return true;
			}
		}
		return false;
	}

	TSet<FString> FAgentUndoRecordStore::GetTouchedPackageNames() const
	{
		TSet<FString> PackageNames;
		for (const TUniquePtr<FAgentObjectRecord>& Record : Records)
		{
			if (!Record->PackageNameAtCapture.IsEmpty())
			{
				PackageNames.Add(Record->PackageNameAtCapture);
			}
		}
		return PackageNames;
	}

	int32 FAgentUndoRecordStore::RemapReinstancedObjects(
		const TMap<UObject*, UObject*>& OldToNewInstances)
	{
		check(IsInGameThread());
		if (OldToNewInstances.IsEmpty() || Records.IsEmpty())
		{
			return 0;
		}

		int32 NumRemappedRecords = 0;
		for (const TUniquePtr<FAgentObjectRecord>& Record : Records)
		{
			AgentUndoRecords::FAgentReinstanceRemapCollector Collector(OldToNewInstances);
			Record->ObjectRef.AddReferencedObjects(Collector);
			const bool bRecordObjectRemapped = Collector.NumRemapped > 0;
			for (UE::Transaction::FPersistentObjectRef& ReferencedObject :
				Record->PreState.ReferencedObjects)
			{
				ReferencedObject.AddReferencedObjects(Collector);
			}
			if (Record->PostState.IsSet())
			{
				Record->PostState->ObjectArchetype.AddReferencedObjects(Collector);
			}
			if (bRecordObjectRemapped)
			{
				Record->bReinstancedSinceCapture = true;
				++NumRemappedRecords;
			}
		}

		// Re-key the first-touch map: remapped records now resolve to the
		// replacement instances.
		RecordIndexByObject.Reset();
		for (int32 RecordIndex = 0; RecordIndex < Records.Num(); ++RecordIndex)
		{
			if (const UObject* Object = Records[RecordIndex]->ObjectRef.Get())
			{
				RecordIndexByObject.Add(FObjectKey(Object), RecordIndex);
			}
		}
		return NumRemappedRecords;
	}

	SIZE_T FAgentUndoRecordStore::GetApproximateSizeBytes() const
	{
		SIZE_T TotalBytes = 0;
		for (const TUniquePtr<FAgentObjectRecord>& Record : Records)
		{
			TotalBytes += static_cast<SIZE_T>(Record->PreState.SerializedData.Num());
			if (Record->PostState.IsSet())
			{
				TotalBytes += static_cast<SIZE_T>(Record->PostState->SerializedData.Num());
			}
		}
		return TotalBytes;
	}

	void FAgentUndoRecordStore::AddReferencedObjects(FReferenceCollector& Collector)
	{
		// Extra excluded classes may be Blueprint-generated; keep them alive so
		// IsClassExcluded never compares against a collected class.
		Collector.AddReferencedObjects(ExcludedClasses);
		for (const TUniquePtr<FAgentObjectRecord>& Record : Records)
		{
			Record->ObjectRef.AddReferencedObjects(Collector);
			for (UE::Transaction::FPersistentObjectRef& ReferencedObject :
				Record->PreState.ReferencedObjects)
			{
				ReferencedObject.AddReferencedObjects(Collector);
			}
			if (Record->PostState.IsSet())
			{
				Record->PostState->ObjectArchetype.AddReferencedObjects(Collector);
			}
		}
	}

	FString FAgentUndoRecordStore::GetReferencerName() const
	{
		return TEXT("UE::AIAssistant::FAgentUndoRecordStore");
	}

	FAgentUndoRecordStore::FAgentObjectRecord* FAgentUndoRecordStore::FindRecord(
		const UObject* Object)
	{
		const int32* Index = RecordIndexByObject.Find(FObjectKey(Object));
		return Index ? Records[*Index].Get() : nullptr;
	}

} // namespace UE::AIAssistant
