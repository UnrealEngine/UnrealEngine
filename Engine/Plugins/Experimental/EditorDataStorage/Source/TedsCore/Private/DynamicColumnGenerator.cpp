// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DynamicColumnGenerator.h"

#include "AssetDefinitionDefault.h"
#include "TypedElementDataStorageSharedColumn.h"
#include "DataStorage/CommonTypes.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementColumnUtils.h"
#include "Kismet2/ReloadUtilities.h"
#include "Queries/TypedElementExtendedQueryStore.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "Mass/EntityManager.h"
#include "MassCoreModuleState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DynamicColumnGenerator)

namespace UE::Editor::DataStorage
{
	void FDynamicColumnGenerator::SetQueryStore(FExtendedQueryStore& InQueryStore)
	{
		QueryStore = &InQueryStore;
	}

	FDynamicColumnGenerator::~FDynamicColumnGenerator()
	{
		check(IsInGameThread());
		for (const FGeneratedColumnRecord& Record : GeneratedColumnData)
		{
			Record.Type->RemoveFromRoot();
		}
		// Unrooting the package last lets it and the structs it owns collect together.
		if (DynamicColumnPackage != nullptr)
		{
			DynamicColumnPackage->RemoveFromRoot();
		}
	}

	FDynamicColumnGeneratorInfo FDynamicColumnGenerator::GenerateColumn(const UScriptStruct& Template, const FName& Identifier)
	{
		if (!ensureMsgf(!Identifier.IsNone(), TEXT("Identifier cannot be None")))
		{
			return FDynamicColumnGeneratorInfo
			{
				.Type = nullptr,
				.Template = nullptr,
				.Identifier = FName()
			};
		}

		const FTemplateIdKey Key
		{
			.Template = Template,
			.Identifier = Identifier,
		};

		// Hot path: shared read lock. This avoids write contention for already-registered columns.
		{
			UE::TReadScopeLock ReadLock(RWLock);
			if (const int32* GeneratedColumnIndex = TemplateIdLookup.Find(Key))
			{
				const FGeneratedColumnRecord& Record = GeneratedColumnData[*GeneratedColumnIndex];
				return FDynamicColumnGeneratorInfo
				{
					.Type = Record.Type,
					.Template = Record.Template,
					.Identifier = Record.Identifier
				};
			}
		}

		checkf(Template.IsChildOf(FColumn::StaticStruct()) ||
			Template.IsChildOf(FTag::StaticStruct()) ||
			Template.IsChildOf(FTedsSharedColumn::StaticStruct()),
			TEXT("Template struct [%s] must derive from Column, Tag or SharedColumn"), *Template.GetName());
		checkf(ColumnUtils::IsDynamicTemplate(&Template),
			TEXT("Template struct [%s] must be declared with 'meta=(EditorDataStorage_DynamicColumnTemplate)'"), *Template.GetName());
		checkf(Template.GetCppStructOps() != nullptr && Template.IsNative(), TEXT("Can only create column from native struct"));

		// Build the object name before acquiring any lock — purely const string operations.
		TStringBuilder<256> ObjectNameBuilder;
		ObjectNameBuilder.Append(Template.GetName());
		ObjectNameBuilder.Append(TEXT("::"));
		ObjectNameBuilder.Append(Identifier.ToString());
		const FName ObjectName = FName(ObjectNameBuilder);

		// GCGuard before the write lock so a GC wait does not stall hot-path readers. The write lock serializes
		// NewObject, keeping ObjectName unique in the package.
		FGCScopeGuard GCGuard;
		UE::TWriteScopeLock WriteLock(RWLock);

		// Another thread may have created the column while we waited for either lock.
		if (const int32* GeneratedColumnIndex = TemplateIdLookup.Find(Key))
		{
			const FGeneratedColumnRecord& Record = GeneratedColumnData[*GeneratedColumnIndex];
			return FDynamicColumnGeneratorInfo
			{
				.Type = Record.Type,
				.Template = Record.Template,
				.Identifier = Record.Identifier
			};
		}

		// Rooted so the package outlives GC independently of the structs it owns.
		if (DynamicColumnPackage == nullptr)
		{
			DynamicColumnPackage = NewObject<UPackage>(nullptr, TEXT("/Engine/TedsDynamicColumns"), RF_Transient);
			DynamicColumnPackage->AddToRoot();
			// NewObject sets Async off the game thread; leaving it set would trip CancelAsyncLoading.
			DynamicColumnPackage->AtomicallyClearInternalFlags(EInternalObjectFlags::Async);
		}

		UTedsDynamicColumn* NewScriptStruct = NewObject<UTedsDynamicColumn>(DynamicColumnPackage, ObjectName);
		NewScriptStruct->SetIdentifier(Identifier);
		// FDynamicColumnGenerator is not a UObject, so it cannot keep these alive by reference.
		NewScriptStruct->AddToRoot();
		// Must precede PrepareCppStructOps, which takes the template's CppStructOps from the super struct.
		NewScriptStruct->SetSuperStruct(&const_cast<UScriptStruct&>(Template));
		NewScriptStruct->Bind();
		NewScriptStruct->PrepareCppStructOps();
		// GCGuard keeps the UClass pointers StaticLink reads stable.
		NewScriptStruct->StaticLink(true);
		// NewObject sets Async off the game thread; leaving it set would trip CancelAsyncLoading.
		NewScriptStruct->AtomicallyClearInternalFlags(EInternalObjectFlags::Async);

		// Under the write lock, so no reader sees a record that is missing from a lookup.
		const int32 Index = GeneratedColumnData.Emplace(FGeneratedColumnRecord
		{
			.Identifier = Identifier,
			.Template = &Template,
			.Type = NewScriptStruct
		});
		TemplateIdLookup.Add(Key, Index);
		GeneratedTypeLookup.Add(NewScriptStruct, Index);

		// Deferred because the query store is game-thread only. The struct itself is already usable.
		ActivePendingQueryStoreNotifications->Add(Index);

		// The next entity manager to initialize registers the new struct with Mass, ahead of its first use.
		UE::Mass::Private::MarkElementTypeSweepPending();

		return FDynamicColumnGeneratorInfo
		{
			.Type = NewScriptStruct,
			.Template = &Template,
			.Identifier = Identifier
		};
	}

