// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseObjectPropertyWidgetBase.h"

#include "AssetRegistry/AssetData.h"
#include "Columns/TedsPropertyNodeColumns.h"
#include "Component.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DetailLayoutBuilder.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Entity.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Framework/Application/SlateApplication.h"
#include "PropertyEditorUtils.h"
#include "PropertyHandle.h"
#include "SAssetDropTarget.h"
#include "SceneGraphEditorUtil.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsVersePathRegistry.h"
#include "VersePickerContextUtil.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SEverythingPicker.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseObjectPropertyWidget"

//
// SVerseObjectPropertyWidgetBase
//

bool SVerseObjectPropertyWidgetBase::IsVerseTypeCompatible(const UClass* Type, const UClass* Base)
{
	if (!Type || !Base)
	{
		return false;
	}
	return Base->HasAnyClassFlags(CLASS_Interface) ? Type->ImplementsInterface(Base) : Type->IsChildOf(Base);
}

bool SVerseObjectPropertyWidgetBase::IsObjectCompatible(const UObject* Object, const UClass* PickableClass, const FReferenceFilter& ReferenceFilter)
{
	return Object != nullptr && IsVerseTypeCompatible(Object->GetClass(), PickableClass) && (!ReferenceFilter || ReferenceFilter(Object));
}

void SVerseObjectPropertyWidgetBase::SetPropertyObjectValue(IPropertyHandle& PropertyHandle, const UObject* Object)
{
	// Set using formatted string to avoid the EditInlineNew check in FPropertyHandleObject::SetValue
	PropertyHandle.SetValueFromFormattedString(PropertyEditorUtils::FormatObjectValue(PropertyHandle, Object));
}

void SVerseObjectPropertyWidgetBase::SetPropertyObjectValues(IPropertyHandle& PropertyHandle, TConstArrayView<const UObject*> Objects)
{
	if (!Objects.IsEmpty())
	{
		TArray<FString> PerObjectValues;
		PerObjectValues.Reserve(Objects.Num());
		for (const UObject* Object : Objects)
		{
			PerObjectValues.Add(PropertyEditorUtils::FormatObjectValue(PropertyHandle, Object));
		}
		PropertyHandle.SetPerObjectValues(PerObjectValues);
	}
}

UObject* SVerseObjectPropertyWidgetBase::NewSubobject(UObject* Outer, const UClass* Type)
{
	const FName NewObjectName = MakeUniversallyUniqueObjectName(Outer, Type->GetFName());

	EObjectFlags Flags = RF_Transactional | Outer->GetMaskedFlags(RF_PropagateToSubObjects);
	if (Outer->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		Flags |= RF_ArchetypeObject;
	}

	return NewObject<UObject>(Outer, Type, NewObjectName, Flags);
}

void SVerseObjectPropertyWidgetBase::CaptureConstructionScope(UE::Editor::DataStorage::ICoreProvider& InDataStorage,
	UE::Editor::DataStorage::RowHandle InWidgetRow, bool bKeepExisting)
{
	using namespace UE::Editor::DataStorage;

	if (!InDataStorage.IsRowAvailable(InWidgetRow))
	{
		return;
	}

	const RelationTypeHandle ScopeRelation = InDataStorage.FindRelationType(IUiProvider::WidgetScopeRelationName);
	if (bKeepExisting && InDataStorage.IsRowAvailable(InDataStorage.GetRelationObject(ScopeRelation, InWidgetRow)))
	{
		return;
	}

	const RowHandle ScopeRow = Scope::GetCurrentScope();
	if (InDataStorage.IsRowAvailable(ScopeRow))
	{
		InDataStorage.CreateRelation(ScopeRelation, InWidgetRow, ScopeRow);
	}
}

