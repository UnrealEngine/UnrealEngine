// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDataStorageUIToolset.h"

#if !UE_BUILD_SHIPPING

#include "EditorDataStorageColumnSerializer.h"
#include "EditorDataStorageToolsetCommon.h"

#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Queries/Conditions.h"
#include "DataStorage/Queries/Description.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Elements/Columns/DecoratorWidgetColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/WidgetPurposeColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "UObject/Class.h"

// ---------------------------------------------------------------------------
// Common name constants
// ---------------------------------------------------------------------------

namespace UE::Editor::DataStorage::Toolset::Private
{
	const FName WidgetPurposeTableName     = TEXT("Editor_WidgetPurposeTable");
	const FName WidgetFactoryTableName     = TEXT("Editor_WidgetFactoryTable");
	const FName DecoratorFactoryTableName  = TEXT("Editor_DecoratorWidgetFactoryTable");
	const FName WidgetPurposesHierarchy    = TEXT("WidgetPurposesHierarchy");
}

// ---------------------------------------------------------------------------
// File-scope helpers
// ---------------------------------------------------------------------------

namespace UE::Editor::DataStorage::Toolset::Private
{
	const TCHAR* LexPurposeType(IUiProvider::EPurposeType Type)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		switch (Type)
		{
		case IUiProvider::EPurposeType::Generic:               return TEXT("Generic");
		case IUiProvider::EPurposeType::UniqueByName:          return TEXT("UniqueByName");
		case IUiProvider::EPurposeType::UniqueByNameAndColumn: return TEXT("UniqueByNameAndColumn");
		default:                                                return TEXT("Unknown");
		}
	}

	bool ParseMatchApproach(const FString& In, IUiProvider::EMatchApproach& Out, FString& OutError)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		if (In.IsEmpty() || In == TEXT("LongestMatch"))
		{
			Out = IUiProvider::EMatchApproach::LongestMatch;
			return true;
		}
		if (In == TEXT("ExactMatch"))
		{
			Out = IUiProvider::EMatchApproach::ExactMatch;
			return true;
		}
		if (In == TEXT("SingleMatch"))
		{
			Out = IUiProvider::EMatchApproach::SingleMatch;
			return true;
		}
		OutError = FString::Printf(
			TEXT("Unknown MatchApproach '%s'. Valid: LongestMatch, ExactMatch, SingleMatch"), *In);
		return false;
	}

	bool ResolveColumns(const TArray<FString>& ColumnTypePaths,
		TArray<TWeakObjectPtr<const UScriptStruct>>& OutCols, FString& OutError)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		FEditorDataStorageColumnSerializer& Serializer = GetSerializer();
		OutCols.Reset(ColumnTypePaths.Num());
		for (const FString& TypePath : ColumnTypePaths)
		{
			const UScriptStruct* ColType = Serializer.ResolveColumnType(TypePath);
			if (!ColType)
			{
				OutError = FString::Printf(TEXT("Unknown column type: %s"), *TypePath);
				return false;
			}
			OutCols.Add(TWeakObjectPtr<const UScriptStruct>(ColType));
		}
		return true;
	}

	/** Resolve a purpose row to a { row, namespace, name, frame } JSON object. */
	TSharedPtr<FJsonObject> SerializePurposeRef(ICoreProvider* Core, RowHandle PurposeRow)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("row"), HandleToStr(static_cast<uint64>(PurposeRow)));
		if (Core && Core->IsRowAvailable(PurposeRow))
		{
			if (const FWidgetPurposeNameColumn* NameCol = Core->GetColumn<FWidgetPurposeNameColumn>(PurposeRow))
			{
				Obj->SetStringField(TEXT("namespace"), NameCol->Namespace.ToString());
				Obj->SetStringField(TEXT("name"),      NameCol->Name.ToString());
				Obj->SetStringField(TEXT("frame"),     NameCol->Frame.ToString());
			}
		}
		return Obj;
	}

	/** Build the shared factory-entry JSON shape for one factory row. */
	TSharedPtr<FJsonObject> SerializeFactoryEntry(
		ICoreProvider* Core,
		RowHandle FactoryRow,
		bool bMatchedColumnsKnown = false,
		TConstArrayView<TWeakObjectPtr<const UScriptStruct>> MatchedColumns = {})
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("factoryRow"), HandleToStr(static_cast<uint64>(FactoryRow)));

		// Purpose reference (resolved via the non-UPROPERTY hop the JSON serializer can't make).
		const FWidgetFactoryColumn* FactoryCol = Core->GetColumn<FWidgetFactoryColumn>(FactoryRow);
		const RowHandle PurposeRow = FactoryCol ? FactoryCol->PurposeRowHandle : InvalidRowHandle;
		Entry->SetObjectField(TEXT("purpose"), SerializePurposeRef(Core, PurposeRow));

		// Constructor info.
		if (const FWidgetConstructorNameColumn* NameCol = Core->GetColumn<FWidgetConstructorNameColumn>(FactoryRow))
		{
			Entry->SetStringField(TEXT("constructorName"), NameCol->Name.ToString());
		}
		else
		{
			Entry->SetField(TEXT("constructorName"), MakeShared<FJsonValueNull>());
		}

		if (const FWidgetFactoryConstructorTypeInfoColumn* CtorCol =
			Core->GetColumn<FWidgetFactoryConstructorTypeInfoColumn>(FactoryRow))
		{
			if (const UScriptStruct* CtorStruct = CtorCol->Constructor.Get())
			{
				Entry->SetStringField(TEXT("constructorTypePath"), CtorStruct->GetPathName());
			}
			else
			{
				Entry->SetField(TEXT("constructorTypePath"), MakeShared<FJsonValueNull>());
			}
		}
		else
		{
			Entry->SetField(TEXT("constructorTypePath"), MakeShared<FJsonValueNull>());
		}

		// Decorator status.
		Entry->SetBoolField(TEXT("isDecorator"),
			Core->HasColumns<FEditorDataStorageUiDecoratorWidgetFactoryTag>(FactoryRow));

		// Conditions (FWidgetFactoryConditionsColumn is optional).
		const Queries::FConditions* Conds = nullptr;
		if (const FWidgetFactoryConditionsColumn* CondCol =
			Core->GetColumn<FWidgetFactoryConditionsColumn>(FactoryRow))
		{
			Conds = &CondCol->Conditions;
		}
		Entry->SetField(TEXT("conditions"), SerializeConditions(Conds));

		// Optional matched-columns field (only emitted when the caller knows the match set).
		if (bMatchedColumnsKnown)
		{
			TArray<TSharedPtr<FJsonValue>> Arr;
			for (const TWeakObjectPtr<const UScriptStruct>& Col : MatchedColumns)
			{
				if (const UScriptStruct* ColStruct = Col.Get())
				{
					Arr.Add(MakeShared<FJsonValueString>(ColStruct->GetPathName()));
				}
			}
			Entry->SetArrayField(TEXT("matchedColumns"), Arr);
		}

		return Entry;
	}

	/** Emit a { row, namespace, name, frame, type, description, parent } payload for a purpose row. */
	TSharedPtr<FJsonObject> SerializePurposeDetails(ICoreProvider* Core, RowHandle PurposeRow)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetStringField(TEXT("row"), HandleToStr(static_cast<uint64>(PurposeRow)));

		if (const FWidgetPurposeNameColumn* NameCol = Core->GetColumn<FWidgetPurposeNameColumn>(PurposeRow))
		{
			Obj->SetStringField(TEXT("namespace"), NameCol->Namespace.ToString());
			Obj->SetStringField(TEXT("name"),      NameCol->Name.ToString());
			Obj->SetStringField(TEXT("frame"),     NameCol->Frame.ToString());
		}

		if (const FWidgetPurposeColumn* PurposeCol = Core->GetColumn<FWidgetPurposeColumn>(PurposeRow))
		{
			Obj->SetStringField(TEXT("type"), LexPurposeType(PurposeCol->PurposeType));
		}

		if (const FDescriptionColumn* DescCol = Core->GetColumn<FDescriptionColumn>(PurposeRow))
		{
			Obj->SetStringField(TEXT("description"), DescCol->Description.ToString());
		}
		else
		{
			Obj->SetStringField(TEXT("description"), FString());
		}

		// Parent purpose (via WidgetPurposesHierarchy).
		const FHierarchyHandle HierarchyHandle = Core->FindHierarchyByName(WidgetPurposesHierarchy);
		if (Core->IsValidHierarchyHandle(HierarchyHandle))
		{
			const RowHandle Parent = Core->GetParentRow(HierarchyHandle, PurposeRow);
			if (Parent != InvalidRowHandle)
			{
				Obj->SetObjectField(TEXT("parent"), SerializePurposeRef(Core, Parent));
			}
			else
			{
				Obj->SetField(TEXT("parent"), MakeShared<FJsonValueNull>());
			}
		}
		else
		{
			Obj->SetField(TEXT("parent"), MakeShared<FJsonValueNull>());
		}

		return Obj;
	}

	/**
	 * Build a map of (constructor UScriptStruct → factory row) for every factory
	 * registered under the given purpose. Used by the column-matching tools to map
	 * CreateWidgetConstructors' returned constructor type back to a concrete row.
	 */
	void BuildConstructorToFactoryRowMap(
		ICoreProvider* Core,
		RowHandle PurposeRow,
		bool bIncludeDecorators,
		TMap<const UScriptStruct*, RowHandle>& OutMap)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;
		using namespace UE::Editor::DataStorage::Queries;

		FQueryDescription Desc;
		Desc.Action = FQueryDescription::EActionType::Select;
		Desc.SelectionTypes.Add(FWidgetFactoryConstructorTypeInfoColumn::StaticStruct());
		Desc.SelectionAccessTypes.Add(EQueryAccessType::ReadOnly);
		Desc.SelectionMetaData.AddDefaulted();
		Desc.SelectionTypes.Add(FWidgetFactoryColumn::StaticStruct());
		Desc.SelectionAccessTypes.Add(EQueryAccessType::ReadOnly);
		Desc.SelectionMetaData.AddDefaulted();

		FScopedQuery Q(Core, Core->RegisterQuery(MoveTemp(Desc)));
		if (!Q.IsValid())
		{
			return;
		}

		Core->RunQuery(Q.Handle,
			[Core, PurposeRow, bIncludeDecorators, &OutMap](const FQueryDescription&, IDirectQueryContext& Ctx)
			{
				for (const RowHandle Row : Ctx.GetRowHandles())
				{
					if (!bIncludeDecorators &&
						Core->HasColumns<FEditorDataStorageUiDecoratorWidgetFactoryTag>(Row))
					{
						continue;
					}
					const FWidgetFactoryColumn* FactoryCol = Core->GetColumn<FWidgetFactoryColumn>(Row);
					if (!FactoryCol || FactoryCol->PurposeRowHandle != PurposeRow)
					{
						continue;
					}
					const FWidgetFactoryConstructorTypeInfoColumn* CtorCol =
						Core->GetColumn<FWidgetFactoryConstructorTypeInfoColumn>(Row);
					if (!CtorCol)
					{
						continue;
					}
					if (const UScriptStruct* CtorStruct = CtorCol->Constructor.Get())
					{
						OutMap.FindOrAdd(CtorStruct, Row);
					}
				}
			});
	}

	/** Collect all purpose row handles in the WidgetPurposeTable (declared + variants). */
	void CollectAllPurposeRows(ICoreProvider* Core, TArray<RowHandle>& OutRows)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		const TableHandle DeclaredTable = Core->FindTable(WidgetPurposeTableName);
		if (DeclaredTable == InvalidTableHandle)
		{
			return;
		}
		const FTableInfoView Info = Core->GetTableInfo(DeclaredTable);

		auto AddRowsFrom = [Core, &OutRows](TableHandle Table)
		{
			Core->ListTableRows(Table, [&OutRows](FRowHandleArrayView Chunk)
			{
				for (const RowHandle Row : Chunk)
				{
					OutRows.Add(Row);
				}
			});
		};

		AddRowsFrom(DeclaredTable);
		for (const TableHandle Variant : Info.Variants)
		{
			AddRowsFrom(Variant);
		}
	}

	/**
	 * Common per-purpose body for the two column-matching tools.
	 * Calls CreateWidgetConstructors against the purpose and appends each match
	 * (mapped back to its factory row) to OutEntries.
	 */
	void CollectFactoriesByColumnsForPurpose(
		ICoreProvider* Core,
		IUiProvider* Ui,
		RowHandle PurposeRow,
		const TArray<TWeakObjectPtr<const UScriptStruct>>& Cols,
		IUiProvider::EMatchApproach Approach,
		bool bIncludeDecorators,
		TArray<TSharedPtr<FJsonValue>>& OutEntries)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		TMap<const UScriptStruct*, RowHandle> CtorToFactoryRow;
		BuildConstructorToFactoryRowMap(Core, PurposeRow, bIncludeDecorators, CtorToFactoryRow);

		// CreateWidgetConstructors mutates the columns array in place — pass a fresh copy.
		TArray<TWeakObjectPtr<const UScriptStruct>> ColsCopy = Cols;

		Ui->CreateWidgetConstructors(PurposeRow, Approach, ColsCopy, FMetaDataView(),
			[Core, &CtorToFactoryRow, &OutEntries]
			(IUiProvider::FWidgetConstructorPtr Ctor,
				TConstArrayView<TWeakObjectPtr<const UScriptStruct>> MatchedCols) -> bool
			{
				if (!Ctor.IsValid())
				{
					return true;
				}
				const UScriptStruct* CtorStruct = Ctor->GetTypeInfo();
				if (!CtorStruct)
				{
					return true;
				}
				const RowHandle* FactoryRowPtr = CtorToFactoryRow.Find(CtorStruct);
				if (!FactoryRowPtr)
				{
					return true;
				}
				OutEntries.Add(MakeShared<FJsonValueObject>(
					SerializeFactoryEntry(Core, *FactoryRowPtr, true, MatchedCols)));
				return true;
			});
	}
}

