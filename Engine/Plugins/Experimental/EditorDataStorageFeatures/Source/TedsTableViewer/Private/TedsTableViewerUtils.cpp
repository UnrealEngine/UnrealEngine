// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsTableViewerUtils.h"

#include "GameFramework/Actor.h"
#include "DataStorage/Debug/Log.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementIconOverrideColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Styling/SlateIconFinder.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Widgets/SRowToolTip.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TedsTableViewerUtils)

namespace UE::Editor::DataStorage::TableViewerUtils
{
	static FName TableViewerWidgetTableName("Editor_TableViewerWidgetTable");
	static FName TableViewerWidgetHierarchyName("TableViewerWidgetHierarchy");
	static FName TableViewerRowWidgetTableName("Editor_TableViewerRowWidgetTable");
	static uint32 MaxTableViewerRowWidgetRows = 15000;

	FName GetWidgetTableName()
	{
		return TableViewerWidgetTableName;
	}

	FName GetWidgetHierarchyName()
	{
		return TableViewerWidgetHierarchyName;
	}

	FName GetRowWidgetTableName()
	{
		return TableViewerRowWidgetTableName;
	}

	IUiProvider::FPurposeID GetRowWidgetPurposeID()
	{
		return IUiProvider::FPurposeInfo("TableViewer", "Row", NAME_None).GeneratePurposeID();
	}

	const UScriptStruct* GetTableViewerCellWidgetTag(ICoreProvider& DataStorage, const FName& TableViewerIdentifier)
	{
		return DataStorage.GenerateDynamicColumnType(*FTedsDynamicTableViewerCellWidgetTag::StaticStruct(), TableViewerIdentifier);
	}
	
	// TEDS UI TODO: Maybe the widget can specify a user facing name derived from the matched columns instead of trying to find the longest matching name
	FName FindLongestMatchingName(TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes, int32 DefaultNameIndex)
	{
		// The name identifies the column in saved layouts, so it can't follow the order the columns happened to be matched in.
		TArray<TWeakObjectPtr<const UScriptStruct>, TInlineAllocator<8>> SortedColumnTypes(ColumnTypes.GetData(), ColumnTypes.Num());
		SortedColumnTypes.Sort(
			[](const TWeakObjectPtr<const UScriptStruct>& Lhs, const TWeakObjectPtr<const UScriptStruct>& Rhs)
			{
				return Lhs->GetName() < Rhs->GetName();
			});

		switch (SortedColumnTypes.Num())
		{
		case 0:
			return FName(TEXT("Column"), DefaultNameIndex);
		case 1:
			return FName(SortedColumnTypes[0]->GetDisplayNameText().ToString());
		default:
			{
				FText LongestMatchText = SortedColumnTypes[0]->GetDisplayNameText();
				FStringView LongestMatch = LongestMatchText.ToString();
				const TWeakObjectPtr<const UScriptStruct>* It = SortedColumnTypes.GetData();
				const TWeakObjectPtr<const UScriptStruct>* ItEnd = It + SortedColumnTypes.Num();
				++It; // Skip the first entry as that's already set.
				for (; It != ItEnd; ++It)
				{
					FText NextMatchText = (*It)->GetDisplayNameText();
					FStringView NextMatch = NextMatchText.ToString();

					int32 MatchSize = 0;
					auto ItLeft = LongestMatch.begin();
					auto ItLeftEnd = LongestMatch.end();
					auto ItRight = NextMatch.begin();
					auto ItRightEnd = NextMatch.end();
					while (
						ItLeft != ItLeftEnd &&
						ItRight != ItRightEnd &&
						*ItLeft == *ItRight)
					{
						++MatchSize;
						++ItLeft;
						++ItRight;
					}

					// At least 3 letters have to match to avoid single or double letter names which typically mean nothing.
					if (MatchSize > 2)
					{
						LongestMatch.LeftInline(MatchSize);
					}
					else
					{
						// There are not enough characters in the string that match. Just return the name of the first column
						return FName(SortedColumnTypes[0]->GetDisplayNameText().ToString());
					}
				}
				return FName(LongestMatch);
			}
		};
	}
	
