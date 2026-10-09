// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseClassPropertyWidget.h"

#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Queries/Conditions.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Queries/VersePropertyNodeQueries.h"
#include "TedsQueryStackInterfaces.h"
#include "VerseObjectPropertyWidgetBase.h"
#include "VersePickerContextUtil.h"
#include "Widgets/SNullWidget.h"

class SVerseClassPropertyWidget : public SVerseObjectCellBase
{
public:
	SLATE_BEGIN_ARGS(SVerseClassPropertyWidget) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		ChildSlot
		[
			MakeComboButton()
		];
	}
};

// Picker for generic verse class values: the "Reference" view lists module-level verse constants, since
// those are the existing instances of such a class that can be referenced.
class SVerseClassValuePicker : public SVerseObjectPickerBase
{
public:
	SLATE_BEGIN_ARGS(SVerseClassValuePicker) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		ChildSlot
		[
			BuildPicker()
		];
	}

protected:
	virtual TSharedRef<SWidget> MakeReferenceContextView() override
	{
		using namespace UE::Editor::DataStorage::Picker;

		return SNew(SVerseObjectReferenceContextView)
			.ScopeRow(GetConstructionScope())
			.ScopeQueryRow(GetScopeQueryRow())
			.QueryStack(MakeModuleInstanceRowsNode())
			.HierarchyHandle(DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
			.SearchingEnabled(true)
			.OnSelectionChanged(FOnSelectionChanged::CreateSP(this, &SVerseClassValuePicker::OnReferenceSelected));
	}
};

void UVerseClassPropertyWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle CellPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID());
	const RowHandle ValuePickerPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());

	DataStorageUi.RegisterWidgetFactory<FVerseClassPropertyWidgetConstructor>(CellPurpose, TColumn<FPropertyVerseClassColumn>());
	DataStorageUi.RegisterWidgetFactory<FVerseClassValuePickerConstructor>(ValuePickerPurpose, TColumn<FPropertyVerseClassColumn>());

	// The component base itself would otherwise get the Verse asset widgets, since some of its subtypes are backed by assets
	DataStorageUi.RegisterWidgetFactory<FVerseClassPropertyWidgetConstructor>(CellPurpose,
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseClassColumn>() && TColumn<FVerseComponentBasePropertyTag>());
	DataStorageUi.RegisterWidgetFactory<FVerseClassValuePickerConstructor>(ValuePickerPurpose,
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseClassColumn>() && TColumn<FVerseComponentBasePropertyTag>());
}

FVerseClassPropertyWidgetConstructor::FVerseClassPropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseClassPropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage)
	{
		SVerseObjectPropertyWidgetBase::CaptureConstructionScope(*DataStorage, WidgetRow, /*bKeepExisting=*/false);

		return SNew(SVerseClassPropertyWidget)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}

FVerseClassValuePickerConstructor::FVerseClassValuePickerConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseClassValuePickerConstructor::CreateWidget(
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

		return SNew(SVerseClassValuePicker)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}
