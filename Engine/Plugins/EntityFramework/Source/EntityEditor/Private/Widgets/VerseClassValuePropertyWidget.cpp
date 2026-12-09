// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseClassValuePropertyWidget.h"

#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Queries/Conditions.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Framework/Application/SlateApplication.h"
#include "PropertyEditorUtils.h"
#include "PropertyHandle.h"
#include "UObject/PropertyOptional.h"
#include "VerseObjectPropertyWidgetBase.h"
#include "VersePickerContextUtil.h"
#include "Widgets/SNullWidget.h"

class SVerseClassValuePropertyWidget : public SVerseObjectCellBase
{
public:
	SLATE_BEGIN_ARGS(SVerseClassValuePropertyWidget) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		// No asset drop target: the value is a class, not an asset
		ChildSlot
		[
			MakeComboButton()
		];
	}
};

// Picker for Verse subtype values: a single list of the classes the property accepts, minus the ones the Verse access specifiers hide from
// the editing scope. Naming a class is all a subtype does with it, so access is checked for Read rather than Construct.
class SVerseClassValuePickerWidget : public SVerseObjectPickerBase
{
public:
	SLATE_BEGIN_ARGS(SVerseClassValuePickerWidget) {}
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
	virtual UClass* GetPickableClass() const override
	{
		using namespace UE::Editor::DataStorage;

		const FPropertyVerseClassValueColumn* Column = DataStorage->GetColumn<FPropertyVerseClassValueColumn>(TargetRow);
		return Column ? const_cast<UClass*>(Column->BaseClass.Get()) : nullptr;
	}

	virtual bool HasInstanceContext() const override
	{
		return false;
	}

	virtual TSharedRef<SWidget> MakeReferenceContextView() override
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Picker;

		TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		const FProperty* ClassProperty = GetClassProperty(PropertyHandle.Get());
		UClass* BaseClass = GetPickableClass();
		if (!ClassProperty || !BaseClass)
		{
			return SNullWidget::NullWidget;
		}

		// The type list only lists classes derived from its base type, which an interface's implementers aren't, so a subtype of an interface
		// lists every class and leaves it to the class filter to keep the interface (if abstract classes are allowed) and its implementers
		UClass* ListedBaseClass = BaseClass->HasAnyClassFlags(CLASS_Interface) ? UObject::StaticClass() : BaseClass;

		TFunction<bool(const UClass&)> ClassFilter = PropertyEditorUtils::MakeClassPropertyFilter(*ClassProperty);

		return SNew(SVerseTypeListContextView)
			.ScopeRow(GetConstructionScope())
			.ScopeQueryRow(GetScopeQueryRow())
			.AccessVerb(EVerseAccessVerb::Read)
			.ClassFilter(ClassFilter)
			.BaseType(ListedBaseClass)
			.SearchingEnabled(true)
			.OnSelectionChanged(FOnSelectionChanged::CreateLambda(
				[Storage = DataStorage, WeakPropertyHandle = TWeakPtr<IPropertyHandle>(PropertyHandle), ClassFilter,
					WeakPicker = TWeakPtr<SWidget>(AsShared())](RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
				{
					const FTypedElementClassTypeInfoColumn* TypeInfoColumn = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(Row);
					const UClass* Class = TypeInfoColumn ? TypeInfoColumn->TypeInfo.Get() : nullptr;
					TSharedPtr<IPropertyHandle> PinnedPropertyHandle = WeakPropertyHandle.Pin();
					if (!Class || !ClassFilter(*Class) || !PinnedPropertyHandle.IsValid())
					{
						return;
					}

					SetPropertyObjectValue(*PinnedPropertyHandle, Class);

					// This picker doesn't own the menu it's shown in, so dismiss whichever menu contains it, if it's still open
					if (TSharedPtr<SWidget> PinnedPicker = WeakPicker.Pin())
					{
						FSlateApplication::Get().DismissMenuByWidget(PinnedPicker.ToSharedRef());
					}
				}));
	}

private:
	// The subtype property the handle edits, or the one its optional holds when setting an optional of a subtype.
	static const FProperty* GetClassProperty(const IPropertyHandle* PropertyHandle)
	{
		const FProperty* Property = PropertyHandle ? PropertyHandle->GetProperty() : nullptr;
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			return OptionalProperty->GetValueProperty();
		}
		return Property;
	}
};

void UVerseClassValuePropertyWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle CellPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID());
	const RowHandle ValuePickerPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());

	DataStorageUi.RegisterWidgetFactory<FVerseClassValuePropertyWidgetConstructor>(CellPurpose, TColumn<FPropertyVerseClassValueColumn>());
	DataStorageUi.RegisterWidgetFactory<FVerseClassValuePickerWidgetConstructor>(ValuePickerPurpose, TColumn<FPropertyVerseClassValueColumn>());
}

FVerseClassValuePropertyWidgetConstructor::FVerseClassValuePropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseClassValuePropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage)
	{
		SVerseObjectPropertyWidgetBase::CaptureConstructionScope(*DataStorage, WidgetRow, /*bKeepExisting=*/false);

		return SNew(SVerseClassValuePropertyWidget)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}

FVerseClassValuePickerWidgetConstructor::FVerseClassValuePickerWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseClassValuePickerWidgetConstructor::CreateWidget(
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

		return SNew(SVerseClassValuePickerWidget)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}