UE::Editor::DataStorage::RowHandle SVerseObjectPropertyWidgetBase::FindOwningObjectRow(const UObject* Object)
{
	using namespace UE::Editor::DataStorage;

	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Object == nullptr || Compatibility == nullptr || Storage == nullptr)
	{
		return InvalidRowHandle;
	}

	const UObject* OwningObject = Object;

	// Entity-specific case, if we have an entity in the outer chain use that directly.
	// Otherwise report the owner as the OwningObject
	{
		// If we are an entity component or have an entity component in our outer chain, grab the entity that owns the component
		const verse::component* OwningComponent = Cast<verse::component>(OwningObject);
		if (!OwningComponent)
		{
			OwningComponent = OwningObject->GetTypedOuter<verse::component>();
		}

		if (OwningComponent)
		{
			OwningObject = OwningComponent->GetEntity();
		}

		// Otherwise try to grab the owning entity from the outer chain
		else
		{
			if (verse::entity* OwningEntity = OwningObject->GetTypedOuter<verse::entity>())
			{
				OwningObject = OwningEntity;
			}
		}
	}

	const RowHandle OwningObjectRow = Compatibility->FindRowWithCompatibleObject(OwningObject);
	return Storage->IsRowAvailable(OwningObjectRow) ? OwningObjectRow : InvalidRowHandle;
}

void SVerseObjectPropertyWidgetBase::CommonConstruct(UE::Editor::DataStorage::ICoreProvider* InDataStorage,
	UE::Editor::DataStorage::RowHandle InTargetRow, UE::Editor::DataStorage::RowHandle InWidgetRow)
{
	DataStorage = InDataStorage;
	TargetRow = InTargetRow;
	WidgetRow = InWidgetRow;
}

TSharedPtr<IPropertyHandle> SVerseObjectPropertyWidgetBase::GetPropertyHandle() const
{
	using namespace UE::Editor::DataStorage;

	if (const FPropertyHandleWidgetColumn* Column = DataStorage->GetColumn<FPropertyHandleWidgetColumn>(WidgetRow))
	{
		return Column->PropertyHandle.Pin();
	}
	return nullptr;
}

UVerseClass* SVerseObjectPropertyWidgetBase::GetVerseClass() const
{
	using namespace UE::Editor::DataStorage;

	if (const FPropertyVerseClassColumn* Column = DataStorage->GetColumn<FPropertyVerseClassColumn>(TargetRow))
	{
		return Column->VerseClass.Get();
	}
	return nullptr;
}

UClass* SVerseObjectPropertyWidgetBase::GetPickableClass() const
{
	return GetVerseClass();
}

UE::Editor::DataStorage::RowHandle SVerseObjectPropertyWidgetBase::GetConstructionScope() const
{
	using namespace UE::Editor::DataStorage;

	return DataStorage->GetRelationObject(DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow);
}

SVerseObjectPropertyWidgetBase::FReferenceFilter SVerseObjectPropertyWidgetBase::MakeReferenceFilter() const
{
	return FReferenceFilter();
}

bool SVerseObjectPropertyWidgetBase::IsObjectCompatible(const UObject* Object) const
{
	return IsObjectCompatible(Object, GetPickableClass(), MakeReferenceFilter());
}

SVerseObjectPropertyWidgetBase::FObjectWriter SVerseObjectPropertyWidgetBase::MakeObjectWriter() const
{
	return [WeakPropertyHandle = TWeakPtr<IPropertyHandle>(GetPropertyHandle())](UObject* Object)
		{
			TSharedPtr<IPropertyHandle> PropertyHandle = WeakPropertyHandle.Pin();
			if (Object && PropertyHandle.IsValid())
			{
				SetPropertyObjectValue(*PropertyHandle, Object);
			}
		};
}

void SVerseObjectPropertyWidgetBase::WriteObjectValue(UObject* Object) const
{
	MakeObjectWriter()(Object);
}

void SVerseObjectPropertyWidgetBase::WriteObjectValuePerObject(TConstArrayView<const UObject*> Objects) const
{
	if (TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle())
	{
		SetPropertyObjectValues(*PropertyHandle, Objects);
	}
}

//
// SVerseObjectCellBase
//

TSharedRef<SWidget> SVerseObjectCellBase::MakeComboButton()
{
	return SAssignNew(ComboButton, SComboButton)
		.OnGetMenuContent(this, &SVerseObjectCellBase::OnGetMenuContent)
		.OnMenuOpenChanged(this, &SVerseObjectCellBase::OnMenuOpenChanged)
		.ButtonContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(this, &SVerseObjectCellBase::GetPropertyValueName)
				.ToolTipText(this, &SVerseObjectCellBase::GetPropertyValueName_Tooltip)
			]
		];
}

