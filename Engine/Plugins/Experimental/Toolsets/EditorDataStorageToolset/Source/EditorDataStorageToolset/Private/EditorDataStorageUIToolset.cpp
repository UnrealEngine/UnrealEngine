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
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/WidgetPurposeColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "Misc/Base64.h"
#include "RenderingThread.h"
#include "Widgets/SVirtualWindow.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Class.h"
#include "UObject/StrongObjectPtr.h"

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

	/**
	 * Run a callback once per row that carries an FTypedElementSlateWidgetReferenceColumn.
	 */
	void ForEachWidgetRow(ICoreProvider* Core, TFunctionRef<void(RowHandle)> Visit)
	{
		using namespace UE::Editor::DataStorage;
    	using namespace UE::Editor::DataStorage::Toolset;
		using namespace UE::Editor::DataStorage::Queries;

		FQueryDescription Desc =
			Select()
			.Where()
				.All<FTypedElementSlateWidgetReferenceColumn>()
			.Compile();
		
		FScopedQuery Q(Core, Core->RegisterQuery(MoveTemp(Desc)));
		if (!Q.IsValid())
		{
			return;
		}
		Core->RunQuery(Q.Handle, [Visit](const FQueryDescription&, IDirectQueryContext& Ctx)
		{
			for (const RowHandle Row : Ctx.GetRowHandles())
			{
				Visit(Row);
			}
		});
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

	/** Build the shared widget-entry JSON shape for one widget row. */
	TSharedPtr<FJsonObject> SerializeWidgetEntry(ICoreProvider* Core, RowHandle WidgetRow)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Toolset;
		
		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("widgetRow"), HandleToStr(static_cast<uint64>(WidgetRow)));

		// Slate widget reference + constructor info.
		const FTypedElementSlateWidgetReferenceColumn* WidgetCol = Core->GetColumn<FTypedElementSlateWidgetReferenceColumn>(WidgetRow);
		const FTedsWidgetDataColumn* WidgetDataCol = Core->GetColumn<FTedsWidgetDataColumn>(WidgetRow);

		if (WidgetCol && WidgetDataCol)
		{
			Entry->SetBoolField(TEXT("isValid"), WidgetCol->Widget.IsValid());
			Entry->SetBoolField(TEXT("containerValid"), WidgetDataCol->TedsWidget.IsValid());

			TSharedPtr<FJsonObject> CtorBlock = MakeShared<FJsonObject>();
			const bool bCtorAlive = WidgetDataCol->WidgetConstructor.IsValid();
			CtorBlock->SetBoolField(TEXT("alive"), bCtorAlive);
			if (bCtorAlive)
			{
				if (TSharedPtr<FTypedElementWidgetConstructor> CtorPtr = WidgetDataCol->WidgetConstructor.Pin())
				{
					if (const UScriptStruct* CtorStruct = CtorPtr->GetTypeInfo())
					{
						CtorBlock->SetStringField(TEXT("typePath"), CtorStruct->GetPathName());
					}
				}
			}
			Entry->SetObjectField(TEXT("constructor"), CtorBlock);
		}
		else
		{
			Entry->SetBoolField(TEXT("isValid"), false);
			Entry->SetBoolField(TEXT("containerValid"), false);
			Entry->SetField(TEXT("constructor"), MakeShared<FJsonValueNull>());
		}

		// Target row (optional).
		if (const FTypedElementRowReferenceColumn* TargetCol =
			Core->GetColumn<FTypedElementRowReferenceColumn>(WidgetRow))
		{
			Entry->SetStringField(TEXT("targetRow"), HandleToStr(static_cast<uint64>(TargetCol->Row)));
		}

		// Purpose reference (optional).
		if (const FWidgetPurposeReferenceColumn* PurposeRefCol =
			Core->GetColumn<FWidgetPurposeReferenceColumn>(WidgetRow))
		{
			Entry->SetObjectField(TEXT("purpose"),
				SerializePurposeRef(Core, PurposeRefCol->PurposeRowHandle));
		}

		// Color (optional, serialize via existing UPROPERTY column path).
		if (const FSlateColorColumn* ColorCol = Core->GetColumn<FSlateColorColumn>(WidgetRow))
		{
			FEditorDataStorageColumnSerializer& Serializer = GetSerializer();
			Entry->SetObjectField(TEXT("color"),
				MakeColumnDataEntry(*FSlateColorColumn::StaticStruct(),
					const_cast<FSlateColorColumn*>(ColorCol), Serializer));
		}

		// Display name (optional).
		if (const FDisplayNameColumn* NameCol = Core->GetColumn<FDisplayNameColumn>(WidgetRow))
		{
			Entry->SetStringField(TEXT("displayName"), NameCol->DisplayName.ToString());
		}

		// Lifecycle tags.
		Entry->SetBoolField(TEXT("deletesRowOnInvalidate"),
			Core->HasColumns<FTypedElementSlateWidgetReferenceDeletesRowTag>(WidgetRow));
		Entry->SetBoolField(TEXT("isEditing"),
			Core->HasColumns<FIsInEditingModeTag>(WidgetRow));

		return Entry;
	}
}