	TArray<TWeakObjectPtr<const UScriptStruct>> CreateVerifiedColumnTypeArray(TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes)
	{
		TArray<TWeakObjectPtr<const UScriptStruct>> VerifiedColumnTypes;
		VerifiedColumnTypes.Reserve(ColumnTypes.Num());
		for (const TWeakObjectPtr<const UScriptStruct>& ColumnType : ColumnTypes)
		{
			if (ColumnType.IsValid())
			{
				VerifiedColumnTypes.Add(ColumnType.Get());
			}
			else
			{
				UE_LOGF(LogEditorDataStorage, Verbose, "Invalid column provided to the table viewer");
			}
		}
		return VerifiedColumnTypes;
	}

	IUiProvider::FWidgetConstructorPtr CreateHeaderWidgetConstructor(IUiProvider& StorageUi,
		const FMetaDataView& InMetaData, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes, RowHandle PurposeRow)
	{
		using MatchApproach = IUiProvider::EMatchApproach;

		TArray<TWeakObjectPtr<const UScriptStruct>> VerifiedColumnTypes = CreateVerifiedColumnTypeArray(ColumnTypes);
		IUiProvider::FWidgetConstructorPtr Constructor = nullptr;

		StorageUi.CreateWidgetConstructors(PurposeRow, MatchApproach::ExactMatch, VerifiedColumnTypes, InMetaData,
				[&Constructor, VerifiedColumnTypes](
					IUiProvider::FWidgetConstructorPtr WidgetConstructor, 
					TConstArrayView<TWeakObjectPtr<const UScriptStruct>> MatchedColumnTypes)
				{
					if (VerifiedColumnTypes.Num() == MatchedColumnTypes.Num())
					{
						Constructor = MoveTemp(WidgetConstructor);
					}
					// Either this was the exact match so no need to search further or the longest possible chain didn't match so the next ones will 
					// always be shorter in both cases just return.
					return false;
				});
		
		return Constructor;
	}

	const FSlateBrush* GetIconForRow(ICoreProvider* DataStorage, RowHandle Row)
	{
		static TMap<FName, const FSlateBrush*> CachedIconMap;

		auto FindCachedIcon = [](const FName& IconName) -> const FSlateBrush*
		{
			if (const FSlateBrush** CachedBrush = CachedIconMap.Find(IconName))
			{
				if (*CachedBrush)
				{
					return *CachedBrush;
				}
			}
			return nullptr;
		};

		// Look for any icon overrides
		if(const FTypedElementIconOverrideColumn* IconOverrideColumn = DataStorage->GetColumn<FTypedElementIconOverrideColumn>(Row))
		{
			const FName IconName = IconOverrideColumn->IconName;

			if(const FSlateBrush* CachedBrush = FindCachedIcon(IconName))
			{
				return CachedBrush;
			}
			else if(const FSlateBrush* CustomBrush = FSlateIconFinder::FindIcon(IconName).GetOptionalIcon())
			{
				CachedIconMap.Add(IconName, CustomBrush);
				return CustomBrush;
			}
		}
		// Otherwise find the icon from the type information if available
		else if (const FTypedElementClassTypeInfoColumn* TypeInfoColumn = DataStorage->GetColumn<FTypedElementClassTypeInfoColumn>(Row))
		{
			if (const UClass* Type = TypeInfoColumn->TypeInfo.Get())
			{
				const FName IconName = Type->GetFName();

				if(const FSlateBrush* CachedBrush = FindCachedIcon(IconName))
				{
					return CachedBrush;
				}
				else if(const FSlateBrush* TypeBrush = FSlateIconFinder::FindIconBrushForClass(Type))
				{
					CachedIconMap.Add(IconName, TypeBrush);
					return TypeBrush;
				}
			}
		}
		
		// Fallback to the regular actor icon if we haven't found any specific icon
		return FSlateIconFinder::FindIconForClass(AActor::StaticClass()).GetOptionalIcon();

	}

	void CreateRowMappingKey(const FName& InHierarchyIdentifier, const RowHandle InItem, FMapKey& OutMapKey)
	{
		OutMapKey = FMapKey(FString::Printf(TEXT("%s.%llu"), *InHierarchyIdentifier.ToString(), InItem.AsNumber()));
	}
	