// ===========================================================================
// Stats / Discovery
// ===========================================================================

FString UEditorDataStorageUIToolset::Stats()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	auto CountRowsInTable = [Core](FName TableName) -> int32
	{
		int32 Count = 0;
		const TableHandle Table = Core->FindTable(TableName);
		if (Table == InvalidTableHandle)
		{
			return 0;
		}
		const FTableInfoView Info = Core->GetTableInfo(Table);
		Core->ListTableRows(Table, [&Count](FRowHandleArrayView Chunk) { Count += Chunk.Num(); });
		for (const TableHandle Variant : Info.Variants)
		{
			Core->ListTableRows(Variant, [&Count](FRowHandleArrayView Chunk) { Count += Chunk.Num(); });
		}
		return Count;
	};

	const int32 PurposeCount   = CountRowsInTable(WidgetPurposeTableName);
	const int32 FactoryCount   = CountRowsInTable(WidgetFactoryTableName);
	const int32 DecoratorCount = CountRowsInTable(DecoratorFactoryTableName);

	int32 ExtensionCount = 0;
	Ui->ListExtensions([&ExtensionCount](FName) { ++ExtensionCount; });

	int32 WidgetRowCount = 0;
	const TableHandle WidgetTable = Ui->GetWidgetTable();
	if (WidgetTable != InvalidTableHandle)
	{
		Core->ListTableRows(WidgetTable, [&WidgetRowCount](FRowHandleArrayView Chunk)
		{
			WidgetRowCount += Chunk.Num();
		});
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("purposeCount"),          PurposeCount);
	Root->SetNumberField(TEXT("factoryCount"),          FactoryCount);
	Root->SetNumberField(TEXT("decoratorFactoryCount"), DecoratorCount);
	Root->SetNumberField(TEXT("extensionCount"),        ExtensionCount);
	Root->SetNumberField(TEXT("widgetRowCount"),        WidgetRowCount);
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListExtensions()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	IUiProvider* Ui = GetUiProvider();
	if (!Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	TArray<TSharedPtr<FJsonValue>> Arr;
	Ui->ListExtensions([&Arr](FName Name)
	{
		Arr.Add(MakeShared<FJsonValueString>(Name.ToString()));
	});

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("extensions"), Arr);
	return JsonToString(Root);
}

