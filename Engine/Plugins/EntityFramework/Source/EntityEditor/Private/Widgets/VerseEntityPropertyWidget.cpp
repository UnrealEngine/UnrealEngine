// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseEntityPropertyWidget.h"

#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Queries/Conditions.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "EditorModeManager.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Queries/VersePropertyNodeQueries.h"
#include "TedsQueryStackInterfaces.h"
#include "VerseEntityPropertyWidgetPrivate.h"
#include "VersePickerContextUtil.h"
#include "Widgets/SNullWidget.h"

//
// SVerseEntityPropertyWidget
//

void SVerseEntityPropertyWidget::Construct(const FArguments& InArgs)
{
	ConstructEntityCell(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);
}

void SVerseEntityPropertyWidget::ConstructEntityCell(UE::Editor::DataStorage::ICoreProvider* InDataStorage,
	UE::Editor::DataStorage::RowHandle InTargetRow, UE::Editor::DataStorage::RowHandle InWidgetRow)
{
	CommonConstruct(InDataStorage, InTargetRow, InWidgetRow);

	ChildSlot
	[
		MakeAssetDropTarget(MakeComboButton())
	];
}

//
// SVerseEntityValuePicker
//

void SVerseEntityValuePicker::Construct(const FArguments& InArgs)
{
	ConstructEntityPicker(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);
}

void SVerseEntityValuePicker::ConstructEntityPicker(UE::Editor::DataStorage::ICoreProvider* InDataStorage,
	UE::Editor::DataStorage::RowHandle InTargetRow, UE::Editor::DataStorage::RowHandle InWidgetRow)
{
	CommonConstruct(InDataStorage, InTargetRow, InWidgetRow);

	ChildSlot
	[
		BuildPicker()
	];
}

TSharedRef<SWidget> SVerseEntityValuePicker::MakeReferenceContextView()
{
	using namespace UE::Editor::DataStorage::Picker;

	// SVerseObjectReferenceContextView appends the access-specifier filter for the current scope on top of the stack.
	return SNew(SVerseObjectReferenceContextView)
		.ScopeRow(GetConstructionScope())
		.ScopeQueryRow(GetScopeQueryRow())
		.QueryStack(MakeSceneObjectRowsNode())
		.HierarchyHandle(DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
		.SearchingEnabled(true)
		.ShowViewportPicker(true)
		.PickerModeTools(GetPickerModeTools())
		.OnSelectionChanged(MakeReferenceSelectionHandler());
}

TWeakPtr<FEditorModeTools> SVerseEntityValuePicker::GetPickerModeTools() const
{
	if (const FEditorModeToolsScope* ModeToolsScope = DataStorage->GetScopeData<FEditorModeToolsScope>(GetConstructionScope()))
	{
		return ModeToolsScope->ModeTools;
	}
	return nullptr;
}

void UVerseEntityPropertyWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle CellPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID());
	const RowHandle ValuePickerPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());

	DataStorageUi.RegisterWidgetFactory<FVerseEntityPropertyWidgetConstructor>(CellPurpose,
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseClassColumn>() && TColumn<FVerseEntityPropertyTag>());
	DataStorageUi.RegisterWidgetFactory<FVerseEntityValuePickerConstructor>(ValuePickerPurpose,
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseClassColumn>() && TColumn<FVerseEntityPropertyTag>());
}

FVerseEntityPropertyWidgetConstructor::FVerseEntityPropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseEntityPropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage)
	{
		SVerseObjectPropertyWidgetBase::CaptureConstructionScope(*DataStorage, WidgetRow, /*bKeepExisting=*/false);

		return SNew(SVerseEntityPropertyWidget)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}

FVerseEntityValuePickerConstructor::FVerseEntityValuePickerConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseEntityValuePickerConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage)
	{
		// The widget hosting the picker hands over its construction scope, since pickers are usually built after the scope has been popped.
		SVerseObjectPropertyWidgetBase::CaptureConstructionScope(*DataStorage, WidgetRow, /*bKeepExisting=*/true);

		return SNew(SVerseEntityValuePicker)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}