// ===========================================================================
// Stats / Discovery
// ===========================================================================

FString UEditorDataStorageUIToolset::Stats()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	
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
		for (const TableHandle Derivative : Info.Derivatives)
		{
			Core->ListTableRows(Derivative, [&Count](FRowHandleArrayView Chunk) { Count += Chunk.Num(); });
		}
		return Count;
	};

	const int32 PurposeCount   = CountRowsInTable(Toolset::Private::WidgetPurposeTableName);
	const int32 FactoryCount   = CountRowsInTable(Toolset::Private::WidgetFactoryTableName);
	const int32 DecoratorCount = CountRowsInTable(Toolset::Private::DecoratorFactoryTableName);

	int32 ExtensionCount = 0;
	Ui->ListExtensions([&ExtensionCount](FName) { ++ExtensionCount; });

	int32 WidgetRowCount = 0;
	Toolset::Private::ForEachWidgetRow(Core, [&WidgetRowCount](RowHandle) { ++WidgetRowCount; });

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
	
	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	Offset = FMath::Max(0, Offset);
	Limit  = FMath::Clamp(Limit, PaginationMinLimit, PaginationMaxLimit);

	TArray<RowHandle> AllRows;
	Toolset::Private::CollectAllPurposeRows(Core, AllRows);

	TArray<TSharedPtr<FJsonValue>> Arr;
	const int32 Total = AllRows.Num();
	for (int32 i = Offset; i < AllRows.Num() && Arr.Num() < Limit; ++i)
	{
		Arr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializePurposeDetails(Core, AllRows[i])));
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

	TSharedPtr<FJsonObject> Root = Toolset::Private::SerializePurposeDetails(Core, PurposeRow);

	// Children from WidgetPurposesHierarchy.
	const FHierarchyHandle HierarchyHandle = Core->FindHierarchyByName(Toolset::Private::WidgetPurposesHierarchy);
	if (Core->IsValidHierarchyHandle(HierarchyHandle))
	{
		TArray<TSharedPtr<FJsonValue>> ChildArr;
		Core->IterateChildren(HierarchyHandle, PurposeRow,
			[Core, &ChildArr](const ICoreProvider&, RowHandle Child) -> bool
			{
				ChildArr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializePurposeRef(Core, Child)));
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

	TSharedPtr<FJsonObject> Root = Toolset::Private::SerializePurposeDetails(Core, PurposeRow);

	const FHierarchyHandle HierarchyHandle = Core->FindHierarchyByName(Toolset::Private::WidgetPurposesHierarchy);
	if (Core->IsValidHierarchyHandle(HierarchyHandle))
	{
		TArray<TSharedPtr<FJsonValue>> ChildArr;
		Core->IterateChildren(HierarchyHandle, PurposeRow,
			[Core, &ChildArr](const ICoreProvider&, RowHandle Child) -> bool
			{
				ChildArr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializePurposeRef(Core, Child)));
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
	
	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	const RowHandle DefaultRow = Ui->FindPurpose(Ui->GetDefaultWidgetPurposeID());
	const RowHandle GeneralRow = Ui->FindPurpose(Ui->GetGeneralWidgetPurposeID());

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetObjectField(TEXT("default"), Toolset::Private::SerializePurposeRef(Core, DefaultRow));
	Root->SetObjectField(TEXT("general"), Toolset::Private::SerializePurposeRef(Core, GeneralRow));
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

	CollectFromTable(Toolset::Private::WidgetFactoryTableName);
	if (bIncludeDecorators)
	{
		CollectFromTable(Toolset::Private::DecoratorFactoryTableName);
	}

	TArray<TSharedPtr<FJsonValue>> Arr;
	const int32 Total = AllRows.Num();
	for (int32 i = Offset; i < AllRows.Num() && Arr.Num() < Limit; ++i)
	{
		Arr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializeFactoryEntry(Core, AllRows[i])));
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
		Arr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializeFactoryEntry(Core, Matches[i])));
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
	if (!Toolset::Private::ResolveColumns(Columns, Cols, Err))
	{
		return JsonError(Err);
	}

	IUiProvider::EMatchApproach Approach;
	if (!Toolset::Private::ParseMatchApproach(MatchApproach, Approach, Err))
	{
		return JsonError(Err);
	}

	TArray<RowHandle> PurposeRows;
	Toolset::Private::CollectAllPurposeRows(Core, PurposeRows);

	TSharedPtr<FJsonObject> Groups = MakeShared<FJsonObject>();

	for (const RowHandle PurposeRow : PurposeRows)
	{
		TArray<TSharedPtr<FJsonValue>> Entries;
		Toolset::Private::CollectFactoriesByColumnsForPurpose(Core, Ui, PurposeRow, Cols, Approach,
			bIncludeDecorators, Entries);

		if (Entries.IsEmpty())
		{
			continue;
		}

		TSharedPtr<FJsonObject> Group = MakeShared<FJsonObject>();
		Group->SetObjectField(TEXT("purpose"), Toolset::Private::SerializePurposeRef(Core, PurposeRow));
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
	if (!Toolset::Private::ResolveColumns(Columns, Cols, Err))
	{
		return JsonError(Err);
	}

	IUiProvider::EMatchApproach Approach;
	if (!Toolset::Private::ParseMatchApproach(MatchApproach, Approach, Err))
	{
		return JsonError(Err);
	}

	TArray<TSharedPtr<FJsonValue>> Entries;
	Toolset::Private::CollectFactoriesByColumnsForPurpose(Core, Ui, PurposeRow, Cols, Approach,
		bIncludeDecorators, Entries);

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetObjectField(TEXT("purpose"), Toolset::Private::SerializePurposeRef(Core, PurposeRow));
	Root->SetArrayField(TEXT("factories"), Entries);
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListFactoriesByConstructor(const FString& ConstructorTypePath)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	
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
		Arr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializeFactoryEntry(Core, FactoryRow)));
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

	return JsonToString(Toolset::Private::SerializeFactoryEntry(Core, FactoryRow));
}