TSharedRef<SWidget> SVerseObjectCellBase::MakeAssetDropTarget(const TSharedRef<SWidget>& Content)
{
	return SNew(SAssetDropTarget)
		.OnAreAssetsAcceptableForDropWithReason(this, &SVerseObjectCellBase::OnAssetDraggedOver)
		.OnAssetsDropped(this, &SVerseObjectCellBase::OnAssetDropped)
		[
			Content
		];
}

const UObject* SVerseObjectCellBase::GetDisplayedObject(const UObject* Value) const
{
	return Value;
}

TSharedRef<SWidget> SVerseObjectCellBase::OnGetMenuContent()
{
	using namespace UE::Editor::DataStorage;

	IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	if (!StorageUi || !PropertyHandle.IsValid())
	{
		return SNullWidget::NullWidget;
	}

	// Create whichever picker widget best matches our property row for the "PropertyEditor.ValuePicker" purpose. The same tags that picked
	// this cell pick the value picker of the same kind.
	const RowHandle PurposeRow = StorageUi->FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());
	const RelationTypeHandle ScopeRelation = DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName);
	const RowHandle ScopeRow = GetConstructionScope();

	auto WidgetRowConfigureCallback = [this, PropertyHandle, ScopeRelation, ScopeRow](const FTypedElementWidgetConstructor& Constructor,
		RowHandle PickerWidgetRow, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> MatchedColumns)
		{
			DataStorage->AddColumn(PickerWidgetRow, FPropertyHandleWidgetColumn{.PropertyHandle = PropertyHandle});

			// The menu is built outside of the details view's scope, so hand over the scope this cell was constructed in
			if (DataStorage->IsRowAvailable(ScopeRow))
			{
				DataStorage->CreateRelation(ScopeRelation, PickerWidgetRow, ScopeRow);
			}
		};

	TSharedPtr<SWidget> Picker = StorageUi->ConstructWidget(PurposeRow, IUiProvider::EMatchApproach::LongestMatch, TargetRow,
		FMetaDataView(), WidgetRowConfigureCallback);
	return Picker.IsValid() ? Picker.ToSharedRef() : SNullWidget::NullWidget;
}

void SVerseObjectCellBase::OnMenuOpenChanged(bool bOpen)
{
	if (!bOpen && ComboButton.IsValid())
	{
		ComboButton->SetMenuContent(SNullWidget::NullWidget);
	}
}

FText SVerseObjectCellBase::GetPropertyValueName() const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	if (PropertyHandle.IsValid())
	{
		UObject* Value = nullptr;
		FPropertyAccess::Result Result = PropertyHandle->GetValue(Value);
		const UObject* Object = Result == FPropertyAccess::Success ? GetDisplayedObject(Value) : nullptr;
		if (Object)
		{
			// A class default object (e.g. the root of the prefab being edited) is named after the asset that generates its class, as the outliner does
			if (Object->HasAnyFlags(RF_ClassDefaultObject))
			{
				const UClass* Class = Object->GetClass();
				Object = Class->ClassGeneratedBy ? Class->ClassGeneratedBy.Get() : Class;
			}
			return FText::AsCultureInvariant(::Verse::Names::UEPropToVerseName(Object->GetFName()));
		}
		else if (Result == FPropertyAccess::MultipleValues)
		{
			return LOCTEXT("MultipleValues", "Multiple Values");
		}
	}
	return LOCTEXT("None", "None");
}

FText SVerseObjectCellBase::GetPropertyValueName_Tooltip() const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	if (PropertyHandle.IsValid())
	{
		UObject* Value = nullptr;
		const UObject* Object = PropertyHandle->GetValue(Value) == FPropertyAccess::Success ? GetDisplayedObject(Value) : nullptr;
		if (Object)
		{
			FString ObjectPath;
			Object->GetPathName(nullptr, ObjectPath);
			return FText::AsCultureInvariant(ObjectPath);
		}
	}
	return LOCTEXT("None", "None");
}

bool SVerseObjectCellBase::OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const
{
	if (!InAssets.IsEmpty() && IsObjectCompatible(InAssets[0].GetAsset()))
	{
		return true;
	}

	OutReason = LOCTEXT("IncompatibleAsset", "The dropped asset is not compatible with this verse object property.");
	return false;
}

void SVerseObjectCellBase::OnAssetDropped(const FDragDropEvent& /*DragDropEvent*/, TArrayView<FAssetData> InAssets)
{
	if (!InAssets.IsEmpty())
	{
		UObject* AssetObject = InAssets[0].GetAsset();
		if (IsObjectCompatible(AssetObject))
		{
			WriteObjectValue(AssetObject);
		}
	}
}

