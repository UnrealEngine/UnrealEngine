// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UserInterface/PropertyEditor/TedsOptionalPropertyWidget.h"

#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DetailLayoutBuilder.h"
#include "Factories/TedsPropertyNodeFactory.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "UObject/PropertyOptional.h"
#include "UObject/VerseClassProperty.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "TedsOptionalPropertyWidget"

void STedsOptionalPropertyWidget::Construct(const FArguments& InArgs)
{
	DataStorage = InArgs._DataStorage;
	WidgetRow = InArgs._WidgetRow;

	const EOptionalState State = GetOptionalState();

	TSharedPtr<SWidget> Content;
	if (State == EOptionalState::Set)
	{
		// The details panel shows a set optional's value row instead of the optional's row, but views that don't (e.g. a standalone
		// property value widget) end up here. Show the value's widget, which includes the "Clear Optional" button.
		TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		TSharedPtr<IPropertyHandle> ValueHandle = PropertyHandle.IsValid() ? PropertyHandle->GetChildHandle(0) : nullptr;
		Content = ValueHandle.IsValid() ? ValueHandle->CreatePropertyValueWidget() : SNullWidget::NullWidget;
	}
	else
	{
		const bool bRequiresPickToSet = RequiresPickToSet();
		if (bRequiresPickToSet)
		{
			// An unset optional has no value node to match a picker against, so describe the value type with a row of its own
			const UTedsPropertyEditorFactory* Factory = DataStorage ? DataStorage->FindFactory<UTedsPropertyEditorFactory>() : nullptr;
			if (const FOptionalProperty* OptionalProperty = Factory ? GetOptionalProperty() : nullptr)
			{
				ValueTypeRow = Factory->AddRowForProperty(*DataStorage, *OptionalProperty->GetValueProperty());
			}
		}

		TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				bRequiresPickToSet ? MakePickComboButton(State) : MakeSetButton(State)
			];

		if (State == EOptionalState::Mixed)
		{
			Box->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					PropertyCustomizationHelpers::MakeClearOptionalButton(
						FSimpleDelegate::CreateSP(this, &STedsOptionalPropertyWidget::OnClearClicked),
						LOCTEXT("ClearAllTooltip", "Set all to None"),
						TAttribute<bool>::CreateSP(this, &STedsOptionalPropertyWidget::IsEditable))
				];
		}

		Content = Box;
		SetToolTipText(LOCTEXT("OptionalTooltip", "This is an optional property. It can either be `set`, which means it contains a `value` property, "
											"or it can be unset which means it contains nothing."));
	}

	ChildSlot
	[
		// The TEDS widget path doesn't report a desired width to the property value widget, so reserve the same width SPropertyEditorOptional does
		SNew(SBox)
		.MinDesiredWidth(170.0f)
		.VAlign(VAlign_Center)
		[
			Content.ToSharedRef()
		]
	];
}

STedsOptionalPropertyWidget::~STedsOptionalPropertyWidget()
{
	using namespace UE::Editor::DataStorage;

	// Re-fetch the storage since it can be torn down before this widget
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Storage && Storage->IsRowAvailable(ValueTypeRow))
	{
		Storage->RemoveRow(ValueTypeRow);
	}
}

TSharedPtr<IPropertyHandle> STedsOptionalPropertyWidget::GetPropertyHandle() const
{
	using namespace UE::Editor::DataStorage;

	if (const FPropertyHandleWidgetColumn* Column = DataStorage ? DataStorage->GetColumn<FPropertyHandleWidgetColumn>(WidgetRow) : nullptr)
	{
		return Column->PropertyHandle.Pin();
	}
	return nullptr;
}

const FOptionalProperty* STedsOptionalPropertyWidget::GetOptionalProperty() const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	return PropertyHandle.IsValid() ? CastField<FOptionalProperty>(PropertyHandle->GetProperty()) : nullptr;
}

STedsOptionalPropertyWidget::EOptionalState STedsOptionalPropertyWidget::GetOptionalState() const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	const FOptionalProperty* OptionalProperty = GetOptionalProperty();
	if (!PropertyHandle.IsValid() || !OptionalProperty)
	{
		return EOptionalState::Unset;
	}

	bool bAnySet = false;
	bool bAnyUnset = false;
	PropertyHandle->EnumerateConstRawData([OptionalProperty, &bAnySet, &bAnyUnset](const void* RawData, const int32 /*DataIndex*/, const int32 /*NumDatas*/)
		{
			if (RawData)
			{
				(OptionalProperty->IsSet(RawData) ? bAnySet : bAnyUnset) = true;
			}
			return true;
		});

	if (bAnySet && bAnyUnset)
	{
		return EOptionalState::Mixed;
	}
	return bAnySet ? EOptionalState::Set : EOptionalState::Unset;
}

bool STedsOptionalPropertyWidget::RequiresPickToSet() const
{
	// A non-nullable object (e.g. any Verse object) uses null as the optional's unset state, so setting it to a default initialized
	// value leaves it unset. A value has to be picked instead.
	// A Verse class (subtype) defaults to None, which isn't a valid Verse subtype value, so it's picked too. A native class can be None, so it
	// keeps "Set to Value".
	const FOptionalProperty* OptionalProperty = GetOptionalProperty();
	const FProperty* ValueProperty = OptionalProperty ? OptionalProperty->GetValueProperty() : nullptr;
	return ValueProperty
		&& ((ValueProperty->IsA<FObjectPropertyBase>() && ValueProperty->HasIntrusiveUnsetOptionalState())
			|| ValueProperty->IsA<FVerseClassProperty>());
}