// ===========================================================================
// Widget rows
// ===========================================================================

FString UEditorDataStorageUIToolset::ListWidgetRows(int32 Offset, int32 Limit)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	
	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	Offset = FMath::Max(0, Offset);
	Limit  = FMath::Clamp(Limit, PaginationMinLimit, PaginationMaxLimit);

	TArray<RowHandle> AllRows;
	Toolset::Private::ForEachWidgetRow(Core, [&AllRows](RowHandle Row) { AllRows.Add(Row); });

	TArray<TSharedPtr<FJsonValue>> Arr;
	const int32 Total = AllRows.Num();
	for (int32 i = Offset; i < AllRows.Num() && Arr.Num() < Limit; ++i)
	{
		Arr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializeWidgetEntry(Core, AllRows[i])));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetArrayField(TEXT("widgets"), Arr);
	SetPaginationFields(*Root, Total, Offset, Limit);
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::GetWidgetRow(const FString& WidgetRowHandle)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	
	if (WidgetRowHandle.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: WidgetRowHandle"));
	}

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle WidgetRow = ParseRowHandle(WidgetRowHandle);
	if (!Core->IsRowAvailable(WidgetRow))
	{
		return JsonError(FString::Printf(TEXT("Widget row not found: %s"), *WidgetRowHandle));
	}

	TSharedPtr<FJsonObject> Root = Toolset::Private::SerializeWidgetEntry(Core, WidgetRow);

	// Also dump all UPROPERTY columns the row carries.
	FEditorDataStorageColumnSerializer& Serializer = GetSerializer();
	TArray<TSharedPtr<FJsonValue>> ColArr;
	Core->ListColumns(WidgetRow, [&ColArr, &Serializer](void* ColData, const UScriptStruct& ColType)
	{
		ColArr.Add(MakeShared<FJsonValueObject>(MakeColumnDataEntry(ColType, ColData, Serializer)));
	});
	Root->SetArrayField(TEXT("columns"), ColArr);

	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListWidgetRowsByTargetRow(const FString& TargetRowHandle)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	
	if (TargetRowHandle.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: TargetRowHandle"));
	}

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle TargetRow = ParseRowHandle(TargetRowHandle);

	using namespace UE::Editor::DataStorage::Queries;

	FQueryDescription Desc =
		Select()
			.ReadOnly<FTypedElementRowReferenceColumn>()
		.Where()
			.All<FTypedElementSlateWidgetReferenceColumn>()
		.Compile();
	
	FScopedQuery Q(Core, Core->RegisterQuery(MoveTemp(Desc)));
	if (!Q.IsValid())
	{
		return JsonError(TEXT("Failed to register query"));
	}

	TArray<RowHandle> Matches;
	Core->RunQuery(Q.Handle,
	CreateDirectQueryCallbackBinding([TargetRow, &Matches](IDirectQueryContext& Context, RowHandle Row, const FTypedElementRowReferenceColumn& RowReferenceColumn)
		{
			if (RowReferenceColumn.Row == TargetRow)
			{
				Matches.Add(Row);
			}
		}));

	TArray<TSharedPtr<FJsonValue>> Arr;
	Arr.Reserve(Matches.Num());
	for (const RowHandle WidgetRow : Matches)
	{
		Arr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializeWidgetEntry(Core, WidgetRow)));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("targetRow"), HandleToStr(static_cast<uint64>(TargetRow)));
	Root->SetArrayField(TEXT("widgets"), Arr);
	Root->SetNumberField(TEXT("total"), Matches.Num());
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListWidgetRowsByPurpose(const FString& PurposeRowHandle)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	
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

	using namespace UE::Editor::DataStorage::Queries;

	FQueryDescription Desc =
		Select()
			.ReadOnly<FWidgetPurposeReferenceColumn>()
		.Where()
			.All<FTypedElementSlateWidgetReferenceColumn>()
		.Compile();

	FScopedQuery Q(Core, Core->RegisterQuery(MoveTemp(Desc)));
	if (!Q.IsValid())
	{
		return JsonError(TEXT("Failed to register query"));
	}

	TArray<RowHandle> Matches;
	
	Core->RunQuery(Q.Handle,
		CreateDirectQueryCallbackBinding([PurposeRow, &Matches](IDirectQueryContext& Context, RowHandle Row, const FWidgetPurposeReferenceColumn& PurposeReferenceColumn)
			{
				if (PurposeReferenceColumn.PurposeRowHandle == PurposeRow)
				{
					Matches.Add(Row);
				}
			}));
	

	TArray<TSharedPtr<FJsonValue>> Arr;
	Arr.Reserve(Matches.Num());
	for (const RowHandle WidgetRow : Matches)
	{
		Arr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializeWidgetEntry(Core, WidgetRow)));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetObjectField(TEXT("purpose"), Toolset::Private::SerializePurposeRef(Core, PurposeRow));
	Root->SetArrayField(TEXT("widgets"), Arr);
	Root->SetNumberField(TEXT("total"), Matches.Num());
	return JsonToString(Root);
}

