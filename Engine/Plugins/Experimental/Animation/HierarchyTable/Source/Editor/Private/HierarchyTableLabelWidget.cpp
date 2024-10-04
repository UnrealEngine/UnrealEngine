// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyTableLabelWidget.h"

#include "HierarchyTable/Columns/OverrideColumn.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "HierarchyTable.h"
#include "HierarchyTableEditorModule.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "HierarchyTableLabelWidget"

void UHierarchyTableLabelWidgetFactory::RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage,
	IEditorDataStorageUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FHierarchyTableLabelWidgetConstructor>(
		TEXT("General.RowLabel"),
		TColumn<FTypedElementLabelColumn>() && TColumn<FTypedElementOverrideColumn>());
}

FHierarchyTableLabelWidgetConstructor::FHierarchyTableLabelWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

FHierarchyTableLabelWidgetConstructor::FHierarchyTableLabelWidgetConstructor(const UScriptStruct* TypeInfo)
	: FSimpleWidgetConstructor(TypeInfo)
{
}

TSharedPtr<SWidget> FHierarchyTableLabelWidgetConstructor::CreateWidget(
	IEditorDataStorageProvider* DataStorage,
	IEditorDataStorageUiProvider* DataStorageUi,
	RowHandle TargetRow,
	RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage->IsRowAvailable(TargetRow))
	{
		FTypedElementOverrideColumn* OverrideColumn = DataStorage->GetColumn<FTypedElementOverrideColumn>(TargetRow);

		FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::GetModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
		const UHierarchyTable_TableTypeHandler* TableHandler = HierarchyTableModule.FindTableHandler(OverrideColumn->OwnerTable->TableMetadata.GetScriptStruct());
		check(TableHandler);

		return TableHandler->CreateLabelWidget(OverrideColumn->OwnerTable, OverrideColumn->OwnerEntryIndex);
	}
	else
	{
		return SNew(STextBlock)
			.Text(LOCTEXT("MissingRowReferenceColumn", "Unable to retrieve row reference."));
	}
}

#undef LOCTEXT_NAMESPACE