	RowHandle GetTableViewerRowUiRow(const ICoreProvider* DataStorage, const RowHandle ChildWidgetRow)
	{
		const FHierarchyHandle WidgetHierarchy = DataStorage->FindHierarchyByName(GetWidgetHierarchyName());
		RowHandle ParentRow = ChildWidgetRow;
		while (ParentRow != InvalidRowHandle)
		{
			ParentRow = DataStorage->GetParentRow(WidgetHierarchy, ParentRow);
			if (DataStorage->HasColumns<FTableViewerRowTag>(ParentRow))
			{
				break;
			}
		}
		return ParentRow;
	}

	RowHandle GetTableViewerUiRow(const ICoreProvider* DataStorage, const RowHandle ChildWidgetRow)
	{
		const FHierarchyHandle WidgetHierarchy = DataStorage->FindHierarchyByName(GetWidgetHierarchyName());
		RowHandle ParentRow = ChildWidgetRow;
		while (ParentRow != InvalidRowHandle)
		{
			ParentRow = DataStorage->GetParentRow(WidgetHierarchy, ParentRow);
			if (DataStorage->HasColumns<FTableViewerTag>(ParentRow))
			{
				break;
			}
		}
		return ParentRow;
	}

	// Helper to get all UI Rows for a given TableViewer
	void GetAllTableViewerUIRows(const ICoreProvider* DataStorage, const RowHandle TableViewerRowHandle, TArray<RowHandle>& OutRows)
	{
		if (DataStorage)
		{
			DataStorage->WalkDepthFirst(DataStorage->FindHierarchyByName(GetWidgetHierarchyName()), TableViewerRowHandle,
			[&OutRows](const ICoreProvider& Context, RowHandle, const RowHandle Target)
			{
				if (Context.HasColumns<FTedsTableViewerRowTag>(Target))
				{
					OutRows.Add(Target);
				}
			});
		}
	}

	void RemoveAllTableViewerUIRows(ICoreProvider* DataStorage, const RowHandle TableViewerRowHandle)
	{
		// Remove any rows attached to this table and the dynamic table
		if (DataStorage)
		{
			TArray<RowHandle> ChildUIRows;
			GetAllTableViewerUIRows(DataStorage, TableViewerRowHandle, ChildUIRows);
			DataStorage->BatchRemoveRows(ChildUIRows);
		}
	}

	void DeactivateAllTableViewerUIRows(ICoreProvider* DataStorage, const RowHandle TableViewerRowHandle,
		const FTedsConditionalUIRowTags* ConditionalUIRowTagsToRemove)
	{
		// Deactivate any rows attached to this table and the dynamic table
		if (DataStorage)
		{
			TArray<RowHandle> ChildUIRows;
			GetAllTableViewerUIRows(DataStorage, TableViewerRowHandle, ChildUIRows);
			if (ConditionalUIRowTagsToRemove)
			{
				ConditionalUIRowTagsToRemove->Remove(*DataStorage, ChildUIRows);
			}
			DataStorage->BatchAddRemoveColumns(ChildUIRows, { FTedsTableViewerInactiveRowTag::StaticStruct() }, {});
		}
	}

	RowHandle FindTableViewerUIRow(const ICoreProvider& DataStorage, const FName& TableViewerIdentifier, RowHandle Item,
		const FGetTableViewerRowMapping& GetTableViewerRowMapping)
	{
		FMapKey MappingKey;
		if (GetTableViewerRowMapping.IsBound())
		{
			GetTableViewerRowMapping.Execute(TableViewerIdentifier, Item, MappingKey);
		}
		if (!MappingKey.IsSet())
		{
			CreateRowMappingKey(TableViewerIdentifier, Item, MappingKey);
		}
		return DataStorage.LookupMappedRow(TableViewerUIRowMappingDomain, MappingKey);
	}

	bool IsTableViewerUIRowSelectable(const ICoreProvider& DataStorage, RowHandle UIRow)
	{
		return !DataStorage.IsRowAvailable(UIRow) || !DataStorage.HasColumns<FTedsTableViewerUnselectableRowTag>(UIRow);
	}
	