//
// SVerseObjectPickerBase
//

TSharedRef<SWidget> SVerseObjectPickerBase::BuildPicker()
{
	using namespace UE::Editor::DataStorage::Picker;

	if (!HasInstanceContext())
	{
		return MakeMenuBackground(
				SNew(SEverythingPicker)
				.WidthOverride(350.0f)
				.HeightOverride(300.0f)
				.ShowTabLabelWhenSingle(false)
				+ SEverythingPicker::Context()
				.Label(LOCTEXT("VerseObjectReferenceContext", "Reference"))
				[
					MakeReferenceContextView()
				]);
	}

	return SNew(SEverythingPicker)
		.WidthOverride(350.0f)
		.HeightOverride(300.0f)
		+ SEverythingPicker::Context()
		.Label(LOCTEXT("VerseObjectReferenceContext", "Reference"))
		.ToolTip(LOCTEXT("VerseObjectReferenceContextToolTip", "Reference any existing object in the scene"))
		[
			MakeReferenceContextView()
		]
		+ SEverythingPicker::Context()
		.Label(LOCTEXT("VerseObjectInstanceContext", "Create"))
		.ToolTip(LOCTEXT("VerseObjectInstanceContextToolTip", "Create a new object to use"))
		[
			MakeInstanceContextView()
		];
}

TSharedRef<SWidget> SVerseObjectPickerBase::MakeMenuBackground(const TSharedRef<SWidget>& Content)
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(2.0f)
		[
			Content
		];
}

bool SVerseObjectPickerBase::HasInstanceContext() const
{
	return true;
}

TSharedRef<SWidget> SVerseObjectPickerBase::MakeInstanceContextView()
{
	using namespace UE::Editor::DataStorage::Picker;

	// Explain an empty list: no class the property accepts can be built, since each has a required field without a default that isn't @editable
	UClass* PickableClass = GetPickableClass();
	const FProperty* BlockingProperty = nullptr;
	if (PickableClass && !PickableClass->IsChildOf<verse::component>() && !PropertyEditorUtils::CanConstructClassOrSubclass(PickableClass, &BlockingProperty))
	{
		const FText TypeName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(PickableClass);
		const FText FieldName = BlockingProperty
			? FText::FromString(Verse::Names::UEPropToVerseName(BlockingProperty->GetFName()))
			: LOCTEXT("UncreatableTypeUnknownField", "a field");
		return SNew(SBox)
			.Padding(8.0f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Text(FText::Format(LOCTEXT("UncreatableTypeMessage",
					"{0} can't be created in the editor because {1} has no default and isn't @editable.\n"
					"Reference an existing object, or change the Verse code."), TypeName, FieldName))
			];
	}

	return SNew(SVerseTypeListContextView)
		.ScopeRow(GetConstructionScope())
		.ScopeQueryRow(GetScopeQueryRow())
		.BaseType(PickableClass)
		.SearchingEnabled(true)
		.OnSelectionChanged(FOnSelectionChanged::CreateSP(this, &SVerseObjectPickerBase::OnInstanceSelected));
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SVerseObjectPickerBase::MakeSceneObjectRowsNode()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// Resolve the scope's root entity row: This could be the level's level_entity or a prefab's root entity (Edit In Place)

	// TODO: This logic may not hold up with sub simulations, we might not want to allow referencing entities from
	// outside your sub-simulation, in which case the scope stack would have to carry an entry per sub sim.

	FRowHandleArray OwningEntityRows = GetOwningObjectRows();

	// In the case of multi selection, we currently assume that it's not possible to select rows from two different scope roots
	// within the same context. This may change in the future and need adjustment.
	const RowHandle QueryRow = OwningEntityRows.Num() ? OwningEntityRows.GetRows()[0] : InvalidRowHandle;

	const RowHandle ScopeRootRow = UE::SceneGraphEditorUtil::ResolveEditingScopeRootRow(*DataStorage, GetConstructionScope(), QueryRow);

	// EditorObjectHierarchy is a Legacy (column-backed) hierarchy, so there is no RelationTypeHandle for
	// IsAncestorOf/IsDescendantOf; walk parents explicitly with GetParentRow. Resolve the handle once here.
	const FHierarchyHandle ObjectHierarchy =
		DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);

	// List all UObject rows, then keep only those that can be picked for the property, are under the root entity associated with the
	// currently active scope, and are not the entity that owns the property.
	// The filter captures copies rather than this, since the viewport picker keeps the node alive past this widget.
	TSharedRef<QueryStack::FQueryNode> ObjectQueryNode =
		MakeShared<QueryStack::FQueryNode>(*DataStorage, Select().Where().All<FTypedElementUObjectColumn>().Compile());
	TSharedRef<QueryStack::FRowQueryResultsNode> ObjectResultsNode =
		MakeShared<QueryStack::FRowQueryResultsNode>(*DataStorage, ObjectQueryNode,
			QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
	return MakeShared<QueryStack::FRowFilterNode>(DataStorage, ObjectResultsNode,
		[Storage = DataStorage, WeakPickableClass = TWeakObjectPtr<UClass>(GetPickableClass()), ReferenceFilter = MakeReferenceFilter(),
			OwningEntityRows, ScopeRootRow, ObjectHierarchy](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementUObjectColumn& ObjectColumn)
		{
			RowHandle ContextRow = Context.GetCurrentRow();

			// Prevent self-referencing: exclude any entities that own the properties being edited.
			if (OwningEntityRows.Contains(ContextRow))
			{
				return false;
			}

			// Ensure that the object can be picked for the property.
			if (!IsObjectCompatible(ObjectColumn.Object.Get(), WeakPickableClass.Get(), ReferenceFilter))
			{
				return false;
			}

			// Scope the reference list to entities under the current scope's root entity.
			if (ScopeRootRow == InvalidRowHandle)
			{
				return true;
			}
			RowHandle Ancestor = ContextRow;
			while (Ancestor != InvalidRowHandle)
			{
				if (Ancestor == ScopeRootRow)
				{
					return true;
				}
				Ancestor = Storage->GetParentRow(ObjectHierarchy, Ancestor);
			}
			return false;
		});
}

TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> SVerseObjectPickerBase::MakeModuleInstanceRowsNode()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	TSharedRef<QueryStack::FQueryNode> InstanceQueryNode =
		MakeShared<QueryStack::FQueryNode>(*DataStorage, SelectVerseModuleInstanceRows());

	TSharedRef<QueryStack::FRowQueryResultsNode> InstanceResultsNode =
		MakeShared<QueryStack::FRowQueryResultsNode>(*DataStorage, InstanceQueryNode,
			QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);

	// Keep only the instances that can actually be assigned to the property slot, using IsObjectCompatible, which picked rows are checked
	// against. The filter captures copies rather than this, since the viewport picker keeps the node alive past this widget.
	return MakeShared<QueryStack::FRowFilterNode>(DataStorage, InstanceResultsNode,
		[WeakPickableClass = TWeakObjectPtr<UClass>(GetPickableClass()), ReferenceFilter = MakeReferenceFilter()](
			TConstQueryContext<CurrentRowInfo> Context, const FTypedElementUObjectColumn& ObjectColumn)
		{
			const UObject* Instance = ObjectColumn.Object.Get();
			if (!IsObjectCompatible(Instance, WeakPickableClass.Get(), ReferenceFilter))
			{
				return false;
			}

			// Remove hidden classes or modules
			if (Instance->GetClass()->HasAnyClassFlags(CLASS_HideDropDown))
			{
				return false;
			}
			const UObject* Outer = Instance->GetOuter();
			return Outer == nullptr || !Outer->GetClass()->HasAnyClassFlags(CLASS_HideDropDown);
		});
}

UE::Editor::DataStorage::RowHandle SVerseObjectPickerBase::GetScopeQueryRow() const
{
	using namespace UE::Editor::DataStorage;

	FRowHandleArray OwningObjectRows = GetOwningObjectRows();
	return OwningObjectRows.IsEmpty() ? InvalidRowHandle : OwningObjectRows.GetRows()[0];
}

UE::Editor::DataStorage::RowHandle SVerseObjectPickerBase::GetScopeRootRow() const
{
	return UE::SceneGraphEditorUtil::ResolveEditingScopeRootRow(*DataStorage, GetConstructionScope(), GetScopeQueryRow());
}

