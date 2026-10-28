// Copyright Epic Games, Inc. All Rights Reserved.

#include "TableManager.h"

#include <cinttypes>
#include "DataStorage/Debug/Log.h"
#include "DynamicColumnGenerator.h"
#include "EditorDataStorageSettings.h"
#include "Elements/Framework/TypedElementColumnUtils.h"
#include "Elements/Framework/TypedElementQueryContract.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityRelations.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "TypedElementUtils.h"

namespace UE::Editor::DataStorage
{
	FTableManager::FTableManager(FMassEntityManager& InMassEntityManager, FDynamicColumnGenerator& InDynamicColumns)
		: MassEntityManager(InMassEntityManager)
		, DynamicColumns(InDynamicColumns)
	{
		OnNewArchetypeEventHandle = InMassEntityManager.GetOnNewArchetypeEvent().AddRaw(this, &FTableManager::OnNewArchetype);
	}

	FTableManager::~FTableManager()
	{
		MassEntityManager.GetOnNewArchetypeEvent().Remove(OnNewArchetypeEventHandle);
		Clear();
	}

	void FTableManager::Clear()
	{
		Tables.Reset();
		NameLookup.Reset();
		MassLookup.Reset();
	}

	bool FTableManager::IsTableValid(TableHandle Table) const
	{
		return Table != InvalidTableHandle && Table < Tables.Num();
	}

	TableHandle FTableManager::Register(TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName)
	{
		return Register(ColumnList, TableName, {});
	}

	TableHandle FTableManager::Register(
		TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName, FTableRegistrationOptions Options)
	{
		// Add table id tag.
		const UScriptStruct* TableIdTag = DynamicColumns.GenerateColumn(*FTableIdDynamicTag::StaticStruct(), TableName).Type;
		checkf(TableIdTag, TEXT("Failed to generate table ID tag for table '%s'"), *TableName.ToString());

		// Add table derivative tag. A table at depth N inherits its sources' tags, carrying N+1 of them, so width grows with depth.
		const UScriptStruct* TableDerivativeTag = DynamicColumns.GenerateColumn(*FTableDerivativeDynamicTag::StaticStruct(), TableName).Type;
		checkf(TableDerivativeTag, TEXT("Failed to generate table derivative tag for table '%s'"), *TableName.ToString());

		const ETableType Type = IsTableValid(Options.SourceTable) ? ETableType::Derivative : ETableType::Declared;
		return Register(ColumnList, TableName, Options, Type, TableIdTag, TableDerivativeTag);
	}

	TableHandle FTableManager::Register(TConstArrayView<const UScriptStruct*> ColumnList, const FName& TableName,
		FTableRegistrationOptions Options, ETableType Type, TNonNullPtr<const UScriptStruct> IdTag,
		TNonNullPtr<const UScriptStruct> DerivativeTag)
	{
		// Variants are created from OnNewArchetype, which links them into their source's variant list, so they can't be
		// registered through here.
		checkf(Type != ETableType::Variant, TEXT("Table '%s' can't be registered as a variant."), *TableName.ToString());
		checkf(!NameLookup.Contains(TableName), TEXT("Table '%s' has already been registered with the editor data storage."),
			*TableName.ToString());
		TableHandle Result = Tables.Num();

		FMassArchetypeCompositionDescriptor Composition;
		if (Type == ETableType::Derivative)
		{
			checkf(IsTableValid(Options.SourceTable),
				TEXT("Unable to register derivative table '%s' because it wasn't given a valid source table."), *TableName.ToString());
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Options.SourceTable);
			FTableInfo& TableInfo = Tables[TableHandleAsIndex];
			TableInfo.Derivatives.Add(Result);
			Composition = MassEntityManager.GetArchetypeComposition(TableInfo.Archetype);
			// Only the source's id tag is stripped; its derivative tag, and those of every table above it, stay on this table.
			// That inherited chain lets a query scoped to a table match all its derivatives through a single tag, including
			// derivatives registered after the query was built. Sources can't work that way because their id tags are removed
			// here, so upward scopes walk the Source chain at registration time instead, which is safe as Source never changes.
			RemoveTableIdTag(Composition);

			UE_LOGF(LogEditorDataStorage, VeryVerbose, "New table derivative '%ls' from template '%ls",
				*TableName.ToString(),
				*TableInfo.Name.ToString());
		}
		else
		{
			// Compared against the invalid handle rather than using IsTableValid, as an out of range handle isn't valid but
			// would still be stored as this table's source.
			checkf(Options.SourceTable == InvalidTableHandle,
				TEXT("Table '%s' isn't a derivative so it can't be given a source table."), *TableName.ToString());

			UE_LOGF(LogEditorDataStorage, VeryVerbose, "New table '%ls'", *TableName.ToString());
		}