// ===========================================================================
// Purposes
// ===========================================================================

FString UEditorDataStorageUIToolset::ListPurposes(int32 Offset, int32 Limit)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	Offset = FMath::Max(0, Offset);
	Limit  = FMath::Clamp(Limit, PaginationMinLimit, PaginationMaxLimit);

	TArray<RowHandle> AllRows;
	CollectAllPurposeRows(Core, AllRows);

	TArray<TSharedPtr<FJsonValue>> Arr;
	const int32 Total = AllRows.Num();
	for (int32 i = Offset; i < AllRows.Num() && Arr.Num() < Limit; ++i)
	{
		Arr.Add(MakeShared<FJsonValueObject>(SerializePurposeDetails(Core, AllRows[i])));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("purposes"), Arr);
	SetPaginationFields(*Root, Total, Offset, Limit);
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::GetPurpose(
	const FString& Namespace, const FString& Name, const FString& Frame)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	if (Namespace.IsEmpty()) { return JsonError(TEXT("Missing argument: Namespace")); }
	if (Name.IsEmpty())      { return JsonError(TEXT("Missing argument: Name")); }

	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	const FName FrameName = (Frame.IsEmpty() || Frame == TEXT("None")) ? NAME_None : FName(*Frame);
	const IUiProvider::FPurposeID PurposeID = IUiProvider::FPurposeInfo(
		FName(*Namespace), FName(*Name), FrameName).GeneratePurposeID();

	const RowHandle PurposeRow = Ui->FindPurpose(PurposeID);
	if (!Core->IsRowAvailable(PurposeRow))
	{
		return JsonError(FString::Printf(TEXT("Purpose not found: %s/%s/%s"),
			*Namespace, *Name, *Frame));
	}

	TSharedPtr<FJsonObject> Root = SerializePurposeDetails(Core, PurposeRow);

	// Children from WidgetPurposesHierarchy.
	const FHierarchyHandle HierarchyHandle = Core->FindHierarchyByName(WidgetPurposesHierarchy);
	if (Core->IsValidHierarchyHandle(HierarchyHandle))
	{
		TArray<TSharedPtr<FJsonValue>> ChildArr;
		Core->IterateChildren(HierarchyHandle, PurposeRow,
			[Core, &ChildArr](const ICoreProvider&, RowHandle Child) -> bool
			{
				ChildArr.Add(MakeShared<FJsonValueObject>(SerializePurposeRef(Core, Child)));
				return true;
			});
		Root->SetArrayField(TEXT("children"), ChildArr);
	}
	else
	{
		Root->SetArrayField(TEXT("children"), {});
	}

	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::GetPurposeByRow(const FString& PurposeRowHandle)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	if (PurposeRowHandle.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: PurposeRowHandle"));
	}

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle PurposeRow = ParseRowHandle(PurposeRowHandle);
	if (!Core->IsRowAvailable(PurposeRow))
	{
		return JsonError(FString::Printf(TEXT("Purpose row not found: %s"), *PurposeRowHandle));
	}

	TSharedPtr<FJsonObject> Root = SerializePurposeDetails(Core, PurposeRow);

	const FHierarchyHandle HierarchyHandle = Core->FindHierarchyByName(WidgetPurposesHierarchy);
	if (Core->IsValidHierarchyHandle(HierarchyHandle))
	{
		TArray<TSharedPtr<FJsonValue>> ChildArr;
		Core->IterateChildren(HierarchyHandle, PurposeRow,
			[Core, &ChildArr](const ICoreProvider&, RowHandle Child) -> bool
			{
				ChildArr.Add(MakeShared<FJsonValueObject>(SerializePurposeRef(Core, Child)));
				return true;
			});
		Root->SetArrayField(TEXT("children"), ChildArr);
	}
	else
	{
		Root->SetArrayField(TEXT("children"), {});
	}

	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::GetDefaultPurposes()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	const RowHandle DefaultRow = Ui->FindPurpose(Ui->GetDefaultWidgetPurposeID());
	const RowHandle GeneralRow = Ui->FindPurpose(Ui->GetGeneralWidgetPurposeID());

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetObjectField(TEXT("default"), SerializePurposeRef(Core, DefaultRow));
	Root->SetObjectField(TEXT("general"), SerializePurposeRef(Core, GeneralRow));
	return JsonToString(Root);
}

