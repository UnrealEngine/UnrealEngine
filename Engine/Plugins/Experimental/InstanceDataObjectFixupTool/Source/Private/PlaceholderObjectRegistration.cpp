// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlaceholderObjectRegistration.h"

#include "Containers/Array.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/TransactionObjectEvent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TedsTypeInfoModule.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace UE::InstanceDataObjectFixupTool::Placeholders::Private
{
	static bool ShouldBeTagged(const UObject* Object)
	{
		if (!IsValid(Object)
			|| Object->HasAnyFlags(RF_ClassDefaultObject | RF_Transient)
			|| !UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Object))
		{
			return false;
		}

		// A subobject placeholder stays alive after its owner is deleted (reachable via the transaction buffer),
		// so a deleted owner is only detectable as a garbage outer up the chain.
		// In that case treat the placeholder as no longer owned and untag it.
		for (const UObject* Outer = Object->GetOuter(); Outer != nullptr; Outer = Outer->GetOuter())
		{
			if (!IsValid(Outer))
			{
				return false;
			}

			// Exclude objects in the transient package (e.g. thumbnail previews, reinstancer trash) and in PIE packages.
			if (const UPackage* Package = Cast<UPackage>(Outer))
			{
				return Package != GetTransientPackage() && !Package->HasAnyPackageFlags(PKG_PlayInEditor);
			}
		}

		return false;
	}
}

void FPlaceholderObjectRegistration::Register(UE::Editor::DataStorage::ICoreProvider& InDataStorage, UE::Editor::DataStorage::ICompatibilityProvider& InDataStorageCompatibility)
{
	if (bIsRegistered)
	{
		return;
	}
	bIsRegistered = true;

	DataStorage = &InDataStorage;
	DataStorageCompatibility = &InDataStorageCompatibility;

	RegisterQueries();

	ObjectConstructedHandle = FCoreUObjectDelegates::OnObjectConstructed.AddRaw(this, &FPlaceholderObjectRegistration::OnObjectConstructed);
	ObjectTransactedHandle = FCoreUObjectDelegates::OnObjectTransacted.AddRaw(this, &FPlaceholderObjectRegistration::OnObjectTransacted);
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(this, &FPlaceholderObjectRegistration::OnObjectsReplaced);
	DataStorageUpdateHandle = DataStorage->OnUpdate().AddRaw(this, &FPlaceholderObjectRegistration::OnDataStorageUpdate);

	TagExistingPlaceholders();
}

void FPlaceholderObjectRegistration::Unregister()
{
	using namespace UE::Editor::DataStorage;

	if (!bIsRegistered)
	{
		return;
	}
	bIsRegistered = false;

	FCoreUObjectDelegates::OnObjectConstructed.Remove(ObjectConstructedHandle);
	ObjectConstructedHandle.Reset();
	FCoreUObjectDelegates::OnObjectTransacted.Remove(ObjectTransactedHandle);
	ObjectTransactedHandle.Reset();
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	ObjectsReplacedHandle.Reset();

	// At module shutdown data storage may already be gone.
	if (GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName) == DataStorage)
	{
		DataStorage->OnUpdate().Remove(DataStorageUpdateHandle);

		// Unregistration can occur in response to dynamic cvar changes so explicitly remove the tag from all rows.
		TArray<RowHandle> TaggedRows;
		DataStorage->RunQuery(TaggedRowsQueryHandle, [&TaggedRows](const FQueryDescription&, IDirectQueryContext& Context)
		{
			TaggedRows.Append(Context.GetRowHandles());
		});
		for (const RowHandle Row : TaggedRows)
		{
			DataStorage->RemoveColumns<FTypedElementPropertyBagPlaceholderTag>(Row);
		}

		DataStorage->UnregisterQuery(UntagRowsQueryHandle);
		DataStorage->UnregisterQuery(TaggedRowsQueryHandle);
	}

	DataStorageUpdateHandle.Reset();
	UntagRowsQueryHandle = InvalidQueryHandle;
	TaggedRowsQueryHandle = InvalidQueryHandle;

	PendingPlaceholderObjects.Empty();
	PendingUndoneObjects.Empty();
	DataStorage = nullptr;
	DataStorageCompatibility = nullptr;
}

void FPlaceholderObjectRegistration::RegisterQueries()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::InstanceDataObjectFixupTool::Placeholders::Private;

	if (TaggedRowsQueryHandle == InvalidQueryHandle)
	{
		TaggedRowsQueryHandle = DataStorage->RegisterQuery(
			Select()
				.ReadOnly<FTypedElementUObjectColumn>()
			.Where()
				.All<FTypedElementPropertyBagPlaceholderTag>()
			.Compile());
	}

	if (UntagRowsQueryHandle == InvalidQueryHandle)
	{
		// Placeholders that are subobjects of a deleted object stay alive and reachable through the transaction buffer.
		// Check each placeholder every tick to consider if it should still be tagged and if not then remove the tag.
		UntagRowsQueryHandle = DataStorage->RegisterQuery(
			Select(
				TEXT("Untag placeholder rows whose object no longer qualifies"),
				FProcessor(EQueryTickPhase::PrePhysics, DataStorage->GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
					.SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
				{
					if (!ShouldBeTagged(ObjectColumn.Object.Get()))
					{
						Context.RemoveColumns<FTypedElementPropertyBagPlaceholderTag>(Row);
					}
				})
			.Where()
				.All<FTypedElementPropertyBagPlaceholderTag>()
			.Compile());
	}
}