		FMassArchetypeCreationParams ArchetypeCreationParams;
		ArchetypeCreationParams.DebugName = TableName;
		ArchetypeCreationParams.ChunkMemorySize = Options.MemorySize == 0 ? GetTableChunkSize(TableName) : Options.MemorySize;

		for (const UScriptStruct* Column : ColumnList)
		{
			Composition.Add(Column);
		}
		Composition.Add(IdTag);
		if (IdTag != DerivativeTag)
		{
			Composition.Add(DerivativeTag);
		}

		bRegisteringNewTable = true;
		FMassArchetypeHandle Archetype = MassEntityManager.CreateArchetype(Composition, ArchetypeCreationParams);
		bRegisteringNewTable = false;

		Tables.Emplace(FTableInfo
			{
				.Archetype = Archetype,
				.Name = TableName,
				.Type = Type,
				.IdTag = IdTag,
				.DerivativeTag = DerivativeTag,
				.Source = Options.SourceTable,
			});
		NameLookup.Add(TableName, Result);
		checkf(!MassLookup.Contains(Archetype),
			TEXT("Table '%s' resolved to an archetype already owned by another table."), *TableName.ToString());
		MassLookup.Add(Archetype, Result);
		return Result;
	}

	TableHandle FTableManager::Find(const FName& Name) const
	{
		const TableHandle* TableHandle = NameLookup.Find(Name);
		return TableHandle ? *TableHandle : InvalidTableHandle;
	}

	TableHandle FTableManager::Find(const FMassArchetypeHandle& Archetype) const
	{
		const TableHandle* TableHandle = MassLookup.Find(Archetype);
		return TableHandle ? *TableHandle : InvalidTableHandle;
	}

	TableHandle FTableManager::Find(RowHandle Row) const
	{
		return Find(MassEntityManager.GetArchetypeForEntity(FMassEntityHandle::FromNumber(Row.AsNumber())));
	}

	void FTableManager::List(TFunctionRef<void(TableHandle)> Callback) const
	{
		int32 TableCount = Tables.Num();
		for (int32 Table = 0; Table < TableCount; Table++)
		{
			Callback(Table);
		}
	}

	void FTableManager::List(ETableType TableType, TFunctionRef<void(TableHandle)> Callback) const
	{
		int32 Table = 0;
		for (const FTableInfo& TableInfo : Tables)
		{
			if (TableInfo.Type == TableType)
			{
				Callback(Table);
			}
			Table++;
		}
	}

	void FTableManager::ListColumns(TableHandle Table, TFunctionRef<bool(const UScriptStruct*)> Callback) const
	{
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			MassEntityManager.ForEachArchetypeElementType(Tables[TableHandleAsIndex].Archetype, Callback);
		}
	}

	bool FTableManager::HasColumns(TableHandle Table, TConstArrayView<const UScriptStruct*> Columns) const
	{
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			// Read the archetype's bit set directly. A composition descriptor is returned by value and carries five further
			// bitsets it never populates, so going through one copies and destroys all six to answer what is a bit test.
			const FMassElementBitSet& Composition = Tables[TableHandleAsIndex].Archetype.GetCompositionBitSetChecked();
			for (const UScriptStruct* Column : Columns)
			{
				if (!Composition.Contains(Column))
				{
					return false;
				}
			}
			return true;
		}
		else
		{
			return false;
		}
	}

	FTableInfoView FTableManager::GetInfo(TableHandle Table) const
	{
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			const FTableInfo& Info = Tables[TableHandleAsIndex];
			return FTableInfoView
			{
				.Variants = Info.Variants,
				.Derivatives = Info.Derivatives,
				.Name = Info.Name,
				.Type = Info.Type,
				.IdTag = Info.IdTag,
				.DerivativeTag = Info.DerivativeTag,
				.Source = Info.Source
			};
		}
		else
		{
			return FTableInfoView();
		}
	}

	void FTableManager::ListRows(TableHandle Table, TFunctionRef<void (FRowHandleArrayView)> Callback) const
	{
		if (FMassArchetypeHandle Archetype = GetArchetype(Table); Archetype.IsValid())
		{
			MassEntityManager.ForEachArchetypeChunkEntityList(Archetype,
				[&Callback](TConstArrayView<FMassEntityHandle> EntityHandles)
				{
					Callback(FRowHandleArrayView(MassEntitiesToRowsConversion(EntityHandles), FRowHandleArrayView::EFlags::IsUnique));
				});
		}
	}

	void FTableManager::RegisterForeignKey(TableHandle Table, const FName& Domain, Queries::TConstQueryFunction<FForeignKey> KeyConstructor)
	{
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			Tables[TableHandleAsIndex].ForeignKeyConstructors.FindOrAdd(Domain) = MoveTemp(KeyConstructor);
		}
	}

	Queries::EFlowControl FTableManager::BuildForeignKeys(TArrayView<FForeignKey> Results, const FName& Domain,
		Queries::TForwardingConstQueryContext<Queries::CurrentTableInfo> Contract, Queries::IQueryFunctionResponse& Response) const
	{
		using namespace UE::Editor::DataStorage::Queries;

		struct FQueryResult : TResult<FForeignKey>
		{
			TArrayView<FForeignKey> Results;
			int32 Index = 0;
			virtual void Add(RowHandle, FForeignKey Key) override
			{
				Results[Index++] = MoveTemp(Key);
			}
		};

		FQueryResult QueryResult;
		QueryResult.Results = Results;

		TableHandle Table = Contract.GetCurrentTable();
		if (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			const FTableInfo* TableInfo = &Tables[TableHandleAsIndex];
			const TConstQueryFunction<FForeignKey>* KeyConstructor = TableInfo->ForeignKeyConstructors.Find(Domain);
			while(true)
			{
				if (KeyConstructor)
				{
					return KeyConstructor->Call<
						EFunctionCallConfig::VerifyCapabilityCompatibility |
						EFunctionCallConfig::ReportCapabilityCompatibility |
						EFunctionCallConfig::VerifyColumns
					>(QueryResult, Contract, Response);
				}
				else if (IsTableValid(TableInfo->Source))
				{
					TableHandleAsIndex = ConvertTableHandleToIndex(TableInfo->Source);
					checkf(TableHandleAsIndex < Tables.Num(),
						TEXT("Unable to retrieve internal archetype in editor storage because table handle %" PRIu64 " is invalid."), Table);
					TableInfo = &Tables[TableHandleAsIndex];
					KeyConstructor = TableInfo->ForeignKeyConstructors.Find(Domain);
				}
				else
				{
					break;
				}
			}
		}
		return Queries::EFlowControl::Break;
	}

	void FTableManager::ListForeignKeyDomains(TableHandle Table, bool bIncludeSources, TFunctionRef<void(const FName&)> Callback) const
	{
		using ForeignKeyMapConstIterator = FTableInfo::ForeignKeyMap::TConstIterator;

		while (IsTableValid(Table))
		{
			int32 TableHandleAsIndex = ConvertTableHandleToIndex(Table);
			const FTableInfo& TableInfo = Tables[TableHandleAsIndex];
			for (ForeignKeyMapConstIterator It = TableInfo.ForeignKeyConstructors.CreateConstIterator(); It; ++It)
			{
				Callback(It.Key());
			}

			Table = bIncludeSources ? TableInfo.Source : InvalidTableHandle;
		}
	}

	FMassArchetypeHandle FTableManager::GetArchetype(TableHandle Table) const
	{
		return IsTableValid(Table)
			? Tables[ConvertTableHandleToIndex(Table)].Archetype
			: FMassArchetypeHandle();
	}

	void FTableManager::OnNewArchetype(const FMassArchetypeHandle& Archetype)
	{
		if (!bRegisteringNewTable)
		{
			const UScriptStruct* TableIdTag = nullptr;
			const UScriptStruct* RelationTag = nullptr;

			const FMassElementBitSet& Columns = Archetype.GetCompositionBitSetChecked();
			Columns.ExportTypes([&TableIdTag, &RelationTag](const UScriptStruct* Type)
				{
					if (Type->IsChildOf(FTableIdDynamicTag::StaticStruct()))
					{
						TableIdTag = Type;
						// The id tag is the minimal amount of information needed, so stop scanning.
						return false;
					}
					else if (Type->IsChildOf(FMassRelation::StaticStruct()))
					{
						RelationTag = Type;
					}
					return true;
				});

			// Relation entity archetypes are created by Mass's FRelationManager and don't carry TEDS table tags. The root table is
			// claimed by RegisterRelationType, so anything arriving here is an additional archetype for that relation, for instance
			// after a column was added to a relation row, and becomes a variant of the root.
			if (!TableIdTag && RelationTag)
			{
				FName RelationName = FName(RelationTag->GetName());
				TableHandle Root = Find(RelationName);
				// Only relations registered with TEDS own a table. Any other relation, including those Mass registers for itself, is
				// deliberately left without one. The tag comparison guards against an unrelated table having claimed the same name.
				if (IsTableValid(Root) && Tables[ConvertTableHandleToIndex(Root)].IdTag == RelationTag)
				{
					// Relation archetypes carry only their relation tag, so it serves as both the id and the derivative tag, matching
					// the root. Copying a source table's generated DerivativeTag would add a requirement no relation row satisfies.
					int32 NewTable = Tables.Emplace(FTableInfo
						{
							.Archetype = Archetype,
							.Name = RelationName,
							.Type = ETableType::Variant,
							.IdTag = RelationTag,
							.DerivativeTag = RelationTag,
							.Source = Root
						});
					MassLookup.Add(Archetype, NewTable);
					Tables[ConvertTableHandleToIndex(Root)].Variants.Add(NewTable);
					UE_LOGF(LogEditorDataStorage, VeryVerbose, "New relation table variant for '%ls'", *RelationName.ToString());
				}
				return;
			}

			checkf(TableIdTag, TEXT("Expected a table tag to be on a variant archetype. This function shouldn't be called on new archetypes."));
			const FName SourceFName = ColumnUtils::GetDynamicColumnIdentifier(TableIdTag);
			TableHandle Source = Find(SourceFName);
			checkf(IsTableValid(Source), TEXT("Unable to register a table variant because source table '%s' wasn't found."), *SourceFName.ToString());
			// Reserve up front so the Emplace below can't reallocate Tables and leave SourceTableInfo dangling.
			Tables.Reserve(Tables.Num() + 1);
			FTableInfo& SourceTableInfo = Tables[ConvertTableHandleToIndex(Source)];
			checkf(SourceTableInfo.IdTag == TableIdTag,
				TEXT("Unable to register a table variant because source table '%s' doesn't have the same table tag as the variant."), *SourceFName.ToString());
			int32 NewTable = Tables.Emplace(FTableInfo
				{
					.Archetype = Archetype,
					.Name = SourceFName,
					.Type = ETableType::Variant,
					.IdTag = TableIdTag,
					.DerivativeTag = SourceTableInfo.DerivativeTag,
					.Source = Source,
				});
			MassLookup.Add(Archetype, NewTable);
			SourceTableInfo.Variants.Add(NewTable);

			UE_LOGF(LogEditorDataStorage, VeryVerbose, "New table variant for '%ls'", *SourceFName.ToString());
		}
	}

	int32 FTableManager::ConvertTableHandleToIndex(const TableHandle InTableHandle) const
	{
		checkf(
			InTableHandle != InvalidTableHandle &&
			(InTableHandle <= static_cast<TableHandle>(std::numeric_limits<int32>::max()) && 
			InTableHandle >= 0),
			TEXT("Invalid editor data storage table handle: %" PRIu64 "."), InTableHandle);
		return static_cast<int32>(InTableHandle);
	}

	int32 FTableManager::GetTableChunkSize(const FName& TableName) const
	{
		const UEditorDataStorageSettings* Settings = GetDefault<UEditorDataStorageSettings>();
		const EChunkMemorySize* TableSpecificSize = Settings->TableSpecificChunkMemorySize.Find(TableName);
		return TableSpecificSize
			? static_cast<int32>(*TableSpecificSize)
			: static_cast<int32>(Settings->ChunkMemorySize);
	}

	void FTableManager::RemoveTableIdTag(FMassArchetypeCompositionDescriptor& Composition)
	{
		FMassElementBitSet& Columns = Composition.GetElementsBitSet();
		Columns.ExportTypes([&Columns](const UScriptStruct* TagType)
			{
				if (TagType->IsChildOf(FTableIdDynamicTag::StaticStruct()))
				{
					Columns.Remove(TagType);
					return false;
				}
				return true;
			});
	}
} // namespace UE::Editor::DataStorage
