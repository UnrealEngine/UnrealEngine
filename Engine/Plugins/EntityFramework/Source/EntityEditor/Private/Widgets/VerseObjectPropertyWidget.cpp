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
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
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
	
	// Both variants surface the same two picker contexts - a "Reference" view over existing objects and an "Instance"
	// view over constructible types - but they source the Reference view differently, so OnGetMenuContent() is left
	// pure virtual. SVerseEntityPropertyWidget lists object rows contained by the current scope's root entity and also
	// supports asset drag/drop; SVerseClassPropertyWidget lists module-level verse constants.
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
		
		// Get the editing verse scope row, virtual so a variant can override how the scope is resolved.
		virtual RowHandle GetEditingVerseScopeRow() const;

		// The rows of the entities that (transitively) owns the property being edited. 
		// Needed to resolve the editing scope while editing an entity in place and to prevent self-referencing.
		FRowHandleArray GetOwningObjectRows() const;

		void OnMenuOpenChanged(bool bOpen);

		// Instance picker selection handler (shared by both variants).
		void OnInstanceSelected(RowHandle Row, ESelectInfo::Type SelectInfo);

		// Reference picker selection handler (shared by both variants): assign the object on the picked row.
		void OnReferenceSelected(RowHandle Row, ESelectInfo::Type SelectInfo);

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

	// Picker for verse::entity (or subclass) properties: the "Reference" view lists existing objects contained by the
	// current scope's root entity, and a compatible existing object can also be assigned via drag/drop.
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

		// Builds the existing-object "Reference" picker context: every object row under the current scope's root
		// entity whose object derives from the property's verse class.
		TSharedRef<SWidget> MakeReferenceContextView();

		// Asset drag/drop onto the combo button (assign an existing object that derives from the verse class).
		bool OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const;
		void OnAssetDropped(const FDragDropEvent& DragDropEvent, TArrayView<FAssetData> InAssets);
		TWeakPtr<FEditorModeTools> GetPickerModeTools() const;
	};

	// Picker for non-entity verse-class properties: the "Reference" view lists module-level verse constants, since
	// those are the existing instances of such a class that can be referenced.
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
		TSharedRef<SWidget> MakeModuleLevelReferenceContextView();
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
		FRowHandleArray OwningObjectRows = GetOwningObjectRows();
		
		if (!OwningObjectRows.IsEmpty())
		{
			// Resolve scope against the owning entity, so that editing an entity in place lands on the scope the entity
			// actually belongs to rather than on the last pushed scope.
			
			// In the case of multi select, we simply use the first owning entity right now since you aren't allowed to select entities across
			// different scopes in the same context. This may need adjustment in the future.
			return SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*DataStorage, GetConstructionScope(), OwningObjectRows.GetRows()[0]);
		}
		return GetConstructionScope();
	}

	FRowHandleArray SVerseObjectPropertyWidgetBase::GetOwningObjectRows() const
	{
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
				if (OwningObject)
				{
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
					
					RowHandle OwningObjectRow = Compatibility->FindRowWithCompatibleObject(OwningObject);
					if (Storage->IsRowAvailable(OwningObjectRow))
					{
						OwningObjectRows.Add(OwningObjectRow);
					}
				}
			}
		}
		
		return OwningObjectRows;
	}

	void SVerseObjectPropertyWidgetBase::OnInstanceSelected(RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
	{
		SetObjectValue(InstantiateObjectFromTypeRow(Row));
	}

	void SVerseObjectPropertyWidgetBase::OnReferenceSelected(RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
	{
		SetObjectValue(GetObjectFromRow(Row));
	}

	FText SVerseObjectPropertyWidgetBase::GetPropertyValueName() const
	{
		TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (PropertyHandle.IsValid())
		{
			UObject* Object = nullptr;
			FPropertyAccess::Result Result = PropertyHandle->GetValue(Object);
			if (Result == FPropertyAccess::Success && Object)
			{
				return FText::AsCultureInvariant(::Verse::Names::UEPropToVerseName(Object->GetFName()));
			}
			else if (Result == FPropertyAccess::MultipleValues)
			{
				return LOCTEXT("MultipleValues", "Multiple Values");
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

		EObjectFlags Flags = RF_Transactional | PropertyOuter->GetMaskedFlags(RF_PropagateToSubObjects);
		if (PropertyOuter->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			Flags |= RF_ArchetypeObject;
		}

		return NewObject<UObject>(PropertyOuter, Type, NewObjectName, Flags);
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

	TSharedRef<SWidget> SVerseEntityPropertyWidget::MakeReferenceContextView()
	{
		using namespace UE::Editor::DataStorage::Queries;
		using namespace UE::Editor::DataStorage::Picker;

		const RowHandle ScopeRow = GetConstructionScope();

		// Resolve the scope's root entity row: This could be the level's level_entity or a prefab's root entity (Edit In Place)

		// TODO: This logic may not hold up with sub simulations, we might not want to allow referencing entities from
		// outside your sub-simulation, in which case the scope stack would have to carry an entry per sub sim.

		FRowHandleArray OwningEntityRows = GetOwningObjectRows();
		
		// In the case of multi selection, we currently assume that it's not possible to select rows from two different scope roots
		// within the same context. This may change in the future and need adjustment.
		RowHandle QueryRow = OwningEntityRows.Num() ? OwningEntityRows.GetRows()[0] : InvalidRowHandle;
		
		const RowHandle ScopeRootRow = SceneGraphEditorUtil::ResolveEditingScopeRootRow(*DataStorage, ScopeRow, QueryRow);
		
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
				[this, VerseClass, OwningEntityRows, ScopeRootRow, ObjectHierarchy](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementUObjectColumn& ObjectColumn)
				{
					RowHandle ContextRow = Context.GetCurrentRow();
						
					// Prevent self-referencing: exclude any entities that own the properties being edited.
					if (OwningEntityRows.Contains(ContextRow))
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
			.ShowViewportPicker(true)
			.PickerModeTools(GetPickerModeTools())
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

	TWeakPtr<FEditorModeTools> SVerseEntityPropertyWidget::GetPickerModeTools() const
	{
		if (const FEditorModeToolsScope* ModeToolsScope = DataStorage->GetScopeData<FEditorModeToolsScope>(GetConstructionScope()))
		{
			return ModeToolsScope->ModeTools;
		}
		return nullptr;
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

	TSharedRef<SWidget> SVerseClassPropertyWidget::MakeModuleLevelReferenceContextView()
	{
		using namespace UE::Editor::DataStorage::Queries;
		using namespace UE::Editor::DataStorage::Picker;

		UVerseClass* VerseClass = GetVerseClass();
		const RowHandle EditingVerseScopeRow = GetEditingVerseScopeRow();

		TSharedRef<QueryStack::FQueryNode> InstanceQueryNode =
			MakeShared<QueryStack::FQueryNode>(*DataStorage,
				Select().Where().All<FTypedElementUObjectColumn, FVerseModuleInstanceTag>().Compile());
		
		TSharedRef<QueryStack::FRowQueryResultsNode> InstanceResultsNode =
			MakeShared<QueryStack::FRowQueryResultsNode>(*DataStorage, InstanceQueryNode,
				QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);

		// Keep only the instances that can actually be assigned to the property slot.
		TSharedPtr<QueryStack::FRowFilterNode> InstanceFilterNode =
			MakeShared<QueryStack::FRowFilterNode>(DataStorage, InstanceResultsNode,
				[VerseClass](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementUObjectColumn& ObjectColumn)
				{
					const UObject* Instance = ObjectColumn.Object.Get();
					if (Instance == nullptr || VerseClass == nullptr || !Instance->IsA(VerseClass))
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

		// Finally, filter the query results by any access specifiers applicable for the current scope. This resolves the
		// VerseFieldValueOf relation on the value row to reach its declaration row which is where the access specifier is stored
		TSharedPtr<QueryStack::FRowFilterNode> AccessSpecifierFilterNode =
			MakeShared<QueryStack::FRowFilterNode>(DataStorage, InstanceFilterNode,
				[this, EditingVerseScopeRow](TConstQueryContext<CurrentRowInfo> Context)
				{
					return SceneGraphEditorUtil::CanReadValueFieldFromScope(*DataStorage, EditingVerseScopeRow, Context.GetCurrentRow(), EAccessResult::Full);
				});

		return SNew(SObjectReferenceContextView)
			.QueryStack(AccessSpecifierFilterNode)
			.HierarchyHandle(DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
			.SearchingEnabled(true)
			.OnSelectionChanged(FOnSelectionChanged::CreateSP(this,
				&SVerseClassPropertyWidget::OnReferenceSelected));
	}

	TSharedRef<SWidget> SVerseClassPropertyWidget::OnGetMenuContent()
	{
		using namespace UE::Editor::DataStorage::Picker;

		return SNew(SEverythingPicker)
			.WidthOverride(350.0f)
			.HeightOverride(300.0f)
			+ SEverythingPicker::Context()
			.Label(LOCTEXT("VerseObjectReferenceContext", "Reference"))
			[
				MakeModuleLevelReferenceContextView()
			]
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

		// Verse::entity (and its subclasses) reference other objects in the scene and support asset drag/drop, while any
		// other verse class references module-level verse constants, so the two get different widgets.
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