	void SetHighlightText(ICoreProvider* DataStorage, RowHandle TableViewerRow, const FText& InHighlightText)
	{
		if (!DataStorage || !DataStorage->IsRowAvailable(TableViewerRow))
		{
			return;
		}

		// AddColumn placement-news over an existing column without destructing it, leaking the old FText data; assign in place instead.
		if (FHighlightTextColumn* HighlightTextColumn = DataStorage->GetColumn<FHighlightTextColumn>(TableViewerRow))
		{
			HighlightTextColumn->HighlightText = InHighlightText;
		}
		else
		{
			DataStorage->AddColumn<FHighlightTextColumn>(TableViewerRow, { .HighlightText = InHighlightText });
		}
	}

	TAttribute<FText> GetHighlightTextAttribute(TNotNull<ICoreProvider*> DataStorage, RowHandle WidgetRow)
	{
		FAttributeBinder Binder(GetTableViewerUiRow(DataStorage, WidgetRow), DataStorage);
		return Binder.BindData(&FHighlightTextColumn::HighlightText);
	}

	void AssignRowToolTip(const TSharedRef<SWidget>& InSlateOwner, RowHandle InDataRow, RowHandle InParentWidgetRow)
	{
		InSlateOwner->SetToolTip(SNew(SRowToolTip).DataRowHandle(InDataRow).ParentWidgetRowHandle(InParentWidgetRow));
	}

	void MarkAsHasRowTooltip(ICoreProvider& InStorage, RowHandle InWidgetRow)
	{
		if (InStorage.IsRowAvailable(InWidgetRow))
		{
			InStorage.AddColumn<FTedsTableViewerHasTooltipTag>(InWidgetRow);
		}
	}

	void ForwardRowTooltipTag(ICoreProvider& InStorage, RowHandle InParentWidgetRow, RowHandle InChildWidgetRow)
	{
		if (InStorage.IsRowAvailable(InChildWidgetRow) && InStorage.HasColumns<FTedsTableViewerHasTooltipTag>(InParentWidgetRow))
		{
			InStorage.AddColumn<FTedsTableViewerHasTooltipTag>(InChildWidgetRow);
		}
	}

	void InitializeAllTableViewerUIRows(ICoreProvider* DataStorage, const TArray<TableViewerItemPtr>& Items,
		const FGetTableViewerRowMapping& GetTableViewerRowMapping, const FName& TableViewerIdentifier,
		const RowHandle TableViewerRowHandle, const bool bAddHierarchyTags, const FTedsConditionalUIRowTags* ConditionalUIRowTags)
	{
		// Have all rows initialize their UI Row counterparts
		if (DataStorage)
		{
			const TableHandle RowWidgetTableHandle = DataStorage->FindTable(GetRowWidgetTableName());
			const FHierarchyHandle WidgetHierarchyHandle = DataStorage->FindHierarchyByName(GetWidgetHierarchyName());

			if (RowWidgetTableHandle != InvalidTableHandle && DataStorage->IsValidHierarchyHandle(WidgetHierarchyHandle))
			{
				// Collected so the conditional tags can be applied in one batch once every item has its UI row
				const bool bApplyConditionalUIRowTags = ConditionalUIRowTags && !ConditionalUIRowTags->IsEmpty();
				TArray<RowHandle> UIRows;
				if (bApplyConditionalUIRowTags)
				{
					UIRows.Reserve(Items.Num());
				}

				for (const TableViewerItemPtr& Item : Items)
				{
					FMapKey MappingKey;
					if (GetTableViewerRowMapping.IsBound())
					{
						GetTableViewerRowMapping.Execute(TableViewerIdentifier, Item, MappingKey);
					}
					if (!MappingKey.IsSet())
					{
						CreateRowMappingKey(TableViewerIdentifier, Item, MappingKey);
					}
					// If the row already existed we will use that, but if not, we want to create a row for each entry so
					// changing the default expansion state doesn't affect rows that come into view but aren't new
					RowHandle UIRow = InvalidRowHandle;
					if (UIRow = DataStorage->LookupMappedRow(TableViewerUIRowMappingDomain, MappingKey); DataStorage->IsRowAvailable(UIRow))
					{
						DataStorage->RemoveColumns<FTedsTableViewerInactiveRowTag>(UIRow);
						UpdateTableViewerUIRowReference(*DataStorage, UIRow, Item);
						// A persisted UI row is still parented to the viewer that created it. Move it under this one so this viewer's
						// cleanup finds it.
						if (DataStorage->GetParentRow(WidgetHierarchyHandle, UIRow) != TableViewerRowHandle)
						{
							DataStorage->SetParentRow(WidgetHierarchyHandle, UIRow, TableViewerRowHandle);
						}
					}
					else
					{
						UIRow = DataStorage->AddRow(RowWidgetTableHandle);
						DataStorage->AddColumn(UIRow, FTypedElementRowReferenceColumn{ .Row = Item });
			
						DataStorage->SetParentRow(WidgetHierarchyHandle, UIRow, TableViewerRowHandle);
						DataStorage->MapRow(TableViewerUIRowMappingDomain, MappingKey, UIRow);
						if (bAddHierarchyTags)
						{
							DataStorage->AddColumns<FExpandedInUITag>(UIRow);
						}
					}

					if (bApplyConditionalUIRowTags)
					{
						UIRows.Add(UIRow);
					}
				}

				if (bApplyConditionalUIRowTags)
				{
					ConditionalUIRowTags->Apply(*DataStorage, UIRows);
				}
			}
		}
	}