TSharedRef<SWidget> STedsOptionalPropertyWidget::MakeSetButton(EOptionalState State)
{
	return SNew(SButton)
		.OnClicked(this, &STedsOptionalPropertyWidget::OnSetToValueClicked)
		.IsEnabled(this, &STedsOptionalPropertyWidget::IsEditable)
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(State == EOptionalState::Mixed ? LOCTEXT("SetAllToValue", "Set all to Value") : LOCTEXT("SetToValue", "Set to Value"))
		];
}

TSharedRef<SWidget> STedsOptionalPropertyWidget::MakePickComboButton(EOptionalState State)
{
	return SAssignNew(PickComboButton, SComboButton)
		.IsEnabled(this, &STedsOptionalPropertyWidget::IsEditable)
		.OnGetMenuContent(this, &STedsOptionalPropertyWidget::OnGetPickerMenuContent)
		.OnMenuOpenChanged(this, &STedsOptionalPropertyWidget::OnPickerMenuOpenChanged)
		.ButtonContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(State == EOptionalState::Mixed ? LOCTEXT("MultipleStates", "Multiple States") : LOCTEXT("SetToValue", "Set to Value"))
		];
}

FReply STedsOptionalPropertyWidget::OnSetToValueClicked()
{
	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	TSharedPtr<IPropertyHandleOptional> OptionalHandle = PropertyHandle.IsValid() ? PropertyHandle->AsOptional() : nullptr;
	if (!OptionalHandle.IsValid())
	{
		return FReply::Handled();
	}

	FScopedTransaction Transaction(LOCTEXT("SetOptionalTransaction", "Set Optional"));

	if (GetOptionalState() == EOptionalState::Mixed)
	{
		// Clear first so every value ends up default initialized, matching SPropertyEditorOptional
		OptionalHandle->ClearOptionalValue();
	}
	OptionalHandle->SetOptionalValue(nullptr, nullptr);

	return FReply::Handled();
}

void STedsOptionalPropertyWidget::OnClearClicked()
{
	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	if (TSharedPtr<IPropertyHandleOptional> OptionalHandle = PropertyHandle.IsValid() ? PropertyHandle->AsOptional() : nullptr)
	{
		OptionalHandle->ClearOptionalValue();
	}
}

TSharedRef<SWidget> STedsOptionalPropertyWidget::OnGetPickerMenuContent()
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);

	if (DataStorage && StorageUi && PropertyHandle.IsValid())
	{
		const RowHandle PurposeRow = StorageUi->FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());

		if (DataStorage->IsRowAvailable(PurposeRow) && DataStorage->IsRowAvailable(ValueTypeRow))
		{
			const RelationTypeHandle ScopeRelation = DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName);
			const RowHandle ScopeRow = DataStorage->GetRelationObject(ScopeRelation, WidgetRow);

			auto WidgetRowConfigureCallback = [this, PropertyHandle, ScopeRelation, ScopeRow](const FTypedElementWidgetConstructor& Constructor,
				RowHandle PickerWidgetRow, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> MatchedColumns)
				{
					// The picker writes through the optional's handle, which sets the optional when a value is picked
					DataStorage->AddColumn(PickerWidgetRow, FPropertyHandleWidgetColumn{.PropertyHandle = PropertyHandle});

					// The menu is built outside of the details view's scope, so hand over the scope this widget was constructed in
					if (DataStorage->IsRowAvailable(ScopeRow))
					{
						DataStorage->CreateRelation(ScopeRelation, PickerWidgetRow, ScopeRow);
					}
				};

			if (TSharedPtr<SWidget> Picker = StorageUi->ConstructWidget(PurposeRow, IUiProvider::EMatchApproach::LongestMatch, ValueTypeRow,
				FMetaDataView(), WidgetRowConfigureCallback))
			{
				return Picker.ToSharedRef();
			}
		}
	}

	return SNew(SBox)
		.Padding(8.0f)
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text(LOCTEXT("NoValuePicker", "No picker is available for this type."))
		];
}

void STedsOptionalPropertyWidget::OnPickerMenuOpenChanged(bool bOpen)
{
	if (!bOpen && PickComboButton.IsValid())
	{
		PickComboButton->SetMenuContent(SNullWidget::NullWidget);
	}
}

bool STedsOptionalPropertyWidget::IsEditable() const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	return PropertyHandle.IsValid() && PropertyHandle->IsEditable();
}

FTedsOptionalPropertyWidgetConstructor::FTedsOptionalPropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FTedsOptionalPropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage && DataStorage->IsRowAvailable(WidgetRow))
	{
		// Capture the construction-time scope so the value picker, which is only built once the menu opens, resolves the same scope
		const RowHandle ScopeRow = Scope::GetCurrentScope();
		if (DataStorage->IsRowAvailable(ScopeRow))
		{
			DataStorage->CreateRelation(DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow, ScopeRow);
		}

		return SNew(STedsOptionalPropertyWidget)
			.DataStorage(DataStorage)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}

#undef LOCTEXT_NAMESPACE
