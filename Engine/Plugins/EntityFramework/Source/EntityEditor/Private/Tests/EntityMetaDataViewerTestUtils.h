// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "MetaDataViewer/EntityMetaDataGridModel.h"
#include "MetaDataViewer/SEntityMetaDataGrid.h"
#include "Templates/Function.h"

/**
 * Lookups of the rows of a metadata viewer grid model (UE::EntityMetaData::Editor::Viewer::FGridModel::GetRootRows) for the viewer tests.
 */
namespace UE::EntityMetaData::Editor::Viewer
{

/** The tests' access to the widgets SEntityMetaDataGrid builds (it declares this struct friend). */
struct FEntityMetaDataGridTestAccess
{
	/** Whether the grid's tree shows InRow's children. */
	static bool IsRowExpanded(const SEntityMetaDataGrid& InGrid, const TSharedPtr<FGridRow>& InRow)
	{
		return InGrid.TreeView->IsItemExpanded(InRow);
	}

	/** The column ids as the grid's header row has them: Property, then the model's columns. */
	static TArray<FName> GetColumnIds(const SEntityMetaDataGrid& InGrid)
	{
		TArray<FName> Ids;
		for (const SHeaderRow::FColumn& Column : InGrid.HeaderRow->GetColumns())
		{
			Ids.Add(Column.ColumnId);
		}
		return Ids;
	}

	/** The rows the grid's tree shows at its root. */
	static int32 NumRootRows(const SEntityMetaDataGrid& InGrid)
	{
		return InGrid.RootRows.Num();
	}
};

} // namespace UE::EntityMetaData::Editor::Viewer

namespace UE::EntityMetaData::Tests::Viewer
{

/** The first row of InRows or their descendants, depth first, that InPredicate accepts, or null. */
inline const Editor::Viewer::FGridRow* FindGridRow(const TArray<TSharedPtr<Editor::Viewer::FGridRow>>& InRows, TFunctionRef<bool(const Editor::Viewer::FGridRow&)> InPredicate)
{
	for (const TSharedPtr<Editor::Viewer::FGridRow>& Row : InRows)
	{
		if (InPredicate(*Row))
		{
			return Row.Get();
		}
		if (const Editor::Viewer::FGridRow* Found = FindGridRow(Row->Children, InPredicate))
		{
			return Found;
		}
	}
	return nullptr;
}

/** The component row of InComponent, or null. */
inline const Editor::Viewer::FGridRow* FindComponentRow(const Editor::Viewer::FGridModel& InModel, FName InComponent)
{
	for (const TSharedPtr<Editor::Viewer::FGridRow>& Row : InModel.GetRootRows())
	{
		if (Row->Kind == Editor::Viewer::EGridRowKind::Component && Row->Component == InComponent)
		{
			return Row.Get();
		}
	}
	return nullptr;
}

/** The property row of InComponent's value at InDisplayPath (each part decoded, FGridRow::DisplayPath), or null. */
inline const Editor::Viewer::FGridRow* FindPropertyRow(const Editor::Viewer::FGridModel& InModel, FName InComponent, const FString& InDisplayPath)
{
	return FindGridRow(InModel.GetRootRows(), [InComponent, &InDisplayPath](const Editor::Viewer::FGridRow& Row)
	{
		return Row.Kind == Editor::Viewer::EGridRowKind::Property && Row.Component == InComponent && Row.DisplayPath == InDisplayPath;
	});
}

/** The row of the field at InFieldPath ("LocalTransform.Translation") of InComponent's metadata struct InStructName, or null. */
inline const Editor::Viewer::FGridRow* FindMetaDataFieldRow(const Editor::Viewer::FGridModel& InModel, FName InComponent, const FString& InStructName, const FString& InFieldPath)
{
	const Editor::Viewer::FGridRow* Struct = FindGridRow(InModel.GetRootRows(), [InComponent, &InStructName](const Editor::Viewer::FGridRow& Row)
	{
		return Row.Kind == Editor::Viewer::EGridRowKind::MetaDataStruct && Row.Component == InComponent && Row.StructName == InStructName;
	});
	return Struct != nullptr ? FindGridRow(Struct->Children, [&InFieldPath](const Editor::Viewer::FGridRow& Row)
	{
		return Row.Kind == Editor::Viewer::EGridRowKind::MetaDataField && Row.FieldPath == InFieldPath;
	}) : nullptr;
}

/** The first row, at any depth, whose label starts with InLabelPrefix, or null. */
inline const Editor::Viewer::FGridRow* FindRowByLabel(const Editor::Viewer::FGridModel& InModel, const FString& InLabelPrefix)
{
	return FindGridRow(InModel.GetRootRows(), [&InLabelPrefix](const Editor::Viewer::FGridRow& Row)
	{
		return Row.Label.ToString().StartsWith(InLabelPrefix);
	});
}

} // namespace UE::EntityMetaData::Tests::Viewer

#endif // WITH_DEV_AUTOMATION_TESTS