	void UpdateTableViewerUIRowReference(ICoreProvider& DataStorage, RowHandle UIRow, RowHandle Item)
	{
		// UI rows can be reused for an item whose row handle changed (e.g. with a custom row mapping), so keep the reference on the current item
		if (FTypedElementRowReferenceColumn* RowReference = DataStorage.GetColumn<FTypedElementRowReferenceColumn>(UIRow))
		{
			RowReference->Row = Item;
		}
		else
		{
			DataStorage.AddColumn(UIRow, FTypedElementRowReferenceColumn{ .Row = Item });
		}
	}
}

namespace UE::Editor::DataStorage
{
	FTedsConditionalUIRowTags& FTedsConditionalUIRowTags::Add(TArray<const UScriptStruct*> Tags, FCondition Condition)
	{
		Tags.Remove(nullptr);
		if (!ensureMsgf(!Tags.IsEmpty() && Condition, TEXT("A conditional UI row tag entry needs at least one tag and a condition")))
		{
			return *this;
		}

		// Entries set and clear their tags independently, so two entries controlling the same tag would undo each other
		const UScriptStruct* const* ControlledTag = Tags.FindByPredicate([this](const UScriptStruct* Tag)
			{
				return HasTag(Tag);
			});
		if (ensureMsgf(!ControlledTag, TEXT("'%s' is already controlled by another conditional UI row tag entry"), *GetNameSafe(ControlledTag ? *ControlledTag : nullptr)))
		{
			Entries.Add(FEntry{ .Tags = MoveTemp(Tags), .Condition = MoveTemp(Condition) });
		}
		return *this;
	}

	bool FTedsConditionalUIRowTags::HasTag(const UScriptStruct* Tag) const
	{
		return Entries.ContainsByPredicate([Tag](const FEntry& Entry)
			{
				return Entry.Tags.Contains(Tag);
			});
	}

