// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseObjectPropertyWidget.h"

#include "AssetRegistry/AssetData.h"
#include "Columns/TedsPropertyNodeColumns.h"
#include "Component.h"
#include "Context/TedsPickerContextUtil.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "DataStorage/Features.h" 
#include "DataStorage/Scope/EditorDataScope.h"
#include "DetailLayoutBuilder.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h" 
#include "Entity.h"
#include "Factories/TedsEditorHierarchyFactory.h" 
#include "IVerseAccessSpecifierProvider.h"
#include "LevelEditor.h"
#include "PropertyHandle.h"
#include "SAssetDropTarget.h"
#include "SceneGraphEditorUtil.h" 
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SEverythingPicker.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseObjectPropertyWidget"

namespace UE::Editor::DataStorage::Private
{
	// Shared base for the verse-object property picker widgets. Owns everything both variants have in common: the
	// combo button, the current-value display, reading the property handle / verse class from their columns, and
	// writing a picked object back through the property handle. State is kept minimal: only the target/widget row
	// handles and the data storage are stored, with the property handle and verse class read on demand.
	
	// The only behavior that differs between variants is which picker contexts OnGetMenuContent() surfaces, so it is
	// left pure virtual. See SVerseEntityPropertyWidget (Reference + Instance) and SVerseClassPropertyWidget (Instance
	// only).
	class SVerseObjectPropertyWidgetBase : public SCompoundWidget
	{
	protected:
		// Shared construction: cache the row handles / data storage. Derived widgets
		// call this from their own Construct and then assemble their ChildSlot (optionally wrapping BuildComboButton).
		void CommonConstruct(ICoreProvider* InDataStorage, RowHandle InTargetRow, RowHandle InWidgetRow);

		// Builds the combo button (value text + tooltip) and stores it in ComboButton. The button summons
		// OnGetMenuContent() when opened.
		TSharedRef<SWidget> BuildComboButton();

		// The picker contents shown when the combo button is opened. Implemented per-variant.
		virtual TSharedRef<SWidget> OnGetMenuContent() = 0;
		
		// Get the editing verse scope row, virtual so the entity specific widget can account for in-place mode.
		virtual RowHandle GetEditingVerseScopeRow() const;

		void OnMenuOpenChanged(bool bOpen);

		// Instance picker selection handler (shared by both variants).
		void OnInstanceSelected(RowHandle Row, ESelectInfo::Type SelectInfo);

		// True if Object is non-null and its class derives from the column's verse class.
		bool IsObjectCompatible(const UObject* Object) const;

		FText GetPropertyValueName() const;
		FText GetPropertyValueName_Tooltip() const;

		// Read the property handle / verse class from their columns on demand (never cached).
		TSharedPtr<IPropertyHandle> GetPropertyHandle() const;
		UVerseClass* GetVerseClass() const;

		// Resolve the scope row captured at construction time (via the WidgetScopeRelation on the widget row).
		RowHandle GetConstructionScope() const;

		// Resolve / create the object to assign from a picked row.
		UObject* GetObjectFromRow(RowHandle Row) const;
		UObject* InstantiateObjectFromTypeRow(RowHandle TypeRow) const;

		// Write the picked object back through the property handle and close the menu.
		void SetObjectValue(UObject* Object);

		// Builds the instance (type list) picker context, shown by both variants.
		TSharedRef<SWidget> MakeInstanceContextView();
		
		ICoreProvider* DataStorage = nullptr;
		RowHandle TargetRow = InvalidRowHandle;
		RowHandle WidgetRow = InvalidRowHandle;

		TSharedPtr<SComboButton> ComboButton;
	};

	// Picker for verse::entity (or subclass) properties: offers both an existing-object "Reference" view and a type
	// "Instance" view, and supports assigning a compatible existing object via drag/drop.
	class SVerseEntityPropertyWidget : public SVerseObjectPropertyWidgetBase
	{
	public:
		SLATE_BEGIN_ARGS(SVerseEntityPropertyWidget) {}
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, TargetRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	protected:
		virtual TSharedRef<SWidget> OnGetMenuContent() override;
		
		virtual RowHandle GetEditingVerseScopeRow() const override;
		
		RowHandle GetOwningEntityRow() const;

		// Builds the existing-object "Reference" picker context (entity-only).
		TSharedRef<SWidget> MakeReferenceContextView();

		// Reference picker selection handler.
		void OnReferenceSelected(RowHandle Row, ESelectInfo::Type SelectInfo);

		// Asset drag/drop onto the combo button (assign an existing object that derives from the verse class).
		bool OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const;
		void OnAssetDropped(const FDragDropEvent& DragDropEvent, TArrayView<FAssetData> InAssets);
	};