void FPlaceholderObjectRegistration::OnObjectConstructed(UObject* Object)
{
	// This can be called from the loading thread and for an object that is still loading.
	// Test if the object is a placeholder and if so then enqueue it only.
	if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Object))
	{
		PendingPlaceholderObjects.Enqueue(FWeakObjectPtr(Object));
	}
}

void FPlaceholderObjectRegistration::OnObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event)
{
	// Undo resurrects a deleted object in place, so its placeholders are not constructed again but should be tagged.
	if (Event.GetEventType() == ETransactionObjectEventType::UndoRedo
		&& Event.HasPendingKillChange()
		&& IsValid(Object))
	{
		PendingUndoneObjects.Enqueue(FWeakObjectPtr(Object));
	}
}

void FPlaceholderObjectRegistration::OnObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
{
	using namespace UE::Editor::DataStorage;

	TRACE_CPUPROFILER_EVENT_SCOPE(FPlaceholderObjectRegistration::OnObjectsReplaced);

	for (const TPair<UObject*, UObject*>& Pair : OldToNewInstanceMap)
	{
		const UObject* OldObject = Pair.Key;
		if (!UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(OldObject))
		{
			continue;
		}

		const RowHandle Row = DataStorageCompatibility->FindRowWithCompatibleObject(OldObject);
		if (DataStorage->IsRowAvailable(Row) && DataStorage->HasColumns<FTypedElementPropertyBagPlaceholderTag>(Row))
		{
			DataStorage->RemoveColumns<FTypedElementPropertyBagPlaceholderTag>(Row);
		}
	}
}

void FPlaceholderObjectRegistration::OnDataStorageUpdate()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPlaceholderObjectRegistration::OnDataStorageUpdate);

	FWeakObjectPtr Pending;
	
	// Drain the pending queue first so that any placeholders we defer are not considered again until the next update.
	TArray<FWeakObjectPtr> PendingPlaceholderObjectsThisUpdate;
	while (PendingPlaceholderObjects.Dequeue(Pending))
	{
		PendingPlaceholderObjectsThisUpdate.Add(Pending);
	}

	for (const FWeakObjectPtr& WeakObject : PendingPlaceholderObjectsThisUpdate)
	{
		if (UObject* Object = WeakObject.Get())
		{
			TagPlaceholderOrDeferIfLoading(Object);
		}
	}

	while (PendingUndoneObjects.Dequeue(Pending))
	{
		if (UObject* Owner = Pending.Get())
		{
			TagPlaceholderOrDeferIfLoading(Owner);

			ForEachObjectWithOuter(Owner, [this](UObject* Subobject)
			{
				TagPlaceholderOrDeferIfLoading(Subobject);
			}, EGetObjectsFlags::IncludeNestedObjects, RF_ClassDefaultObject | RF_Transient, EInternalObjectFlags::Garbage);
		}
	}
}

void FPlaceholderObjectRegistration::TagPlaceholder(TNotNull<UObject*> PlaceholderObject)
{
	using namespace UE::Editor::DataStorage;

	// Ensure that the placeholder type is added to TEDS type info.
	// Placeholder types are created when loading and not necessarily followed by a call to FTedsTypeInfoModule::RefreshTypeInfo()
	if (UE::Editor::DataStorage::TypeInfo::FTedsTypeInfoModule* TypeInfoModule = UE::Editor::DataStorage::TypeInfo::FTedsTypeInfoModule::Get())
	{
		TypeInfoModule->AddTypeInfo(PlaceholderObject->GetClass());
	}

	RowHandle PlaceholderObjectRow = DataStorageCompatibility->FindRowWithCompatibleObject(PlaceholderObject);
	if (!DataStorage->IsRowAvailable(PlaceholderObjectRow))
	{
		PlaceholderObjectRow = DataStorageCompatibility->AddCompatibleObject(PlaceholderObject);
	}

	// Ensure that the object row is tagged as a placeholder even if it was already available in TEDS
	DataStorage->AddColumn<FTypedElementPropertyBagPlaceholderTag>(PlaceholderObjectRow);
}

void FPlaceholderObjectRegistration::TagPlaceholderOrDeferIfLoading(TNotNull<UObject*> Object)
{
	using namespace UE::InstanceDataObjectFixupTool::Placeholders::Private;

	// An object that is still loading is retried next update rather than inspected now:
	// The loading thread is still writing flags, so ShouldBeTagged is only authoritative
	// once the async-loading flags clear. TEDS compat also defers row assignment for loading objects.
	if (Object->HasAnyInternalFlags(EInternalObjectFlags_AsyncLoading))
	{
		PendingPlaceholderObjects.Enqueue(FWeakObjectPtr(Object));
	}
	else if (ShouldBeTagged(Object))
	{
		TagPlaceholder(Object);
	}
}

void FPlaceholderObjectRegistration::TagExistingPlaceholders()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPlaceholderObjectRegistration::TagExistingPlaceholders);

	for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
	{
		if (!UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(*ClassIt))
		{
			continue;
		}

		constexpr bool bIncludeDerivedClasses = false;
		ForEachObjectOfClass(*ClassIt, [this](UObject* Object)
		{
			TagPlaceholderOrDeferIfLoading(Object);
		}, bIncludeDerivedClasses, RF_ClassDefaultObject | RF_Transient, EInternalObjectFlags::Garbage);
	}
}