UE::Editor::DataStorage::FRowHandleArray SVerseObjectPickerBase::GetOwningObjectRows() const
{
	using namespace UE::Editor::DataStorage;

	FRowHandleArray OwningObjectRows;

	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (!ensureMsgf(Storage && Compatibility, TEXT("Expected TEDS and TEDS Compat to be initialized inside a TEDS UI widget")))
	{
		return OwningObjectRows;
	}

	if (TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle())
	{
		TArray<UObject*> PropertyOuters;
		PropertyHandle->GetOuterObjects(PropertyOuters);

		for (const UObject* OwningObject : PropertyOuters)
		{
			const RowHandle OwningObjectRow = FindOwningObjectRow(OwningObject);
			if (OwningObjectRow != InvalidRowHandle)
			{
				OwningObjectRows.Add(OwningObjectRow);
			}
		}
	}

	return OwningObjectRows;
}

void SVerseObjectPickerBase::OnInstanceSelected(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
{
	SetObjectValuePerObject(InstantiateObjectsFromTypeRow(Row));
}

UE::Editor::DataStorage::Picker::FOnSelectionChanged SVerseObjectPickerBase::MakeReferenceSelectionHandler()
{
	using namespace UE::Editor::DataStorage;

	return Picker::FOnSelectionChanged::CreateLambda(
		[Storage = DataStorage, WeakPickableClass = TWeakObjectPtr<UClass>(GetPickableClass()), ReferenceFilter = MakeReferenceFilter(),
			ObjectWriter = MakeObjectWriter(), WeakPicker = TWeakPtr<SWidget>(AsShared())](RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
		{
			// The view can show rows that can't be picked. It doesn't let them be selected, but ignore anything incompatible anyway and 
			// leave the menu open, so the user can still pick something else.
			const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(Row);
			UObject* Object = ObjectColumn ? ObjectColumn->Object.Get() : nullptr;
			if (!IsObjectCompatible(Object, WeakPickableClass.Get(), ReferenceFilter))
			{
				return;
			}

			ObjectWriter(Object);

			// This picker doesn't own the menu it's shown in, so dismiss whichever menu contains it, if it's still open
			if (TSharedPtr<SWidget> PinnedPicker = WeakPicker.Pin())
			{
				FSlateApplication::Get().DismissMenuByWidget(PinnedPicker.ToSharedRef());
			}
		});
}

TArray<const UObject*> SVerseObjectPickerBase::InstantiateObjectsFromTypeRow(UE::Editor::DataStorage::RowHandle TypeRow) const
{
	TArray<const UObject*> NewObjects;

	if (!DataStorage->IsRowAvailable(TypeRow))
	{
		return NewObjects;
	}

	const FTypedElementClassTypeInfoColumn* TypeInfoColumn = DataStorage->GetColumn<FTypedElementClassTypeInfoColumn>(TypeRow);
	if (!TypeInfoColumn)
	{
		return NewObjects;
	}

	const UClass* Type = TypeInfoColumn->TypeInfo.Get();
	if (!IsVerseTypeCompatible(Type, GetPickableClass()))
	{
		return NewObjects;
	}

	// The instance view already hides types that can't be default constructed; re-check defensively.
	if (!ensureMsgf(UE::SceneGraphEditorUtil::IsVerseClassConstructible(Type), TEXT("Expected picked type to be default constructible")))
	{
		return NewObjects;
	}

	TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
	if (!PropertyHandle.IsValid())
	{
		return NewObjects;
	}

	TArray<UObject*> PropertyOuters;
	PropertyHandle->GetOuterObjects(PropertyOuters);
	if (PropertyOuters.IsEmpty() || PropertyOuters.Contains(nullptr))
	{
		return NewObjects;
	}

	NewObjects.Reserve(PropertyOuters.Num());
	for (UObject* PropertyOuter : PropertyOuters)
	{
		NewObjects.Add(NewSubobject(PropertyOuter, Type));
	}

	return NewObjects;
}

void SVerseObjectPickerBase::SetObjectValuePerObject(TConstArrayView<const UObject*> Objects)
{
	WriteObjectValuePerObject(Objects);

	// This picker doesn't own the menu it's shown in, so dismiss whichever menu contains it
	FSlateApplication::Get().DismissMenuByWidget(AsShared());
}

#undef LOCTEXT_NAMESPACE