FString UEditorDataStorageUIToolset::ListWidgetRowsByConstructor(const FString& ConstructorTypePath)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	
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

	FQueryDescription Desc =
		Select()
			.ReadOnly<FTypedElementSlateWidgetReferenceColumn>()
		.Compile();

	FScopedQuery Q(Core, Core->RegisterQuery(MoveTemp(Desc)));
	if (!Q.IsValid())
	{
		return JsonError(TEXT("Failed to register query"));
	}

	TArray<RowHandle> Matches;
	
	Core->RunQuery(Q.Handle,
		CreateDirectQueryCallbackBinding([TargetStruct, &Matches](IDirectQueryContext& Context, RowHandle Row, const FTypedElementSlateWidgetReferenceColumn& WidgetColumn)
			{
				if (TSharedPtr<FTypedElementWidgetConstructor> CtorPtr = WidgetColumn.WidgetConstructor.Pin())
				{
					if (CtorPtr->GetTypeInfo() == TargetStruct)
					{
						Matches.Add(Row);
					}
				}
				
			}));
	
	TArray<TSharedPtr<FJsonValue>> Arr;
	Arr.Reserve(Matches.Num());
	for (const RowHandle WidgetRow : Matches)
	{
		Arr.Add(MakeShared<FJsonValueObject>(Toolset::Private::SerializeWidgetEntry(Core, WidgetRow)));
	}

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("constructorTypePath"), ConstructorTypePath);
	Root->SetArrayField(TEXT("widgets"), Arr);
	Root->SetNumberField(TEXT("total"), Matches.Num());
	return JsonToString(Root);
}