	void FDynamicColumnGenerator::DrainPendingQueryStoreNotifications()
	{
		check(IsInGameThread());

		if (HasPendingQueryStoreNotifications())
		{
			TArray<int32>* Draining;
			{
				UE::TWriteScopeLock WriteLock(RWLock);
				Draining = ActivePendingQueryStoreNotifications;
				ActivePendingQueryStoreNotifications = (Draining == &PendingQueryStoreNotifications[0])
					? &PendingQueryStoreNotifications[1]
					: &PendingQueryStoreNotifications[0];
			}

			// Resolving needs the lock since a concurrent GenerateColumn can reallocate GeneratedColumnData.
			// Notifying must not hold it: the query store is free to generate further columns, which land in
			// the buffer swapped in above. Inline storage because the per-frame count is small.
			TArray<FDynamicColumnGeneratorInfo, TInlineAllocator<16>> ToNotify;
			ToNotify.Reserve(Draining->Num());
			{
				UE::TReadScopeLock ReadLock(RWLock);
				for (const int32 Index : *Draining)
				{
					const FGeneratedColumnRecord& Record = GeneratedColumnData[Index];
					ToNotify.Add(FDynamicColumnGeneratorInfo
						{
							.Type = Record.Type,
							.Template = Record.Template,
							.Identifier = Record.Identifier
						});
				}
			}
			// Emptied even without a query store, or FEnvironment::FlushCommands would spin on it.
			Draining->Reset();

			if (QueryStore)
			{
				for (const FDynamicColumnGeneratorInfo& Info : ToNotify)
				{
					QueryStore->NotifyNewDynamicColumn(Info);
				}
			}
		}
	}

	bool FDynamicColumnGenerator::HasPendingQueryStoreNotifications() const
	{
		UE::TReadScopeLock ReadLock(RWLock);
		return !ActivePendingQueryStoreNotifications->IsEmpty();
	}

	void FDynamicColumnGenerator::ForEachDynamicColumn(const UScriptStruct& Template, TFunctionRef<void(const FDynamicColumnGeneratorInfo&)> Callback) const
	{
		UE::TReadScopeLock ReadLock(RWLock);

		for (const FGeneratedColumnRecord& Record : GeneratedColumnData)
		{
			if (Record.Type->IsChildOf(&Template))
			{
				Callback(FDynamicColumnGeneratorInfo
					{
						.Type = Record.Type,
						.Template = Record.Template,
						.Identifier = Record.Identifier
					});
			}
		}
	}

	const UScriptStruct* FDynamicColumnGenerator::FindByTemplateId(const UScriptStruct& Template, const FName& Identifier) const
	{
		UE::TReadScopeLock ReadLock(RWLock);

		const int32* IndexPtr = TemplateIdLookup.Find(FTemplateIdKey{
			.Template = Template,
			.Identifier = Identifier
			});
		if (IndexPtr)
		{
			return GeneratedColumnData[*IndexPtr].Type;
		}
		return nullptr;
	}

	bool FDynamicColumnGenerator::FindByGeneratedType(const UScriptStruct& GeneratedType, FDynamicColumnGeneratorInfo& Out) const
	{
		UE::TReadScopeLock ReadLock(RWLock);

		const int32* IndexPtr = GeneratedTypeLookup.Find(&GeneratedType);
		if (IndexPtr)
		{
			const FGeneratedColumnRecord& Record = GeneratedColumnData[*IndexPtr];
			Out.Type = Record.Type;
			Out.Template = Record.Template;
			Out.Identifier = Record.Identifier;
			return true;
		}
		return false;
	}

	FValueTagManager::FValueTagManager(FMassEntityManager& InEntityManager, FDynamicColumnGenerator& InColumnGenerator)
		: EntityManager(InEntityManager)
		, ColumnGenerator(InColumnGenerator)
	{
	}

	FConstSharedStruct FValueTagManager::GenerateValueTag(const FValueTag& InTag, const FName& InValue)
	{
		FConstSharedStruct SharedStruct;
		if (const UScriptStruct* ColumnType = GenerateColumnType(InTag))
		{
			const FTedsValueTagColumn Overlay
			{
				.Value = InValue
			};
			SharedStruct = EntityManager.GetOrCreateConstSharedFragment(*ColumnType, reinterpret_cast<const uint8*>(&Overlay));
		}
		return SharedStruct;
	}

	const UScriptStruct* FValueTagManager::GenerateColumnType(const FValueTag& Tag)
	{
		const FDynamicColumnGeneratorInfo GeneratedColumnType = ColumnGenerator.GenerateColumn(*FTedsValueTagColumn::StaticStruct(), Tag.GetName());

		return GeneratedColumnType.Type;
	}
} // namespace UE::Editor::DataStorage
