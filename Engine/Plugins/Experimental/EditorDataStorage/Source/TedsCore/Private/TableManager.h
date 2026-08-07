// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Delegates/IDelegateInstance.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementQueryFunctions.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "Mass/ArchetypeTypes.h"
#include "UObject/NameTypes.h"

#include "TableManager.generated.h"

struct FMassArchetypeCompositionDescriptor;
struct FMassEntityManager;
class UScriptStruct;

/**
 * Base type for the tag that automatically gets added to any table to identify it.
 * This is used to check if a table is exactly the expected table.
 */
USTRUCT(meta = (DisplayName = "Table Id", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataStorageTableIdDynamicTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Base type for the tag that automatically gets added to any table to identify itself and derived tables.
 * This is used to check if a table is a kind of the expected table.
 */
USTRUCT(meta = (DisplayName = "Table Derivative", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataStorageTableDerivativeDynamicTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

namespace UE::Editor::DataStorage
{
	using FTableIdDynamicTag = FEditorDataStorageTableIdDynamicTag;
	using FTableDerivativeDynamicTag = FEditorDataStorageTableDerivativeDynamicTag;

	class FDynamicColumnGenerator;

	class FTableManager final
	{
	public:
		FTableManager(FMassEntityManager& InMassEntityManager, FDynamicColumnGenerator& InDynamicColumns);
		~FTableManager();

		void Clear();

		TableHandle Register(TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName);
		TableHandle Register(
			TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName, FTableRegistrationOptions Options);
		/**
		 * Registers a table using caller provided identity tags instead of generating a pair. The tags are added to the
		 * composition, so the archetype matches what an external system creating the same rows would produce and those
		 * rows land in this table rather than in a separate archetype. The type has to be provided as it can't be
		 * inferred from the source table.
		 *
		 * Note: the generated tags used by the other overloads guarantee that every table has a unique composition, and
		 * therefore its own archetype. Supplying the tags gives that guarantee up. Two tables registered with the same
		 * columns and the same tags resolve to a single archetype, and since the archetype is what maps back to a table
		 * only the most recently registered one will be found for a row. Callers are responsible for keeping the tags
		 * unique per table.
		 */
		TableHandle Register(TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName,
			FTableRegistrationOptions Options, ETableType Type, TNonNullPtr<const UScriptStruct> IdTag,
			TNonNullPtr<const UScriptStruct> DerivativeTag);
		
		bool IsTableValid(TableHandle Table) const;

		TableHandle Find(const FName& TableName) const;
		TableHandle Find(const FMassArchetypeHandle& Archetype) const;
		TableHandle Find(RowHandle Row) const;
		
		void List(TFunctionRef<void(TableHandle)> Callback) const;
		void List(ETableType TableType, TFunctionRef<void(TableHandle)> Callback) const;
		
		void ListColumns(TableHandle Table, TFunctionRef<bool(const UScriptStruct*)> Callback) const;
		bool HasColumns(TableHandle Table, TConstArrayView<const UScriptStruct*> Columns) const;
		
		FTableInfoView GetInfo(TableHandle Table) const;
		void ListRows(TableHandle Table, TFunctionRef<void(FRowHandleArrayView)> Callback) const;

		void RegisterForeignKey(TableHandle Table, const FName& Domain, Queries::TConstQueryFunction<FForeignKey> KeyConstructor);
		Queries::EFlowControl BuildForeignKeys(TArrayView<FForeignKey> Results, const FName& Domain,
			Queries::TForwardingConstQueryContext<Queries::CurrentTableInfo> Contract, Queries::IQueryFunctionResponse& Response) const;
		void ListForeignKeyDomains(TableHandle Table, bool bIncludeSources, TFunctionRef<void(const FName&)> Callback) const;

		FMassArchetypeHandle GetArchetype(TableHandle Table) const;
	private:
		struct FTableInfo
		{
			using ForeignKeyMap = TMap<FName, Queries::TConstQueryFunction<FForeignKey>>;
			ForeignKeyMap ForeignKeyConstructors;
			TArray<TableHandle> Variants;
			TArray<TableHandle> Derivatives;
			FMassArchetypeHandle Archetype;
			FName Name;
			ETableType Type;
			// The tag that's unique to this table and its variants.
			TNonNullPtr<const UScriptStruct> IdTag;
			// The tag that identifies this table, its variants and all its derivatives.
			// Relation tables are the exception: they carry only their own relation tag, so IdTag and DerivativeTag are both set to it.
			TNonNullPtr<const UScriptStruct> DerivativeTag;
			// If this is a dynamically generated variant then the Source represents the table used as the basis for the variant.
			// If this is a derived copy then the Source represents the table that was passed in as the template for this table.
			TableHandle Source;
		};

		void OnNewArchetype(const FMassArchetypeHandle& Archetype);

		int32 ConvertTableHandleToIndex(const TableHandle InTableHandle) const;
		int32 GetTableChunkSize(const FName& TableName) const;
		void RemoveTableIdTag(FMassArchetypeCompositionDescriptor& Composition);

		TArray<FTableInfo> Tables; // Contains tables and variants.
		TMap<FName, TableHandle> NameLookup; // Only includes tables.
		TMap<FMassArchetypeHandle, TableHandle> MassLookup; // Includes tables and variants.

		FDelegateHandle OnNewArchetypeEventHandle;
		FMassEntityManager& MassEntityManager;
		FDynamicColumnGenerator& DynamicColumns;

		bool bRegisteringNewTable = false;
	};
} // namespace UE::Editor::DataStorage
