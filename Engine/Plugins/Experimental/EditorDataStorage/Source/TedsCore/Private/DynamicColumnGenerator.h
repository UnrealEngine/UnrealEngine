// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TypedElementDataStorageSharedColumn.h"
#include "Containers/Map.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/NameTypes.h"
#include "UObject/Class.h"

#include "DynamicColumnGenerator.generated.h"

class FName;
class UScriptStruct;
struct FMassEntityManager;
// The template struct that is used to generate the ValueTag column
USTRUCT(meta=(EditorDataStorage_DynamicColumnTemplate))
struct FTedsValueTagColumn : public FTedsSharedColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FName Value;
};

namespace UE::Editor::DataStorage
{
	class FExtendedQueryStore;
	using FValueTagColumn = FTedsValueTagColumn;

	struct FDynamicColumnGeneratorInfo
	{
		// Rooted via AddToRoot by FDynamicColumnGenerator, so GC-safe until the generator is destroyed.
		const UScriptStruct* Type;
		// Always a native static struct. Verified when the column is first created, not on cached lookups.
		const UScriptStruct* Template;
		// The identifier Type was generated with. None when Type is null.
		FName Identifier;
	};

	/**
	 * Utility class that TEDS can use to dynamically generate column types on the fly
	 */
	class FDynamicColumnGenerator
	{
	public:
		// ActivePendingQueryStoreNotifications points into this object, and the destructor unroots the generated
		// structs, so copying or moving the generator would corrupt both.
		FDynamicColumnGenerator() = default;
		UE_NONCOPYABLE(FDynamicColumnGenerator)

		void SetQueryStore(FExtendedQueryStore& InQueryStore);

		/** Game thread only. Unroots every generated struct and the shared package. */
		~FDynamicColumnGenerator();

		/**
		 * Generates a dynamic TEDS column type based on a Template type (if it hasn't been generated before).
		 * Thread-safe: hot path takes a shared read lock; first-time creation takes an exclusive write lock
		 * with double-checked locking. The returned struct is immediately usable from any thread.
		 */
		FDynamicColumnGeneratorInfo GenerateColumn(const UScriptStruct& Template, const FName& Identifier);

		/**
		 * Announces the columns generated since the previous drain to the query store, so queries that select
		 * or filter on a dynamic template pick up the new variants.
		 * Game thread only, because the query store mutates live Mass query requirements without locking.
		 */
		void DrainPendingQueryStoreNotifications();

		/** Safe to call from any thread. */
		bool HasPendingQueryStoreNotifications() const;

		void ForEachDynamicColumn(const UScriptStruct& Template, TFunctionRef<void(const FDynamicColumnGeneratorInfo&)> Callback) const;

		const UScriptStruct* FindByTemplateId(const UScriptStruct& Template, const FName& Identifier) const;
		// Returns true if found, false otherwise.
		// If found, Out will be populated
		bool FindByGeneratedType(const UScriptStruct& GeneratedType, FDynamicColumnGeneratorInfo& Out) const;
	private:

		struct FGeneratedColumnRecord
		{
			FName Identifier;
			const UScriptStruct* Template;
			UScriptStruct* Type;
		};

		struct FTemplateIdKey
		{
			const UScriptStruct& Template;
			FName Identifier;

			friend bool operator==(const FTemplateIdKey& Lhs, const FTemplateIdKey& Rhs)
			{
				return Lhs.Identifier == Rhs.Identifier && &Lhs.Template == &Rhs.Template;
			}

			friend bool operator!=(const FTemplateIdKey& Lhs, const FTemplateIdKey& Rhs)
			{
				return !operator==(Lhs, Rhs);
			}

			friend uint32 GetTypeHash(const FTemplateIdKey& Key)
			{
				return HashCombineFast(GetTypeHash(Key.Identifier), PointerHash(&Key.Template));
			}
		};

		// Transactionally safe because a flush can check for pending notifications inside an AutoRTFM transaction.
		mutable FTransactionallySafeRWLock RWLock;

		// Indices into GeneratedColumnData for the columns generated since the last drain. Generation happens
		// on any thread, while the query store can only be updated from the game thread. Double buffered so
		// the drain can swap in O(1) and notify with no lock held.
		TArray<int32> PendingQueryStoreNotifications[2];
		TArray<int32>* ActivePendingQueryStoreNotifications = &PendingQueryStoreNotifications[0];

		// Single shared package owning all generated column structs. Lazy-initialized on first
		// GenerateColumn call (inside the write lock) and rooted via AddToRoot. Sharing one package gives
		// the generated structs a single namespace for their Template::Identifier names, makes them
		// enumerable as a group and lets the destructor tear them all down together.
		UPackage* DynamicColumnPackage = nullptr;

		TArray<FGeneratedColumnRecord> GeneratedColumnData;

		// Looks up generated column index by template and ID used to generate it
		// Used to de-duplicate
		TMap<FTemplateIdKey, int32> TemplateIdLookup;

		// Looks up generated column data by the generated column type
		TMap<const UScriptStruct*, int32> GeneratedTypeLookup;

		FExtendedQueryStore* QueryStore = nullptr;
	};

	class FValueTagManager
	{
	public:
		explicit FValueTagManager(FMassEntityManager& InEntityManager, FDynamicColumnGenerator& InColumnGenerator);
		FConstSharedStruct GenerateValueTag(const FValueTag& InTag, const FName& InValue);
		const UScriptStruct* GenerateColumnType(const FValueTag& InTag);
	private:
		FMassEntityManager& EntityManager;
		FDynamicColumnGenerator& ColumnGenerator;
	};
} // namespace UE::Editor::DataStorage