// ===========================================================================
// Snapshots
// ===========================================================================

namespace UE::Editor::DataStorage::Toolset::Private
{
	static constexpr int32 SnapshotMinDim = 1;
	static constexpr int32 SnapshotMaxDim = 4096;

	/**
	 * Pin a TEDS widget row's SWidget, render it to a PNG. Returns true on success;
	 * on failure OutError is populated. Game-thread only.
	 */
	bool RenderWidgetToPng(
		ICoreProvider* Core,
		RowHandle WidgetRow,
		int32 RequestedWidth,
		int32 RequestedHeight,
		TArray64<uint8>& OutPng,
		int32& OutWidth,
		int32& OutHeight,
		FString& OutError)
	{
		const FTypedElementSlateWidgetReferenceColumn* WidgetCol =
			Core->GetColumn<FTypedElementSlateWidgetReferenceColumn>(WidgetRow);
		if (!WidgetCol)
		{
			OutError = TEXT("Widget row has no FTypedElementSlateWidgetReferenceColumn");
			return false;
		}

		TSharedPtr<SWidget> Widget = WidgetCol->Widget.Pin();
		if (!Widget.IsValid())
		{
			OutError = TEXT("Widget weak ptr expired");
			return false;
		}

		// Wrap in a transient virtual window. SVirtualWindow::SetContent reparents the
		// widget, but every TEDS-managed widget is held strongly elsewhere (via the
		// container TedsWidget or the Slate hierarchy), so this is a no-op for ownership;
		// the SVirtualWindow drops the content reference when it goes out of scope here.
		TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow);
		Window->SetContent(Widget.ToSharedRef());

		// Prepass first; only after SlatePrepass is GetDesiredSize valid.
		Window->SlatePrepass(1.0f);

		FVector2D Size;
		if (RequestedWidth > 0 && RequestedHeight > 0)
		{
			Size = FVector2D(RequestedWidth, RequestedHeight);
		}
		else
		{
			Size = Widget->GetDesiredSize();
			if (RequestedWidth > 0) Size.X = RequestedWidth;
			if (RequestedHeight > 0) Size.Y = RequestedHeight;
		}

		const int32 Width = FMath::Clamp(FMath::CeilToInt(Size.X), SnapshotMinDim, SnapshotMaxDim);
		const int32 Height = FMath::Clamp(FMath::CeilToInt(Size.Y), SnapshotMinDim, SnapshotMaxDim);
		if (Width <= 0 || Height <= 0)
		{
			OutError = TEXT("Widget desired size is zero; pass explicit Width/Height");
			return false;
		}

		const FVector2D FinalSize(Width, Height);
		Window->Resize(FinalSize);

