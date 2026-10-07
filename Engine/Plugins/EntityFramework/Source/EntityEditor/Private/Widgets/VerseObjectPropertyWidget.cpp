// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseObjectPropertyWidget.h"

#include "AssetRegistry/AssetData.h"
#include "Columns/TedsPropertyNodeColumns.h"
#include "Component.h"
#include "Context/TedsPickerContextUtil.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "DetailLayoutBuilder.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Entity.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Framework/Application/SlateApplication.h"
#include "LevelEditor.h"
#include "PropertyEditorUtils.h"
#include "PropertyHandle.h"
#include "Queries/VersePropertyNodeQueries.h"
#include "SAssetDropTarget.h"
#include "SceneGraphEditorUtil.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "VersePickerContextUtil.h"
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
	// The verse object property UI is split in two so the picker can be reused wherever a verse object value has to be chosen:
	// - SVerseObjectPropertyWidget is the property editor cell: a combo button showing the current value, plus asset drag/drop for entities.
	// - SVerseEntityPicker / SVerseClassPicker are the picker shown in that combo button's menu, registered for the "PropertyEditor.ValuePicker"
	//   purpose. 
	//   The optional property widget shows the same picker to set an optional of a verse object.
	
	// SVerseObjectPropertyWidgetBase is the base class for all verse object property widgets, it holds the data for the object property row in TEDS 
	// alongside some accessors and checks.
	class SVerseObjectPropertyWidgetBase : public SCompoundWidget
	{
	protected:
		
		void CommonConstruct(ICoreProvider* InDataStorage, RowHandle InTargetRow, RowHandle InWidgetRow);

		// Read the property handle / verse class from their columns on demand (never cached).
		TSharedPtr<IPropertyHandle> GetPropertyHandle() const;
		UVerseClass* GetVerseClass() const;

		// Resolve the scope row captured at construction time (via the WidgetScopeRelation on the widget row).
		RowHandle GetConstructionScope() const;

		// True if Object is non-null and its class derives from the column's verse class.
		bool IsObjectCompatible(const UObject* Object) const;

		// Write the picked object back through the property handle. Works for optionals of verse objects too, which it sets.
		void WriteObjectValue(UObject* Object) const;

		ICoreProvider* DataStorage = nullptr;
		RowHandle TargetRow = InvalidRowHandle;
		RowHandle WidgetRow = InvalidRowHandle;
	};

	// Shared base for the verse object value pickers. 
	// Both variants surface the same two picker contexts - a "Reference" view over existing objects and an "Instance" view over constructible types 
	// But they source the Reference view differently, so MakeReferenceContextView() is left pure virtual.
	// SVerseEntityPicker lists object rows contained by the current scope's root entity; SVerseClassPicker lists module-level verse constants.
	class SVerseObjectPickerBase : public SVerseObjectPropertyWidgetBase
	{
	protected:
		
		// Builds the everything picker with the Reference and Instance contexts.
		TSharedRef<SWidget> BuildPicker();

		virtual TSharedRef<SWidget> MakeReferenceContextView() = 0;

		// Builds the instance (type list) picker context, shown by both variants.
		TSharedRef<SWidget> MakeInstanceContextView();

		// The row the Verse picker contexts resolve the editing scope against, so that editing an entity in place lands
		// on the scope the entity actually belongs to rather than on the last pushed scope.
		// In the case of multi select we simply use the first owning entity, since you aren't allowed to select entities across different scopes in
		// the same context. This may need adjustment in the future.
		RowHandle GetScopeQueryRow() const;

		// The rows of the entities that (transitively) owns the property being edited.
		// Needed to resolve the editing scope while editing an entity in place and to prevent self-referencing.
		FRowHandleArray GetOwningObjectRows() const;

		// Instance picker selection handler (shared by both variants).
		void OnInstanceSelected(RowHandle Row, ESelectInfo::Type SelectInfo);

		// Reference picker selection handler (shared by both variants).
		void OnReferenceSelected(RowHandle Row, ESelectInfo::Type SelectInfo);

		// Resolve the object to assign from a picked row.
		UObject* GetObjectFromRow(RowHandle Row) const;

		// Create a new instance of the picked type for each object being edited, in the order of the property handle's outer objects,
		// since each instance has to be outered to the object that owns it. Returns an empty array on failure.
		TArray<const UObject*> InstantiateObjectsFromTypeRow(RowHandle TypeRow) const;

		// Write the picked object(s) back through the property handle and close the menu hosting this picker.
		void SetObjectValue(UObject* Object);
		void SetObjectValuePerObject(TConstArrayView<const UObject*> Objects);
	};

	// Picker for verse::entity (or subclass) values: the "Reference" view lists existing objects contained by the current scope's root entity.
	class SVerseEntityPicker : public SVerseObjectPickerBase
	{
	public:
		SLATE_BEGIN_ARGS(SVerseEntityPicker) {}
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, TargetRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	protected:
		// Builds the existing-object "Reference" picker context: every object row under the current scope's root
		// entity whose object derives from the property's verse class.
		virtual TSharedRef<SWidget> MakeReferenceContextView() override;

		TWeakPtr<FEditorModeTools> GetPickerModeTools() const;
	};

	// Picker for non-entity verse-class values: the "Reference" view lists module-level verse constants, since
	// those are the existing instances of such a class that can be referenced.
	class SVerseClassPicker : public SVerseObjectPickerBase
	{
	public:
		SLATE_BEGIN_ARGS(SVerseClassPicker) {}
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, TargetRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		virtual TSharedRef<SWidget> MakeReferenceContextView() override;
	};

	// Property editor cell for verse object properties. This displays a combo box with a dropdown that contains one of the actual picker widgets.
	// Entity properties also accept a compatible existing object via drag/drop.
	class SVerseObjectPropertyWidget : public SVerseObjectPropertyWidgetBase
	{
	public:
		SLATE_BEGIN_ARGS(SVerseObjectPropertyWidget) {}
			SLATE_ARGUMENT(ICoreProvider*, DataStorage)
			SLATE_ARGUMENT(RowHandle, TargetRow)
			SLATE_ARGUMENT(RowHandle, WidgetRow)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		// Builds the value picker for the combo button's menu through the "PropertyEditor.ValuePicker" purpose.
		TSharedRef<SWidget> OnGetMenuContent();
		void OnMenuOpenChanged(bool bOpen);

		FText GetPropertyValueName() const;
		FText GetPropertyValueName_Tooltip() const;

		// Asset drag/drop onto the combo button (assign an existing object that derives from the verse class).
		bool OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const;
		void OnAssetDropped(const FDragDropEvent& DragDropEvent, TArrayView<FAssetData> InAssets);

		TSharedPtr<SComboButton> ComboButton;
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

	bool SVerseObjectPropertyWidgetBase::IsObjectCompatible(const UObject* Object) const
	{
		UVerseClass* VerseClass = GetVerseClass();
		return Object != nullptr && VerseClass != nullptr && Object->IsA(VerseClass);
	}

	void SVerseObjectPropertyWidgetBase::WriteObjectValue(UObject* Object) const
	{
		if (Object)
		{
			if (TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle())
			{
				// Set using formatted string to avoid the EditInlineNew check in FPropertyHandleObject::SetValue
				PropertyHandle->SetValueFromFormattedString(PropertyEditorUtils::FormatObjectValue(*PropertyHandle, Object));
			}
		}
	}

	//
	// SVerseObjectPickerBase
	//

	TSharedRef<SWidget> SVerseObjectPickerBase::BuildPicker()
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

	TSharedRef<SWidget> SVerseObjectPickerBase::MakeInstanceContextView()
	{
		using namespace UE::Editor::DataStorage::Picker;

		return SNew(SVerseTypeListContextView)
			.ScopeRow(GetConstructionScope())
			.ScopeQueryRow(GetScopeQueryRow())
			.BaseType(GetVerseClass())
			.SearchingEnabled(true)
			.OnSelectionChanged(FOnSelectionChanged::CreateSP(this, &SVerseObjectPickerBase::OnInstanceSelected));
	}

	RowHandle SVerseObjectPickerBase::GetScopeQueryRow() const
	{
		FRowHandleArray OwningObjectRows = GetOwningObjectRows();
		return OwningObjectRows.IsEmpty() ? InvalidRowHandle : OwningObjectRows.GetRows()[0];
	}

	FRowHandleArray SVerseObjectPickerBase::GetOwningObjectRows() const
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

	void SVerseObjectPickerBase::OnInstanceSelected(RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
	{
		SetObjectValuePerObject(InstantiateObjectsFromTypeRow(Row));
	}

	void SVerseObjectPickerBase::OnReferenceSelected(RowHandle Row, ESelectInfo::Type /*SelectInfo*/)
	{
		SetObjectValue(GetObjectFromRow(Row));
	}

	UObject* SVerseObjectPickerBase::GetObjectFromRow(RowHandle Row) const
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

	TArray<const UObject*> SVerseObjectPickerBase::InstantiateObjectsFromTypeRow(RowHandle TypeRow) const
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
		UVerseClass* VerseClass = GetVerseClass();
		if (!Type || !VerseClass || !Type->IsChildOf(VerseClass))
		{
			return NewObjects;
		}

		// The instance view already hides types that can't be default constructed; re-check defensively.
		if (!ensureMsgf(SceneGraphEditorUtil::IsVerseClassConstructible(Type), TEXT("Expected picked type to be default constructible")))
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
			const FName NewObjectName = MakeUniversallyUniqueObjectName(PropertyOuter, Type->GetFName());

			EObjectFlags Flags = RF_Transactional | PropertyOuter->GetMaskedFlags(RF_PropagateToSubObjects);
			if (PropertyOuter->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
			{
				Flags |= RF_ArchetypeObject;
			}

			NewObjects.Add(NewObject<UObject>(PropertyOuter, Type, NewObjectName, Flags));
		}

		return NewObjects;
	}

	void SVerseObjectPickerBase::SetObjectValue(UObject* Object)
	{
		WriteObjectValue(Object);

		// This picker doesn't own the menu it's shown in, so dismiss whichever menu contains it
		FSlateApplication::Get().DismissMenuByWidget(AsShared());
	}

	void SVerseObjectPickerBase::SetObjectValuePerObject(TConstArrayView<const UObject*> Objects)
	{
		if (!Objects.IsEmpty())
		{
			if (TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle())
			{
				TArray<FString> PerObjectValues;
				PerObjectValues.Reserve(Objects.Num());
				for (const UObject* Object : Objects)
				{
					PerObjectValues.Add(PropertyEditorUtils::FormatObjectValue(*PropertyHandle, Object));
				}
				PropertyHandle->SetPerObjectValues(PerObjectValues);
			}
		}

		FSlateApplication::Get().DismissMenuByWidget(AsShared());
	}

	//
	// SVerseEntityPicker
	//

	void SVerseEntityPicker::Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		ChildSlot
		[
			BuildPicker()
		];
	}

	TSharedRef<SWidget> SVerseEntityPicker::MakeReferenceContextView()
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

		// SVerseObjectReferenceContextView appends the access-specifier filter for the current scope on top of the stack.
		return SNew(SVerseObjectReferenceContextView)
			.ScopeRow(ScopeRow)
			.ScopeQueryRow(QueryRow)
			.QueryStack(ObjectFilterNode)
			.HierarchyHandle(ObjectHierarchy)
			.SearchingEnabled(true)
			.ShowViewportPicker(true)
			.PickerModeTools(GetPickerModeTools())
			.OnSelectionChanged(FOnSelectionChanged::CreateSP(this,
				&SVerseEntityPicker::OnReferenceSelected));
	}

	TWeakPtr<FEditorModeTools> SVerseEntityPicker::GetPickerModeTools() const
	{
		if (const FEditorModeToolsScope* ModeToolsScope = DataStorage->GetScopeData<FEditorModeToolsScope>(GetConstructionScope()))
		{
			return ModeToolsScope->ModeTools;
		}
		return nullptr;
	}

	//
	// SVerseClassPicker
	//

	void SVerseClassPicker::Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		ChildSlot
		[
			BuildPicker()
		];
	}

	TSharedRef<SWidget> SVerseClassPicker::MakeReferenceContextView()
	{
		using namespace UE::Editor::DataStorage::Queries;
		using namespace UE::Editor::DataStorage::Picker;

		UVerseClass* VerseClass = GetVerseClass();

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

		return SNew(SVerseObjectReferenceContextView)
			.ScopeRow(GetConstructionScope())
			.ScopeQueryRow(GetScopeQueryRow())
			.QueryStack(InstanceFilterNode)
			.HierarchyHandle(DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
			.SearchingEnabled(true)
			.OnSelectionChanged(FOnSelectionChanged::CreateSP(this,
				&SVerseClassPicker::OnReferenceSelected));
	}

	//
	// SVerseObjectPropertyWidget
	//

	void SVerseObjectPropertyWidget::Construct(const FArguments& InArgs)
	{
		CommonConstruct(InArgs._DataStorage, InArgs._TargetRow, InArgs._WidgetRow);

		TSharedRef<SWidget> ComboButtonWidget = SAssignNew(ComboButton, SComboButton)
			.OnGetMenuContent(this, &SVerseObjectPropertyWidget::OnGetMenuContent)
			.OnMenuOpenChanged(this, &SVerseObjectPropertyWidget::OnMenuOpenChanged)
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(this, &SVerseObjectPropertyWidget::GetPropertyValueName)
					.ToolTipText(this, &SVerseObjectPropertyWidget::GetPropertyValueName_Tooltip)
				]
			];

		// Verse::entity (and its subclasses) reference other objects in the scene and support asset drag/drop
		UVerseClass* VerseClass = GetVerseClass();
		if (VerseClass && VerseClass->IsChildOf(verse::entity::StaticClass()))
		{
			ChildSlot
			[
				SNew(SAssetDropTarget)
				.OnAreAssetsAcceptableForDropWithReason(this, &SVerseObjectPropertyWidget::OnAssetDraggedOver)
				.OnAssetsDropped(this, &SVerseObjectPropertyWidget::OnAssetDropped)
				[
					ComboButtonWidget
				]
			];
		}
		else
		{
			ChildSlot
			[
				ComboButtonWidget
			];
		}
	}

	TSharedRef<SWidget> SVerseObjectPropertyWidget::OnGetMenuContent()
	{
		IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		TSharedPtr<IPropertyHandle> PropertyHandle = GetPropertyHandle();
		if (!StorageUi || !PropertyHandle.IsValid())
		{
			return SNullWidget::NullWidget;
		}

		// Create whichever picker widget best matches our property row for the "PropertyEditor.ValuePicker" purpose. For verse object properties,
		// this is either the entity picker or the verse object picker referenced above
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

	void SVerseObjectPropertyWidget::OnMenuOpenChanged(bool bOpen)
	{
		if (!bOpen && ComboButton.IsValid())
		{
			ComboButton->SetMenuContent(SNullWidget::NullWidget);
		}
	}

	FText SVerseObjectPropertyWidget::GetPropertyValueName() const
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

	FText SVerseObjectPropertyWidget::GetPropertyValueName_Tooltip() const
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

	bool SVerseObjectPropertyWidget::OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const
	{
		if (!InAssets.IsEmpty() && IsObjectCompatible(InAssets[0].GetAsset()))
		{
			return true;
		}

		OutReason = LOCTEXT("IncompatibleAsset", "The dropped asset is not compatible with this verse object property.");
		return false;
	}

	void SVerseObjectPropertyWidget::OnAssetDropped(const FDragDropEvent& /*DragDropEvent*/, TArrayView<FAssetData> InAssets)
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
}

void UVerseObjectPropertyWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const RowHandle CellPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "Cell", NAME_None).GeneratePurposeID());
	const RowHandle ValuePickerPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("PropertyEditor", "ValuePicker", NAME_None).GeneratePurposeID());

	// The property widget is registered for the property editor cell, it displays a combo box with a dropdown menu. The contents of that menu
	// are populated by the "ValuePicker" widget below
	DataStorageUi.RegisterWidgetFactory<FVerseObjectPropertyWidgetConstructor>(CellPurpose, TColumn<FEditorDataStoragePropertyVerseClassColumn>());

	// The "ValuePicker" widget - this is the raw everything picker widget. Registered separately so it can be re-used by optional properties.
	DataStorageUi.RegisterWidgetFactory<FVerseObjectValuePickerConstructor>(ValuePickerPurpose, TColumn<FEditorDataStoragePropertyVerseClassColumn>());

	// Tagged properties can also qualify for widgets matching on other columns.
	DataStorageUi.RegisterWidgetFactory<FVerseObjectPropertyWidgetConstructor>(CellPurpose,
		TColumn<FEditorDataStoragePropertyNameColumn>() && TColumn<FEditorDataStoragePropertyVerseClassColumn>()
		&& (TColumn<FVerseEntityPropertyTag>() || TColumn<FVerseComponentBasePropertyTag>()));
	DataStorageUi.RegisterWidgetFactory<FVerseObjectValuePickerConstructor>(ValuePickerPurpose,
		TColumn<FEditorDataStoragePropertyNameColumn>() && TColumn<FEditorDataStoragePropertyVerseClassColumn>()
		&& (TColumn<FVerseEntityPropertyTag>() || TColumn<FVerseComponentBasePropertyTag>()));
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
		// so the widget can resolve it later and hand it to the value picker it builds when its menu opens.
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

		return SNew(Private::SVerseObjectPropertyWidget)
			.DataStorage(DataStorage)
			.TargetRow(TargetRow)
			.WidgetRow(WidgetRow);
	}

	return SNullWidget::NullWidget;
}