// ===========================================================================
// Factories
// ===========================================================================

FString UEditorDataStorageUIToolset::ListAllFactories(
	int32 Offset, int32 Limit, bool bIncludeDecorators)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	Offset = FMath::Max(0, Offset);
	Limit  = FMath::Clamp(Limit, PaginationMinLimit, PaginationMaxLimit);

	TArray<RowHandle> AllRows;
	auto CollectFromTable = [Core, &AllRows](FName TableName)
	{
		const TableHandle Table = Core->FindTable(TableName);
		if (Table == InvalidTableHandle)
		{
			return;
		}
		const FTableInfoView Info = Core->GetTableInfo(Table);
		auto Append = [Core, &AllRows](TableHandle T)
		{
			Core->ListTableRows(T, [&AllRows](FRowHandleArrayView Chunk)
			{
				for (const RowHandle Row : Chunk)
				{
					AllRows.Add(Row);
				}
			});
		};
		Append(Table);
		for (const TableHandle Variant : Info.Variants)
		{
			Append(Variant);
		}
	};

	CollectFromTable(WidgetFactoryTableName);
	if (bIncludeDecorators)
	{
		CollectFromTable(DecoratorFactoryTableName);
	}

	TArray<TSharedPtr<FJsonValue>> Arr;
	const int32 Total = AllRows.Num();
	for (int32 i = Offset; i < AllRows.Num() && Arr.Num() < Limit; ++i)
	{
		Arr.Add(MakeShared<FJsonValueObject>(SerializeFactoryEntry(Core, AllRows[i])));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("factories"), Arr);
	SetPaginationFields(*Root, Total, Offset, Limit);
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListFactoriesByPurpose(
	const FString& PurposeRowHandle, bool bIncludeDecorators, int32 Offset, int32 Limit)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	if (PurposeRowHandle.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: PurposeRowHandle"));
	}

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle PurposeRow = ParseRowHandle(PurposeRowHandle);
	if (!Core->IsRowAvailable(PurposeRow))
	{
		return JsonError(FString::Printf(TEXT("Purpose row not found: %s"), *PurposeRowHandle));
	}

	Offset = FMath::Max(0, Offset);
	Limit  = FMath::Clamp(Limit, PaginationMinLimit, PaginationMaxLimit);

	using namespace UE::Editor::DataStorage::Queries;

	FQueryDescription Desc;
	Desc.Action = FQueryDescription::EActionType::Select;
	Desc.SelectionTypes.Add(FWidgetFactoryColumn::StaticStruct());
	Desc.SelectionAccessTypes.Add(EQueryAccessType::ReadOnly);
	Desc.SelectionMetaData.AddDefaulted();

	FScopedQuery Q(Core, Core->RegisterQuery(MoveTemp(Desc)));
	if (!Q.IsValid())
	{
		return JsonError(TEXT("Failed to register query"));
	}

	TArray<RowHandle> Matches;
	Core->RunQuery(Q.Handle,
		[Core, PurposeRow, bIncludeDecorators, &Matches](const FQueryDescription&, IDirectQueryContext& Ctx)
		{
			for (const RowHandle Row : Ctx.GetRowHandles())
			{
				if (!bIncludeDecorators &&
					Core->HasColumns<FEditorDataStorageUiDecoratorWidgetFactoryTag>(Row))
				{
					continue;
				}
				const FWidgetFactoryColumn* FactoryCol = Core->GetColumn<FWidgetFactoryColumn>(Row);
				if (FactoryCol && FactoryCol->PurposeRowHandle == PurposeRow)
				{
					Matches.Add(Row);
				}
			}
		});

	TArray<TSharedPtr<FJsonValue>> Arr;
	const int32 Total = Matches.Num();
	for (int32 i = Offset; i < Matches.Num() && Arr.Num() < Limit; ++i)
	{
		Arr.Add(MakeShared<FJsonValueObject>(SerializeFactoryEntry(Core, Matches[i])));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("factories"), Arr);
	SetPaginationFields(*Root, Total, Offset, Limit);
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListFactoriesByColumns(
	const TArray<FString>& Columns, const FString& MatchApproach, bool bIncludeDecorators)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	if (Columns.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: Columns"));
	}

	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	TArray<TWeakObjectPtr<const UScriptStruct>> Cols;
	FString Err;
	if (!ResolveColumns(Columns, Cols, Err))
	{
		return JsonError(Err);
	}

	IUiProvider::EMatchApproach Approach;
	if (!ParseMatchApproach(MatchApproach, Approach, Err))
	{
		return JsonError(Err);
	}

	TArray<RowHandle> PurposeRows;
	CollectAllPurposeRows(Core, PurposeRows);

	TSharedPtr<FJsonObject> Groups = MakeShared<FJsonObject>();

	for (const RowHandle PurposeRow : PurposeRows)
	{
		TArray<TSharedPtr<FJsonValue>> Entries;
		CollectFactoriesByColumnsForPurpose(Core, Ui, PurposeRow, Cols, Approach,
			bIncludeDecorators, Entries);

		if (Entries.IsEmpty())
		{
			continue;
		}

		TSharedPtr<FJsonObject> Group = MakeShared<FJsonObject>();
		Group->SetObjectField(TEXT("purpose"), SerializePurposeRef(Core, PurposeRow));
		Group->SetArrayField(TEXT("factories"), Entries);

		// Use the legacy purpose name as the JSON key (Namespace.Name.Frame).
		FString Key = HandleToStr(static_cast<uint64>(PurposeRow));
		if (const FWidgetPurposeNameColumn* NameCol = Core->GetColumn<FWidgetPurposeNameColumn>(PurposeRow))
		{
			Key = FString::Printf(TEXT("%s.%s.%s"),
				*NameCol->Namespace.ToString(),
				*NameCol->Name.ToString(),
				*NameCol->Frame.ToString());
		}
		Groups->SetObjectField(Key, Group);
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetObjectField(TEXT("groupedByPurpose"), Groups);
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListFactoriesByPurposeAndColumns(
	const FString& PurposeRowHandle, const TArray<FString>& Columns,
	const FString& MatchApproach, bool bIncludeDecorators)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	if (PurposeRowHandle.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: PurposeRowHandle"));
	}
	if (Columns.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: Columns"));
	}

	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	const RowHandle PurposeRow = ParseRowHandle(PurposeRowHandle);
	if (!Core->IsRowAvailable(PurposeRow))
	{
		return JsonError(FString::Printf(TEXT("Purpose row not found: %s"), *PurposeRowHandle));
	}

	TArray<TWeakObjectPtr<const UScriptStruct>> Cols;
	FString Err;
	if (!ResolveColumns(Columns, Cols, Err))
	{
		return JsonError(Err);
	}

	IUiProvider::EMatchApproach Approach;
	if (!ParseMatchApproach(MatchApproach, Approach, Err))
	{
		return JsonError(Err);
	}

	TArray<TSharedPtr<FJsonValue>> Entries;
	CollectFactoriesByColumnsForPurpose(Core, Ui, PurposeRow, Cols, Approach,
		bIncludeDecorators, Entries);

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetObjectField(TEXT("purpose"), SerializePurposeRef(Core, PurposeRow));
	Root->SetArrayField(TEXT("factories"), Entries);
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListFactoriesByConstructor(const FString& ConstructorTypePath)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	if (ConstructorTypePath.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: ConstructorTypePath"));
	}

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	FEditorDataStorageColumnSerializer& Serializer = GetSerializer();
	const UScriptStruct* TargetStruct = Serializer.ResolveColumnType(ConstructorTypePath);
	if (!TargetStruct)
	{
		return JsonError(FString::Printf(
			TEXT("Unknown constructor type: %s"), *ConstructorTypePath));
	}

	using namespace UE::Editor::DataStorage::Queries;

	FQueryDescription Desc;
	Desc.Action = FQueryDescription::EActionType::Select;
	Desc.SelectionTypes.Add(FWidgetFactoryConstructorTypeInfoColumn::StaticStruct());
	Desc.SelectionAccessTypes.Add(EQueryAccessType::ReadOnly);
	Desc.SelectionMetaData.AddDefaulted();

	FScopedQuery Q(Core, Core->RegisterQuery(MoveTemp(Desc)));
	if (!Q.IsValid())
	{
		return JsonError(TEXT("Failed to register query"));
	}

	TArray<RowHandle> Matches;
	Core->RunQuery(Q.Handle,
		[Core, TargetStruct, &Matches](const FQueryDescription&, IDirectQueryContext& Ctx)
		{
			for (const RowHandle Row : Ctx.GetRowHandles())
			{
				const FWidgetFactoryConstructorTypeInfoColumn* CtorCol =
					Core->GetColumn<FWidgetFactoryConstructorTypeInfoColumn>(Row);
				if (CtorCol && CtorCol->Constructor.Get() == TargetStruct)
				{
					Matches.Add(Row);
				}
			}
		});

	TArray<TSharedPtr<FJsonValue>> Arr;
	for (const RowHandle FactoryRow : Matches)
	{
		Arr.Add(MakeShared<FJsonValueObject>(SerializeFactoryEntry(Core, FactoryRow)));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("constructorTypePath"), ConstructorTypePath);
	Root->SetArrayField(TEXT("factories"), Arr);
	Root->SetNumberField(TEXT("total"), Matches.Num());
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::GetFactory(const FString& FactoryRowHandle)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	if (FactoryRowHandle.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: FactoryRowHandle"));
	}

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle FactoryRow = ParseRowHandle(FactoryRowHandle);
	if (!Core->IsRowAvailable(FactoryRow))
	{
		return JsonError(FString::Printf(TEXT("Factory row not found: %s"), *FactoryRowHandle));
	}

	return JsonToString(SerializeFactoryEntry(Core, FactoryRow));
}