	void FTedsConditionalUIRowTags::Apply(ICoreProvider& Storage, TConstArrayView<RowHandle> UIRows) const
	{
		TArray<RowHandle> RowsToAdd;
		TArray<RowHandle> RowsToRemove;
		for (const FEntry& Entry : Entries)
		{
			RowsToAdd.Reset();
			RowsToRemove.Reset();

			for (const RowHandle UIRow : UIRows)
			{
				// The condition is about the row's item, which the UI row references
				const FTypedElementRowReferenceColumn* RowReference = Storage.IsRowAvailable(UIRow)
					? Storage.GetColumn<FTypedElementRowReferenceColumn>(UIRow)
					: nullptr;
				if (!RowReference)
				{
					continue;
				}

				if (Entry.Condition(Storage, RowReference->Row))
				{
					if (!Storage.HasColumns(UIRow, Entry.Tags))
					{
						RowsToAdd.Add(UIRow);
					}
				}
				else if (Entry.Tags.ContainsByPredicate([&Storage, UIRow](const UScriptStruct* Tag)
					{
						return Storage.HasColumns(UIRow, TConstArrayView<const UScriptStruct*>(&Tag, 1));
					}))
				{
					RowsToRemove.Add(UIRow);
				}
			}

			if (!RowsToAdd.IsEmpty())
			{
				Storage.BatchAddRemoveColumns(RowsToAdd, Entry.Tags, {});
			}
			if (!RowsToRemove.IsEmpty())
			{
				Storage.BatchAddRemoveColumns(RowsToRemove, {}, Entry.Tags);
			}
		}
	}

	void FTedsConditionalUIRowTags::Remove(ICoreProvider& Storage, TConstArrayView<RowHandle> UIRows) const
	{
		if (Entries.IsEmpty() || UIRows.IsEmpty())
		{
			return;
		}

		TArray<const UScriptStruct*> Tags;
		for (const FEntry& Entry : Entries)
		{
			for (const UScriptStruct* Tag : Entry.Tags)
			{
				Tags.AddUnique(Tag);
			}
		}

		Storage.BatchAddRemoveColumns(UIRows, {}, Tags);
	}
}

void UTedsTableViewerFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	struct FRemoveAllInactiveTableViewerRowWidgetRows
	{
		void operator()()
		{
			if (Storage)
			{
				Storage->RemoveAllRowsWith<FTableViewerRowTag, FTedsTableViewerInactiveRowTag>();
			}
		}
		ICoreProvider* Storage = nullptr;
	};

	const QueryHandle TableViewerRowWidgetCount = DataStorage.RegisterQuery(
		Count()
		.Where()
			.All<FTableViewerRowTag>()
		.Compile()
	);
	
	DataStorage.RegisterQuery(
		Select(
			TEXT("Check if the max TableViewer Rows has been reached and command to purge all inactive rows"),
			FObserver::OnAdd<FTableViewerTag>(),
			[](IQueryContext& Context, RowHandle Row)
			{
				const FQueryResult QueryResult = Context.RunSubquery(0);
				if (QueryResult.Count > TableViewerUtils::MaxTableViewerRowWidgetRows)
				{
					Context.PushCommand(FRemoveAllInactiveTableViewerRowWidgetRows
					{
						.Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName)
					});
				}
			})
		.DependsOn()
			.SubQuery(TableViewerRowWidgetCount)
		.Compile());
}

void UTedsTableViewerFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	const TableHandle BaseWidgetTable = DataStorage.FindTable(FName(TEXT("Editor_WidgetTable")));
	if (BaseWidgetTable != InvalidTableHandle)
	{
		DataStorage.RegisterTable<FTypedElementRowReferenceColumn>(TableViewerUtils::TableViewerWidgetTableName,
			FTableRegistrationOptions{ .SourceTable = BaseWidgetTable });
	}
	
	DataStorage.RegisterTable<FTableViewerRowTag, FTypedElementRowReferenceColumn, FHideRowFromUITag>(TableViewerUtils::TableViewerRowWidgetTableName);
}

void UTedsTableViewerFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;

	// Parented to General.Cell so rows pick up the general purpose decorators (e.g. hover tracking), since decorators apply to descendant purposes
	DataStorageUi.RegisterWidgetPurpose(
		IUiProvider::FPurposeInfo("TableViewer", "Row", NAME_None,
			IUiProvider::EPurposeType::UniqueByNameAndColumn,
			NSLOCTEXT("TedsTableViewerUtils", "TableViewerRowPurpose_Description",
				"Decorators for whole table viewer rows, matched against the columns on the row's UI row."),
			DataStorageUi.GetGeneralWidgetPurposeID()));
}

void UTedsTableViewerFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	const FHierarchyRegistrationParams Params
	{
		.Name = TableViewerUtils::GetWidgetHierarchyName()
	};

	DataStorage.RegisterHierarchy(Params);
}
