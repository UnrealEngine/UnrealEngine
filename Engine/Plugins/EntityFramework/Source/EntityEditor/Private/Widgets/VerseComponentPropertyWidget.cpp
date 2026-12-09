// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseComponentPropertyWidget.h"

#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Queries/Conditions.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "PropertyHandle.h"
#include "Queries/VersePropertyNodeQueries.h"
#include "VerseEntityPropertyWidgetPrivate.h"
#include "VersePickerContextUtil.h"
#include "Widgets/SNullWidget.h"

class SVerseComponentPropertyWidget : public SVerseObjectCellBase
{
public:
	SLATE_BEGIN_ARGS(SVerseComponentPropertyWidget) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		// No asset drop target: a dropped asset can't be a component that exists in the scene
		ChildSlot
		[
			MakeComboButton()
		];
	}
};

// Picker for verse::component (or subclass) values: a "Reference" view over the objects contained by the current scope's root entity, filtered
// to the property's component type and shown under their entities, without the "Create" view.
class SVerseComponentValuePicker : public SVerseEntityValuePicker
{
public:
	SLATE_BEGIN_ARGS(SVerseComponentValuePicker) {}
		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, TargetRow)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, WidgetRow)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		ConstructEntityPicker(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);
	}

protected:
	// A component only exists on the entity it was added to, so it can be referenced but not created here
	virtual bool HasInstanceContext() const override
	{
		return false;
	}

	// Same rows as the entity picker, but shown under the entities that own them, so components of the same type on different entities can be
	// told apart. The entities are only there for context: they're dimmed and can't be picked.
	virtual TSharedRef<SWidget> MakeReferenceContextView() override
	{
		using namespace UE::Editor::DataStorage::Picker;

		// SVerseObjectReferenceContextView appends the access-specifier filter for the current scope on top of the stack.
		// No viewport eyedropper: clicking in the viewport picks an entity, not one of its components.
		return SNew(SVerseObjectReferenceContextView)
			.ScopeRow(GetConstructionScope())
			.ScopeQueryRow(GetScopeQueryRow())
			.QueryStack(MakeSceneObjectRowsNode())
			.HierarchyHandle(DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
			.SearchingEnabled(true)
			.ShowAncestors(true)
			// The listed rows are all under the scope root, so nothing above it (e.g. the level, or the level a prefab is edited in) is
			// shown. A prefab's root entity still shows; the level's root entity is hidden from UI.
			.AncestorsRoot(GetScopeRootRow())
			// The type column would only repeat the property's component type on every component and say "entity" on every parent
			.Columns({ FTypedElementLabelColumn::StaticStruct() })
			.PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
			.OnSelectionChanged(MakeReferenceSelectionHandler());
	}

	// The scene rows already leave out the entities owning the property. Also leave out the objects holding it, so a component can't reference
	// itself.
	virtual FReferenceFilter MakeReferenceFilter() const override
	{
		TArray<TWeakObjectPtr<const UObject>> WeakPropertyOuters;
		if (TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle())
		{
			TArray<UObject*> PropertyOuters;
			PropertyHandle->GetOuterObjects(PropertyOuters);
			WeakPropertyOuters.Append(PropertyOuters);
		}

		return [WeakPropertyOuters = MoveTemp(WeakPropertyOuters)](const UObject* Object)
			{
				return !WeakPropertyOuters.Contains(Object);
			};
	}
};

void UVerseComponentPropertyWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle CellPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID());
	const RowHandle ValuePickerPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());

	// Three columns, like the other tagged verse object registrations (see VerseObjectPropertyWidgetBase.h), so these win over the generic verse
	// class widgets and, for asset-backed component types such as mesh_component, over the Verse asset widgets.
	DataStorageUi.RegisterWidgetFactory<FVerseComponentPropertyWidgetConstructor>(CellPurpose,
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseClassColumn>() && TColumn<FVerseComponentPropertyTag>());
	DataStorageUi.RegisterWidgetFactory<FVerseComponentValuePickerConstructor>(ValuePickerPurpose,
		TColumn<FPropertyNameColumn>() && TColumn<FPropertyVerseClassColumn>() && TColumn<FVerseComponentPropertyTag>());
}

FVerseComponentPropertyWidgetConstructor::FVerseComponentPropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseComponentPropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (DataStorage)
	{
		SVerseObjectPropertyWidgetBase::CaptureConstructionScope(*DataStorage, WidgetRow, /*bKeepExisting=*/false);

		return SNew(SVerseComponentPropertyWidget)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}

FVerseComponentValuePickerConstructor::FVerseComponentValuePickerConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseComponentValuePickerConstructor::CreateWidget(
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

		return SNew(SVerseComponentValuePicker)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}