// ===========================================================================
// Hierarchy
// ===========================================================================

namespace UE::Editor::DataStorage::Toolset::Private
{
	/** Recursively build the purpose hierarchy tree under StartRow. */
	TSharedPtr<FJsonObject> BuildHierarchyNode(
		ICoreProvider* Core,
		FHierarchyHandle Hierarchy,
		RowHandle Row,
		int32 Depth,
		int32 MaxDepth)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;

		TSharedPtr<FJsonObject> Node = SerializePurposeRef(Core, Row);

		if (Depth >= MaxDepth)
		{
			Node->SetArrayField(TEXT("children"), {});
			return Node;
		}

		TArray<TSharedPtr<FJsonValue>> ChildArr;
		Core->IterateChildren(Hierarchy, Row,
			[Core, Hierarchy, Depth, MaxDepth, &ChildArr](const ICoreProvider&, RowHandle Child) -> bool
			{
				ChildArr.Add(MakeShared<FJsonValueObject>(
					BuildHierarchyNode(Core, Hierarchy, Child, Depth + 1, MaxDepth)));
				return true;
			});
		Node->SetArrayField(TEXT("children"), ChildArr);
		return Node;
	}
}

FString UEditorDataStorageUIToolset::GetPurposeHierarchy(
	const FString& RootNamespace, const FString& RootName, const FString& RootFrame, int32 MaxDepth)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	using namespace UE::Editor::DataStorage::Toolset::Private;

	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	MaxDepth = FMath::Clamp(MaxDepth, DescendantDepthMin, DescendantDepthMax);

	const FHierarchyHandle Hierarchy = Core->FindHierarchyByName(WidgetPurposesHierarchy);
	if (!Core->IsValidHierarchyHandle(Hierarchy))
	{
		return JsonError(TEXT("WidgetPurposesHierarchy not registered"));
	}

	TArray<RowHandle> Roots;
	if (RootNamespace.IsEmpty())
	{
		// Walk every purpose row and pick the ones whose parent is invalid.
		TArray<RowHandle> AllPurposes;
		CollectAllPurposeRows(Core, AllPurposes);
		for (const RowHandle Row : AllPurposes)
		{
			if (Core->GetParentRow(Hierarchy, Row) == InvalidRowHandle)
			{
				Roots.Add(Row);
			}
		}
	}
	else
	{
		const FName FrameName = (RootFrame.IsEmpty() || RootFrame == TEXT("None"))
			? NAME_None : FName(*RootFrame);
		const IUiProvider::FPurposeID PurposeID = IUiProvider::FPurposeInfo(
			FName(*RootNamespace), FName(*RootName), FrameName).GeneratePurposeID();
		const RowHandle SingleRoot = Ui->FindPurpose(PurposeID);
		if (!Core->IsRowAvailable(SingleRoot))
		{
			return JsonError(FString::Printf(TEXT("Purpose not found: %s/%s/%s"),
				*RootNamespace, *RootName, *RootFrame));
		}
		Roots.Add(SingleRoot);
	}

	TArray<TSharedPtr<FJsonValue>> RootArr;
	for (const RowHandle Root : Roots)
	{
		RootArr.Add(MakeShared<FJsonValueObject>(
			BuildHierarchyNode(Core, Hierarchy, Root, 0, MaxDepth)));
	}

	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetArrayField(TEXT("roots"), RootArr);
	Out->SetNumberField(TEXT("maxDepth"), MaxDepth);
	return JsonToString(Out);
}

#endif // !UE_BUILD_SHIPPING