FVerseObjectValuePickerConstructor::FVerseObjectValuePickerConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseObjectValuePickerConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage)
	{
		// The widget hosting the picker hands over its construction scope, since pickers are usually built after the scope has been popped.
		// Fall back to the current scope for hosts that don't.
		if (DataStorage->IsRowAvailable(WidgetRow))
		{
			const RelationTypeHandle ScopeRelation = DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName);
			const RowHandle ScopeRow = Scope::GetCurrentScope();
			if (!DataStorage->IsRowAvailable(DataStorage->GetRelationObject(ScopeRelation, WidgetRow)) && DataStorage->IsRowAvailable(ScopeRow))
			{
				DataStorage->CreateRelation(ScopeRelation, WidgetRow, ScopeRow);
			}
		}

		// Verse::entity (and its subclasses) reference other objects in the scene, while any other verse class references module-level
		// verse constants, so the two get different pickers.
		UVerseClass* VerseClass = nullptr;
		if (const FPropertyVerseClassColumn* Column = DataStorage->GetColumn<FPropertyVerseClassColumn>(TargetRow))
		{
			VerseClass = Column->VerseClass.Get();
		}

		if (VerseClass && VerseClass->IsChildOf(verse::entity::StaticClass()))
		{
			return SNew(Private::SVerseEntityPicker)
				.DataStorage(DataStorage)
				.TargetRow(TargetRow)
				.WidgetRow(WidgetRow);
		}
		else
		{
			return SNew(Private::SVerseClassPicker)
				.DataStorage(DataStorage)
				.TargetRow(TargetRow)
				.WidgetRow(WidgetRow);
		}
	}

	return SNullWidget::NullWidget;
}

#undef LOCTEXT_NAMESPACE