		// Create render target (gamma-corrected, default filter). Hold a GC root for
		// the duration of the helper so the transient target doesn't get reaped mid-render.
		UTextureRenderTarget2D* RenderTarget =
			FWidgetRenderer::CreateTargetFor(FinalSize, TF_Default, /*bUseGammaCorrection*/ true);
		if (!RenderTarget)
		{
			OutError = TEXT("Failed to create render target");
			return false;
		}
		TStrongObjectPtr<UTextureRenderTarget2D> RenderTargetGuard(RenderTarget);

		FWidgetRenderer Renderer(/*bUseGammaCorrection*/ true, /*bClearTarget*/ true);
		Renderer.DrawWindow(
			RenderTarget,
			Window->GetHittestGrid(),
			Window,
			/*Scale*/ 1.0f,
			FinalSize,
			/*DeltaTime*/ 0.0f);

		// Block until the render thread has executed the queued draws so the readback
		// sees the drawn frame.
		FlushRenderingCommands();

		FImage Image;
		if (!FImageUtils::GetRenderTargetImage(RenderTarget, Image))
		{
			OutError = TEXT("Failed to read pixels from render target");
			return false;
		}

		if (!FImageUtils::CompressImage(OutPng, TEXT("png"), Image))
		{
			OutError = TEXT("Failed to encode PNG");
			return false;
		}

		OutWidth = Width;
		OutHeight = Height;
		return true;
	}
}

FString UEditorDataStorageUIToolset::RenderWidget(
	const FString& WidgetRowHandle, int32 Width, int32 Height)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Toolset;
	
	if (WidgetRowHandle.IsEmpty())
	{
		return JsonError(TEXT("Missing argument: WidgetRowHandle"));
	}
	if (!IsInGameThread())
	{
		return JsonError(TEXT("RenderWidget must run on the game thread"));
	}

	ICoreProvider* Core = GetCoreProvider();
	if (!Core)
	{
		return JsonError(TEXT("TEDS not available"));
	}

	const RowHandle WidgetRow = ParseRowHandle(WidgetRowHandle);
	if (!Core->IsRowAvailable(WidgetRow))
	{
		return JsonError(FString::Printf(TEXT("Widget row not found: %s"), *WidgetRowHandle));
	}

	TArray64<uint8> Png;
	int32 OutW = 0;
	int32 OutH = 0;
	FString Err;
	if (!Toolset::Private::RenderWidgetToPng(Core, WidgetRow, Width, Height, Png, OutW, OutH, Err))
	{
		return JsonError(Err);
	}

	const FString Base64 = FBase64::Encode(Png.GetData(), static_cast<uint32>(Png.Num()));

	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("widgetRow"), HandleToStr(static_cast<uint64>(WidgetRow)));
	Root->SetNumberField(TEXT("width"), OutW);
	Root->SetNumberField(TEXT("height"), OutH);
	Root->SetStringField(TEXT("format"), TEXT("png"));
	Root->SetStringField(TEXT("encoding"), TEXT("base64"));
	Root->SetStringField(TEXT("image"), Base64);
	return JsonToString(Root);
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
	
	ICoreProvider* Core = GetCoreProvider();
	IUiProvider* Ui = GetUiProvider();
	if (!Core || !Ui)
	{
		return JsonError(TEXT("TEDS UI not available"));
	}

	MaxDepth = FMath::Clamp(MaxDepth, DescendantDepthMin, DescendantDepthMax);

	const FHierarchyHandle Hierarchy = Core->FindHierarchyByName(Toolset::Private::WidgetPurposesHierarchy);
	if (!Core->IsValidHierarchyHandle(Hierarchy))
	{
		return JsonError(TEXT("WidgetPurposesHierarchy not registered"));
	}

	TArray<RowHandle> Roots;
	if (RootNamespace.IsEmpty())
	{
		// Walk every purpose row and pick the ones whose parent is invalid.
		TArray<RowHandle> AllPurposes;
		Toolset::Private::CollectAllPurposeRows(Core, AllPurposes);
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
			Toolset::Private::BuildHierarchyNode(Core, Hierarchy, Root, 0, MaxDepth)));
	}

	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetArrayField(TEXT("roots"), RootArr);
	Out->SetNumberField(TEXT("maxDepth"), MaxDepth);
	return JsonToString(Out);
}

#endif // !UE_BUILD_SHIPPING
