// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OutlinerEntityLabelWidget.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "EntityNameHelpers.h"
#include "MetaDataOutliner/EntityMetaDataOutlinerIntegration.h"
#include "Sorting/NaturalSortKey.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutlinerEntityLabelWidget)

#define LOCTEXT_NAMESPACE "OutlinerEntityLabelWidget"

namespace UE::Editor::DataStorage
{
	// Whether the rows of the table stand for entities, loaded or not
	static bool IsEntityTable(const ICoreProvider& Storage, TableHandle Table)
	{
		return Storage.TableHasColumns<FEntityTag>(Table) || UE::EntityEditor::MetaDataOutliner::IsMetaDataTable(Storage, Table);
	}

	// If the Row is an Entity, strip the Guid from the label before returning
	// If the Row is not an Entity, return the Label without modifying it
	static FString GetGuidStrippedLabel(const ICoreProvider& Storage, const RowHandle& Row, const FTypedElementLabelColumn* LabelColumn)
	{
		if (LabelColumn)
		{
			if (IsEntityTable(Storage, Storage.FindTable(Row)))
			{
				FName LabelFName = FName(*LabelColumn->Label);
				UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
				if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(LabelFName, &Result))
				{
					return Result.PlainName.Left(Result.SuffixIndex);
				}
			}
			return LabelColumn->Label;
		}
		return FString();
	}

	FText FOutlinerEntityLabelWidgetSorter::GetShortName() const
	{
		return LOCTEXT("OutlinerEntityLabelWidgetSorter", "Teds Scene Outliner Label Sorter");
	}

	FName FOutlinerEntityLabelWidgetSorter::GetIdentifier() const
	{
		return "EntityEditor.SceneOutlinerLabel";
	}

	void FOutlinerEntityLabelWidgetSorter::OnCacheScratch(const ICoreProvider& Storage, RowHandle Row,
		const FTypedElementLabelColumn* Column, FOutlinerLabelSortScratch& OutScratch) const
	{
		if (Column != nullptr)
		{
			OutScratch.SortKey = BuildNaturalSortKey(GetGuidStrippedLabel(Storage, Row, Column));
			OutScratch.Priority = GetTypeInfoPriorityForRow(Storage, Row);
		}
	}

	int32 FOutlinerEntityLabelWidgetSorter::GetTypeInfoPriorityForRow(const ICoreProvider& Storage, RowHandle Row) const
	{
		// The base buckets are world (0), level (1), folder (2) and everything else (3).
		// Entity Components stay in the last base bucket and entities get the one after it so they sort after their sibling components.
		const TableHandle Table = Storage.FindTable(Row);
		if (Storage.TableHasColumns<FEntityComponentTag>(Table))
		{
			return 3;
		}

		if (IsEntityTable(Storage, Table))
		{
			return 4;
		}

		return FOutlinerLabelWidgetSorter::GetTypeInfoPriorityForRow(Storage, Row);
	}
}

FOutlinerEntityLabelHeaderConstructor::FOutlinerEntityLabelHeaderConstructor()
	: Super(StaticStruct())
{
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FOutlinerEntityLabelHeaderConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	return TArray<TSharedPtr<const FColumnSorterInterface>>(
		{
			MakeShared<FOutlinerEntityLabelWidgetSorter>()
		});
}

#undef LOCTEXT_NAMESPACE