	// Picker for non-entity verse-class properties: instance (type list) view only.
	class SVerseClassPropertyWidget : public SVerseObjectPropertyWidgetBase
	{
	public:
		SLATE_BEGIN_ARGS(SVerseClassPropertyWidget) {}
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, TargetRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		virtual TSharedRef<SWidget> OnGetMenuContent() override;
	};

	//
	// SVerseObjectPropertyWidgetBase
	//

	void SVerseObjectPropertyWidgetBase::CommonConstruct(ICoreProvider* InDataStorage, RowHandle InTargetRow, RowHandle InWidgetRow)
	{
		DataStorage = InDataStorage;
		TargetRow = InTargetRow;
		WidgetRow = InWidgetRow;
	}

	TSharedRef<SWidget> SVerseObjectPropertyWidgetBase::BuildComboButton()
	{
		return SAssignNew(ComboButton, SComboButton)
			.OnGetMenuContent(this, &SVerseObjectPropertyWidgetBase::OnGetMenuContent)
			.OnMenuOpenChanged(this, &SVerseObjectPropertyWidgetBase::OnMenuOpenChanged)
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(this, &SVerseObjectPropertyWidgetBase::GetPropertyValueName)
					.ToolTipText(this, &SVerseObjectPropertyWidgetBase::GetPropertyValueName_Tooltip)
				]
			];
	}

	TSharedRef<SWidget> SVerseObjectPropertyWidgetBase::MakeInstanceContextView()
	{
		using namespace UE::Editor::DataStorage::Queries;
		using namespace UE::Editor::DataStorage::Picker;

		RowHandle EditingVerseScopeRow = GetEditingVerseScopeRow();
		// Enumerate the BaseType (VerseClass + subclasses) hierarchy inside STypeListContextView, then apply the
		// access-specifier check as a per-row filter over just those subclass rows.
		return SNew(STypeListContextView)
			.BaseType(GetVerseClass())
			.RowFilter(BuildConstQueryFunction<bool>(
				[this, EditingVerseScopeRow](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementClassTypeInfoColumn& ClassTypeInfoColumn)
				{
					return SceneGraphEditorUtil::CanConstructClassFromScope(*DataStorage, EditingVerseScopeRow, ClassTypeInfoColumn.TypeInfo.Get(), EAccessResult::Full);
				}))
			.SearchingEnabled(true)
			.OnSelectionChanged(FOnSelectionChanged::CreateSP(this, &SVerseObjectPropertyWidgetBase::OnInstanceSelected));
	}

	void SVerseObjectPropertyWidgetBase::OnMenuOpenChanged(bool bOpen)
	{
		if (!bOpen && ComboButton.IsValid())
		{
			ComboButton->SetMenuContent(SNullWidget::NullWidget);
		}
	}
	
	RowHandle SVerseObjectPropertyWidgetBase::GetEditingVerseScopeRow() const
	{
		// Default scope resolution path
		if (const FEditingVerseScope* EditingScope = DataStorage->GetScopeData<FEditingVerseScope>(GetConstructionScope()))
		{
			return  DataStorage->LookupMappedRow(VersePathMappingDomain, FMapKeyView(EditingScope->EditingScopeVersePath));
		}
		
		return InvalidRowHandle;
	}

	void SVerseObjectPropertyWidgetBase::OnInstanceSelected(RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
	{
		SetObjectValue(InstantiateObjectFromTypeRow(Row));
	}

	FText SVerseObjectPropertyWidgetBase::GetPropertyValueName() const
	{
		TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (PropertyHandle.IsValid())
		{
			UObject* Object = nullptr;
			if (PropertyHandle->GetValue(Object) == FPropertyAccess::Success && Object)
			{
				return FText::AsCultureInvariant(::Verse::Names::UEPropToVerseName(Object->GetFName()));
			}
		}
		return LOCTEXT("None", "None");
	}

	FText SVerseObjectPropertyWidgetBase::GetPropertyValueName_Tooltip() const
	{
		TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (PropertyHandle.IsValid())
		{
			UObject* Object = nullptr;
			if (PropertyHandle->GetValue(Object) == FPropertyAccess::Success && Object)
			{
				FString ObjectPath;
				Object->GetPathName(nullptr, ObjectPath);
				return FText::AsCultureInvariant(ObjectPath);
			}
		}
		return LOCTEXT("None", "None");
	}

	TSharedPtr<IPropertyHandle> SVerseObjectPropertyWidgetBase::GetPropertyHandle() const
	{
		if (const FPropertyHandleWidgetColumn* Column = DataStorage->GetColumn<FPropertyHandleWidgetColumn>(WidgetRow))
		{
			return Column->PropertyHandle.Pin();
		}
		return nullptr;
	}

	UVerseClass* SVerseObjectPropertyWidgetBase::GetVerseClass() const
	{
		if (const FPropertyVerseClassColumn* Column = DataStorage->GetColumn<FPropertyVerseClassColumn>(TargetRow))
		{
			return Column->VerseClass.Get();
		}
		return nullptr;
	}

	RowHandle SVerseObjectPropertyWidgetBase::GetConstructionScope() const
	{
		return DataStorage->GetRelationObject(DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow);
	}

	UObject* SVerseObjectPropertyWidgetBase::GetObjectFromRow(RowHandle Row) const
	{
		if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
		{
			// The reference view is already filtered to compatible objects; re-check defensively.
			UObject* Object = ObjectColumn->Object.Get();
			if (ensureMsgf(IsObjectCompatible(Object), TEXT("Expected picked object to be compatible with the property slot")))
			{
				return Object;
			}
		}
		
		return nullptr;
	}

	bool SVerseObjectPropertyWidgetBase::IsObjectCompatible(const UObject* Object) const
	{
		UVerseClass* VerseClass = GetVerseClass();
		return Object != nullptr && VerseClass != nullptr && Object->IsA(VerseClass);
	}

	UObject* SVerseObjectPropertyWidgetBase::InstantiateObjectFromTypeRow(RowHandle TypeRow) const
	{
		if (!DataStorage->IsRowAvailable(TypeRow))
		{
			return nullptr;
		}

		const FTypedElementClassTypeInfoColumn* TypeInfoColumn = DataStorage->GetColumn<FTypedElementClassTypeInfoColumn>(TypeRow);
		if (!TypeInfoColumn)
		{
			return nullptr;
		}

		const UClass* Type = TypeInfoColumn->TypeInfo.Get();
		UVerseClass* VerseClass = GetVerseClass();
		if (!Type || !VerseClass || !Type->IsChildOf(VerseClass))
		{
			return nullptr;
		}

		TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (!PropertyHandle.IsValid())
		{
			return nullptr;
		}

		// Only operate on a single outer so we have an unambiguous object to instantiate under.
		TArray<UObject*> PropertyOuters;
		PropertyHandle->GetOuterObjects(PropertyOuters);
		if (PropertyOuters.Num() != 1)
		{
			return nullptr;
		}

		UObject* PropertyOuter = PropertyOuters[0];
		const FName NewObjectName = MakeUniversallyUniqueObjectName(PropertyOuter, Type->GetFName());

		return NewObject<UObject>(PropertyOuter, Type, NewObjectName, RF_Transactional);
	}

	void SVerseObjectPropertyWidgetBase::SetObjectValue(UObject* Object)
	{
		if (ComboButton.IsValid())
		{
			ComboButton->SetIsOpen(false);
		}

		if (!Object)
		{
			return;
		}

		if (TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle())
		{
			// Set using formatted string to avoid the EditInlineNew check in FPropertyHandleObject::SetValue
			// (matches FEntityReferenceCustomization::SetEntityReference).
			PropertyHandle->SetValueFromFormattedString(Object->GetPathName());
		}
	}

	//
	// SVerseEntityPropertyWidget
	//

	void SVerseEntityPropertyWidget::Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		ChildSlot
		[
			SNew(SAssetDropTarget)
			.OnAreAssetsAcceptableForDropWithReason(this, &SVerseEntityPropertyWidget::OnAssetDraggedOver)
			.OnAssetsDropped(this, &SVerseEntityPropertyWidget::OnAssetDropped)
			[
				BuildComboButton()
			]
		];
	}
	
	// TODO: Entity ref properties can also be owned by non entities, so this may require modification in the future
	RowHandle SVerseEntityPropertyWidget::GetOwningEntityRow() const
	{
		// Grab the entity component that owns the property and then the owning entity from the component
		const verse::entity* OwningEntity = nullptr;
		if (TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle())
		{
			TArray<UObject*> PropertyOuters;
			PropertyHandle->GetOuterObjects(PropertyOuters);
			if (PropertyOuters.Num() == 1 && PropertyOuters[0])
			{
				UObject* Owner = PropertyOuters[0];
				OwningEntity = Cast<verse::entity>(Owner);
				if (!OwningEntity)
				{
					verse::component* OwningComponent = Cast<verse::component>(Owner);
					if (!OwningComponent)
					{
						OwningComponent = Owner->GetTypedOuter<verse::component>();
					}
					OwningEntity = OwningComponent ? OwningComponent->GetEntity() : Owner->GetTypedOuter<verse::entity>();
				}
			}
		}
		
		RowHandle OwningEntityRow = InvalidRowHandle;
		if (OwningEntity != nullptr)
		{
			if (const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
			{
				OwningEntityRow = Compatibility->FindRowWithCompatibleObject(OwningEntity);
			}
		}
		
		return OwningEntityRow;
	}

	TSharedRef<SWidget> SVerseEntityPropertyWidget::MakeReferenceContextView()
	{
		using namespace UE::Editor::DataStorage::Queries;
		using namespace UE::Editor::DataStorage::Picker;

		const RowHandle ScopeRow = GetConstructionScope();

		// Resolve the scope's root entity row: the level's level_entity, or the prefab root when editing a prefab in
		// place. The owning entity is the escalation row so the escalated (prefab) scope is used only when that entity
		// is actually being edited in place (carries FEditInPlaceTag); otherwise the surrounding editing scope applies.
		
		// TODO: This logic may not hold up with sub simulations, we might not want to allow referencing entities from
		// outside your sub-simulation, in which case the escalated scope would have to be extended to return the
		// root of the current object's owning sub sim.
		
		RowHandle OwningEntityRow = GetOwningEntityRow();
		
		const RowHandle ScopeRootRow = SceneGraphEditorUtil::ResolveEditingScopeRootRow(*DataStorage, ScopeRow, OwningEntityRow);
		
		// EditorObjectHierarchy is a Legacy (column-backed) hierarchy, so there is no RelationTypeHandle for
		// IsAncestorOf/IsDescendantOf; walk parents explicitly with GetParentRow. Resolve the handle once here.
		const FHierarchyHandle ObjectHierarchy =
			DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);

		// Build a filtered query stack for the existing-objects view: list all UObject rows, then keep only those
		// whose object derives from the column's verse class, are under the root entity associated with the currently active
		// scope, and are not the entity that owns the property.
		UVerseClass* VerseClass = GetVerseClass();
		TSharedRef<QueryStack::FQueryNode> ObjectQueryNode =
			MakeShared<QueryStack::FQueryNode>(*DataStorage, Select().Where().All<FTypedElementUObjectColumn>().Compile());
		TSharedRef<QueryStack::FRowQueryResultsNode> ObjectResultsNode =
			MakeShared<QueryStack::FRowQueryResultsNode>(*DataStorage, ObjectQueryNode,
				QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
		TSharedPtr<QueryStack::FRowFilterNode> ObjectFilterNode =
			MakeShared<QueryStack::FRowFilterNode>(DataStorage, ObjectResultsNode,
				[this, VerseClass, OwningEntityRow, ScopeRootRow, ObjectHierarchy](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementUObjectColumn& ObjectColumn)
				{
					RowHandle ContextRow = Context.GetCurrentRow();
						
					// Prevent self-referencing: exclude the entity that owns the property.
					if (ContextRow == OwningEntityRow)
					{
						return false;
					}
						
					// Ensure that the object derives from the verse class we want to pick.
					const UObject* Object = ObjectColumn.Object.Get();
					if (Object == nullptr || VerseClass == nullptr || !Object->IsA(VerseClass))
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
						Ancestor = DataStorage->GetParentRow(ObjectHierarchy, Ancestor);
					}
					return false;
				});
		
		RowHandle EditingVerseScopeRow = GetEditingVerseScopeRow();
		
		// Finally, filter the query results by any access specifiers applicable for the current scope.
		TSharedPtr<QueryStack::FRowFilterNode> AccessSpecifierFilterNode =
			MakeShared<QueryStack::FRowFilterNode>(DataStorage, ObjectFilterNode,
				[this, EditingVerseScopeRow](TConstQueryContext<CurrentRowInfo> Context)
				{
					return SceneGraphEditorUtil::CanReadValueFieldFromScope(*DataStorage, EditingVerseScopeRow, Context.GetCurrentRow(), EAccessResult::Full);
				});

		return SNew(SObjectReferenceContextView)
			.QueryStack(AccessSpecifierFilterNode)
			.HierarchyHandle(ObjectHierarchy)
			.SearchingEnabled(true)
			.OnSelectionChanged(FOnSelectionChanged::CreateSP(this,
				&SVerseEntityPropertyWidget::OnReferenceSelected));
	}

	TSharedRef<SWidget> SVerseEntityPropertyWidget::OnGetMenuContent()
	{
		using namespace UE::Editor::DataStorage::Picker;

		return SNew(SEverythingPicker)
			.WidthOverride(350.0f)
			.HeightOverride(300.0f)
			+ SEverythingPicker::Context()
			.Label(LOCTEXT("VerseObjectReferenceContext", "Reference"))
			[
				MakeReferenceContextView()
			]
			+ SEverythingPicker::Context()
			.Label(LOCTEXT("VerseObjectInstanceContext", "Instance"))
			[
				MakeInstanceContextView()
			];
	}
	
	RowHandle SVerseEntityPropertyWidget::GetEditingVerseScopeRow() const
	{
		const RowHandle ScopeRow = GetConstructionScope();
		RowHandle OwningEntityRow = GetOwningEntityRow();
		
		// Use the escalated scope if we are in edit in place mode
		FString EditingScopeVersePath = SceneGraphEditorUtil::ResolveEditingScopeVersePath(*DataStorage, ScopeRow, OwningEntityRow);
		RowHandle VerseScopeRow = DataStorage->LookupMappedRow(VersePathMappingDomain, FMapKeyView(EditingScopeVersePath));
		
		return VerseScopeRow;
	}

	void SVerseEntityPropertyWidget::OnReferenceSelected(RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
	{
		SetObjectValue(GetObjectFromRow(Row));
	}

	bool SVerseEntityPropertyWidget::OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const
	{
		if (!InAssets.IsEmpty() && IsObjectCompatible(InAssets[0].GetAsset()))
		{
			return true;
		}

		OutReason = LOCTEXT("IncompatibleAsset", "The dropped asset is not compatible with this verse object property.");
		return false;
	}

	void SVerseEntityPropertyWidget::OnAssetDropped(const FDragDropEvent& /*DragDropEvent*/, TArrayView<FAssetData> InAssets)
	{
		if (!InAssets.IsEmpty())
		{
			UObject* AssetObject = InAssets[0].GetAsset();
			if (IsObjectCompatible(AssetObject))
			{
				SetObjectValue(AssetObject);
			}
		}
	}

	//
	// SVerseClassPropertyWidget
	//

	void SVerseClassPropertyWidget::Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		ChildSlot
		[
			BuildComboButton()
		];
	}

	TSharedRef<SWidget> SVerseClassPropertyWidget::OnGetMenuContent()
	{
		using namespace UE::Editor::DataStorage::Picker;

		return SNew(SEverythingPicker)
			.WidthOverride(350.0f)
			.HeightOverride(300.0f)
			+ SEverythingPicker::Context()
			.Label(LOCTEXT("VerseObjectInstanceContext", "Instance"))
			[
				MakeInstanceContextView()
			];
	}
}

void UVerseObjectPropertyWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
                                                                   UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FVerseObjectPropertyWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID()),
		TColumn<FEditorDataStoragePropertyVerseClassColumn>());
}

FVerseObjectPropertyWidgetConstructor::FVerseObjectPropertyWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseObjectPropertyWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	
	if (DataStorage)
	{
		// Cache the construction-time scope by relating the widget row to the current scope row via the WidgetScopeRelation,
		// so the widget can resolve it later (see SVerseObjectPropertyWidgetBase::GetConstructionScope).
		// TODO: We might want to do this generically for all TEDS UI widgets in the future.
		if (DataStorage->IsRowAvailable(WidgetRow))
		{
			const RowHandle ScopeRow = Scope::GetCurrentScope();
			if (DataStorage->IsRowAvailable(ScopeRow))
			{
				DataStorage->CreateRelation(
					DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName), WidgetRow, ScopeRow);
			}
		}

		// Verse::entity (and its subclasses) get the full picker (existing-object Reference view + type Instance view and
		// asset drag/drop); any other verse class gets an instance-only picker.
		UVerseClass* VerseClass = nullptr;
		if (const FPropertyVerseClassColumn* Column = DataStorage->GetColumn<FPropertyVerseClassColumn>(TargetRow))
		{
			VerseClass = Column->VerseClass.Get();
		}

		if (VerseClass && VerseClass->IsChildOf(verse::entity::StaticClass()))
		{
			return SNew(Private::SVerseEntityPropertyWidget)
				.DataStorage(DataStorage)
				.TargetRow(TargetRow)
				.WidgetRow(WidgetRow);
		}
		else
		{
			return SNew(Private::SVerseClassPropertyWidget)
				.DataStorage(DataStorage)
				.TargetRow(TargetRow)
				.WidgetRow(WidgetRow);
		}
	}

	return SNullWidget::NullWidget;;
}

#undef LOCTEXT_NAMESPACE
