// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsBoolPropertyWidget.h"

#include "Columns/SlateDelegateColumns.h"
#include "Columns/TedsPropertyNodeColumns.h"
#include "Input/Events.h"
#include "PropertyHandle.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SNullWidget.h"

void STedsBoolPropertyWidget::Construct(const FArguments& InArgs)
{
	DataStorage = InArgs._DataStorage;
	WidgetRow = InArgs._WidgetRow;

	ChildSlot
	[
		SAssignNew(CheckBox, SCheckBox)
		.IsChecked(this, &STedsBoolPropertyWidget::GetCheckState)
		.OnCheckStateChanged(this, &STedsBoolPropertyWidget::HandleCheckStateChanged)
		.IsEnabled(this, &STedsBoolPropertyWidget::IsPropertyEditable)
		.Padding(0.0f)
	];

	if (DataStorage && DataStorage->IsRowAvailable(WidgetRow))
	{
		DataStorage->AddColumn(WidgetRow, FWidgetEnterEditModeColumn{
			.OnEnterEditMode = MakeShared<FSimpleDelegate>(
				FSimpleDelegate::CreateSP(this, &STedsBoolPropertyWidget::ToggleValue))
			});
	}
}

bool STedsBoolPropertyWidget::SupportsKeyboardFocus() const
{
	return CheckBox->SupportsKeyboardFocus();
}

bool STedsBoolPropertyWidget::HasKeyboardFocus() const
{
	return CheckBox->HasKeyboardFocus();
}

FReply STedsBoolPropertyWidget::OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent)
{
	return FReply::Handled().SetUserFocus(CheckBox.ToSharedRef(), InFocusEvent.GetCause());
}

TSharedPtr<IPropertyHandle> STedsBoolPropertyWidget::GetPropertyHandle() const
{
	using namespace UE::Editor::DataStorage;
	if (const FPropertyHandleWidgetColumn* Column = DataStorage->GetColumn<FPropertyHandleWidgetColumn>(WidgetRow))
	{
		return Column->PropertyHandle.Pin();
	}
	return nullptr;
}

ECheckBoxState STedsBoolPropertyWidget::GetCheckState() const
{
	if (TSharedPtr<IPropertyHandle> Handle = GetPropertyHandle())
	{
		bool bValue = false;
		switch (Handle->GetValue(bValue))
		{
		case FPropertyAccess::Success:
			return bValue ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		case FPropertyAccess::MultipleValues:
			return ECheckBoxState::Undetermined;
		default:
			break;
		}
	}
	return ECheckBoxState::Undetermined;
}

void STedsBoolPropertyWidget::ToggleValue() const
{
	if (IsPropertyEditable())
	{
		CheckBox->ToggleCheckedState();
	}
}

void STedsBoolPropertyWidget::HandleCheckStateChanged(ECheckBoxState NewState) const
{
	if (NewState == ECheckBoxState::Undetermined)
	{
		return;
	}
	if (TSharedPtr<IPropertyHandle> Handle = GetPropertyHandle())
	{
		Handle->SetValue(NewState == ECheckBoxState::Checked);
	}
}

bool STedsBoolPropertyWidget::IsPropertyEditable() const
{
	TSharedPtr<IPropertyHandle> Handle = GetPropertyHandle();
	return Handle.IsValid() && Handle->IsEditable();
}

FTedsBoolPropertyWidgetConstructor::FTedsBoolPropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FTedsBoolPropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (!DataStorage)
	{
		return SNullWidget::NullWidget;
	}

	return SNew(STedsBoolPropertyWidget)
		.DataStorage(DataStorage)
		.WidgetRow(WidgetRow);
}
