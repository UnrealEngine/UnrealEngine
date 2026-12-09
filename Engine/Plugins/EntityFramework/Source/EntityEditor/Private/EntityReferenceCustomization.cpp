// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityReferenceCustomization.h"

#include "DataStorage/Features.h"
#include "EntityNameHelpers.h"
#include "EntityProxyActor.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "LevelEntity.h"
#include "SceneGraphEditorUtil.h"
#include "SimulationEntity.h"
#include "VersePickerContextUtil.h"
#include "VerseVM/VVMNames.h"

#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"

#include "Context/TedsPickerContextUtil.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "SAssetDropTarget.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SPropertyMenuTedsRowPicker.h"
#include "Widgets/SEverythingPicker.h"

#define LOCTEXT_NAMESPACE "EntityReferenceCustomization"

TSharedRef<IPropertyTypeCustomization> FEntityReferenceCustomization::MakeInstance()
{
	return MakeShareable(new FEntityReferenceCustomization);
}

void FEntityReferenceCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	EntityReferencePropertyHandle = PropertyHandle;

	// Cache the EditorDataStorage for quick access to entities from RowHandles
	using namespace UE::Editor::DataStorage;

	EditorDataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!ensure(EditorDataStorage))
	{
		return;
	}

	if (EntityReferencePropertyHandle.IsValid())
	{
		TArray<UObject*> PropertyOuters;
		EntityReferencePropertyHandle->GetOuterObjects(PropertyOuters);

		// We will only operate on selections with one outer
		// simplifies grabbing the parent object for entity instantiation
		if (PropertyOuters.Num() != 1)
		{
			return;
		}

		HeaderRow
		.NameContent()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.FillWidth(1)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(this, &FEntityReferenceCustomization::GetPropertyName)
			]
		]
		.ValueContent()
		[
			CreateEntityValueContent()
		];
	}
}

void FEntityReferenceCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> /*StructPropertyHandle*/, IDetailChildrenBuilder& /*StructBuilder*/, IPropertyTypeCustomizationUtils& /*StructCustomizationUtils*/)
{
	// No Child Properties to display at this time
}

TSharedRef<SWidget> FEntityReferenceCustomization::CreateEntityValueContent()
{
	EntityComboButton = SNew(SComboButton)
		.OnGetMenuContent(this, &FEntityReferenceCustomization::OnGetMenuContent)
		.OnMenuOpenChanged(this, &FEntityReferenceCustomization::OnMenuOpenChanged)
		.ButtonContent()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.FillWidth(1)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(this, &FEntityReferenceCustomization::GetPropertyValueName)
				.ToolTipText(this, &FEntityReferenceCustomization::GetPropertyValueName_Tooltip)
			]
		];

	TSharedPtr<SHorizontalBox> ValueContentBox = SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.Padding(0)
		.VAlign(VAlign_Center)
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoHeight()
			[
				EntityComboButton.ToSharedRef()
			]
		];

	return SNew(SAssetDropTarget)
		.OnAreAssetsAcceptableForDropWithReason(this, &FEntityReferenceCustomization::OnAssetDraggedOver)
		.OnAssetsDropped(this, &FEntityReferenceCustomization::OnAssetDropped)
		[
			ValueContentBox.ToSharedRef()
		];
}

TSharedRef<SWidget> FEntityReferenceCustomization::OnGetMenuContent()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::Picker;

	static const auto TEDSPickerEnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.PickerEnabled"));

	bool bTEDSPickerEnabled = false;
	if (TEDSPickerEnabledCVar)
	{
		bTEDSPickerEnabled = TEDSPickerEnabledCVar->GetBool();
	}

	if (bTEDSPickerEnabled)
	{
		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (ensureMsgf(DataStorage, TEXT("Cannot use the TEDS Picker without TEDS initialized")))
		{
			const RowHandle ScopeRow = Scope::GetCurrentScope();

			return SNew(SEverythingPicker)
			.WidthOverride(350.0f)
			.HeightOverride(300.0f)
			+ SEverythingPicker::Context()
			.Label(LOCTEXT("EntityReferenceContext", "Reference"))
			.ToolTip(LOCTEXT("EntityReferenceContextToolTip", "Reference any existing object in the scene"))
			[
				SNew(SVerseObjectReferenceContextView)
				.ScopeRow(ScopeRow)
				.Query(Select().Where().All<FEntityTag>().Compile())
				.HierarchyHandle(DataStorage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
				.OnSelectionChanged(FOnSelectionChanged::CreateLambda([this](const RowHandle Row, ESelectInfo::Type SelectInfo) -> void
					{
						SetEntityReference(GetEntityFromTypedElementRowHandle(Row));
					}))
				.SearchingEnabled(true)
			]
			+ SEverythingPicker::Context()
			.Label(LOCTEXT("EntityReferenceContextInstance", "Create"))
			.ToolTip(LOCTEXT("EntityReferenceContextInstanceToolTip", "Create a new object to use"))
			[
				SNew(SVerseTypeListContextView)
					.ScopeRow(ScopeRow)
					.Query(Select().Where().All<FClassTypeInfoTag>().Compile())
					.BaseType(verse::entity::StaticClass())
					.OnSelectionChanged(FOnSelectionChanged::CreateLambda([this](const RowHandle Row, ESelectInfo::Type SelectInfo) -> void
						{
							SetEntityReference(InstantiateEntityFromTypeDataElementRowHandle(Row));
						}))
					.SearchingEnabled(true)
			];
		}
	}

	return 
		SNew(SPropertyMenuTedsRowPicker)
		.AllowClear(false) // We don't support null Entity references at this time
		.QueryFilter(Select().Where().All<FEntityTag>().Compile()) // TEDS query to show all entities
		.ElementFilter(FOnShouldFilterTedsRow::CreateLambda([&](const RowHandle Row) -> bool // ElementFilter
		{
			FText OutReason;
			return OnFilterEntityWithReason(GetEntityFromTypedElementRowHandle(Row), OutReason);
		}))
		.InteractiveFilter(FOnShouldInteractTedsRow::CreateLambda([&](const RowHandle Row) -> bool // InteractiveFilter
		{
			FText OutReason;
			return IsEntityInteractableWithReason(GetEntityFromTypedElementRowHandle(Row), OutReason);
		}))
		.OnSet(FOnTedsRowSelected::CreateLambda([&](const RowHandle Row) -> void // OnSet
		{
			SetEntityReference(GetEntityFromTypedElementRowHandle(Row));
		}));
}

void FEntityReferenceCustomization::OnMenuOpenChanged(bool bOpen)
{
	if (!bOpen)
	{
		EntityComboButton->SetMenuContent(SNullWidget::NullWidget);
	}
}

FText FEntityReferenceCustomization::GetPropertyName() const
{
	return FText::AsCultureInvariant(EntityReferencePropertyHandle->GetPropertyDisplayName());
}

FText FEntityReferenceCustomization::GetPropertyValueName() const
{
	UObject* EntityObject;
	FPropertyAccess::Result Result = EntityReferencePropertyHandle->GetValue(EntityObject);

	FText Name = LOCTEXT("None", "None");
	if (Result == FPropertyAccess::Success)
	{
		if (EntityObject)
		{
			Name = FText::AsCultureInvariant(Verse::Names::UEPropToVerseName(EntityObject->GetFName()));
		}
	}
	return Name;
}

FText FEntityReferenceCustomization::GetPropertyValueName_Tooltip() const
{
	UObject* EntityObject;
	FPropertyAccess::Result Result = EntityReferencePropertyHandle->GetValue(EntityObject);

	FText ToolTip = LOCTEXT("None", "None");
	if (Result == FPropertyAccess::Success)
	{
		if (EntityObject)
		{
			// Use the reference path as the tooltip
			FString EntityObjectPath;
			EntityObject->GetPathName(nullptr, EntityObjectPath);
			ToolTip = FText::AsCultureInvariant(EntityObjectPath);
		}
	}
	return ToolTip;
}

bool FEntityReferenceCustomization::OnFilterEntityWithReason(const verse::entity* InEntity, FText& OutReason) const
{
	if (InEntity)
	{
		UWorld* OwningWorld = GetOwningWorldFromHandle();
		if (OwningWorld)
		{
			// Filter out Entities in unrelated worlds
			if (InEntity->GetWorld() != OwningWorld)
			{
				OutReason = FText(LOCTEXT("CannotReferenceDifferentWorld", "Entity reference property cannot reference an entity owned by a different world"));
				return false;
			}

			// Filter out the LevelEntity and SimulationEntity.
			if (InEntity->IsA<verse::simulation_entity>() || InEntity->IsA<verse::level_entity>())
			{
				OutReason = FText(LOCTEXT("CannotReferenceSimulationOrLevel", "Entity reference property cannot reference simulation or level entities"));
				return false;
			}
			return true;
		}
	}
	return false;
}

bool FEntityReferenceCustomization::IsEntityInteractableWithReason(const verse::entity* InEntity, FText& OutReason) const
{
	if (InEntity)
	{
		verse::component* OwningComponent = GetOwningComponentFromHandle();
		if (OwningComponent)
		{
			verse::entity* OwningEntity = OwningComponent->GetEntity();

			// Filter out self
			if (!bAllowSelfReferencing && (InEntity == OwningEntity))
			{
				OutReason = FText(LOCTEXT("CannotReferenceSelf", "Entity reference property cannot reference its owning entity."));
				return false;
			}
		}
		return true;
	}
	return false;
}

verse::component* FEntityReferenceCustomization::GetOwningComponentFromHandle() const
{
	if (EntityReferencePropertyHandle->GetNumOuterObjects() == 1)
	{
		TArray<UObject*> OuterOwningObjects;
		EntityReferencePropertyHandle->GetOuterObjects(OuterOwningObjects);
		UObject* OwningObject = OuterOwningObjects[0];

		verse::component* OwningComponent = Cast<verse::component>(OwningObject);
		if (!OwningComponent)
		{
			OwningComponent = OwningObject ? OwningObject->GetTypedOuter<verse::component>() : nullptr;
		}
		return OwningComponent;
	}
	return nullptr;
}

UWorld* FEntityReferenceCustomization::GetOwningWorldFromHandle() const
{
	if (EntityReferencePropertyHandle->GetNumOuterObjects() == 1)
	{
		TArray<UObject*> OuterOwningObjects;
		EntityReferencePropertyHandle->GetOuterObjects(OuterOwningObjects);
		UObject* OwningObject = OuterOwningObjects[0];

		verse::component* OwningComponent = Cast<verse::component>(OwningObject);
		if (!OwningComponent)
		{
			OwningComponent = OwningObject ? OwningObject->GetTypedOuter<verse::component>() : nullptr;
		}

		if (OwningComponent)
		{
			return OwningComponent->GetWorld();
		}

		AActor* OwningActor = Cast<AActor>(OwningObject);
		if (!OwningActor)
		{
			OwningActor = OwningObject ? OwningObject->GetTypedOuter<AActor>() : nullptr;
		}
		
		if (OwningActor)
		{
			return OwningActor->GetWorld();
		}
	}
	return nullptr;
}

bool FEntityReferenceCustomization::OnAssetDraggedOver(TArrayView<FAssetData> InAssets, FText& OutReason) const
{
	if (InAssets.IsEmpty())
	{
		return false;
	}

	UObject* AssetObject = InAssets[0].GetAsset();
	if (AssetObject)
	{
		if (verse::entity* InEntity = Cast<verse::entity>(AssetObject))
		{
			return OnFilterEntityWithReason(InEntity, OutReason) && IsEntityInteractableWithReason(InEntity, OutReason);
		}
		if (AEntityProxyActor* EntityProxy = Cast<AEntityProxyActor>(AssetObject))
		{
			verse::entity* ProxiedEntity = EntityProxy->GetEntity();
			return OnFilterEntityWithReason(ProxiedEntity, OutReason) && IsEntityInteractableWithReason(ProxiedEntity, OutReason);
		}
	}

	OutReason = FText(LOCTEXT("MustBeEntity", "Entity reference property can only accept entities"));
	return false;
}

void FEntityReferenceCustomization::OnAssetDropped(const FDragDropEvent&, TArrayView<FAssetData> InAssets)
{
	if (InAssets.IsEmpty())
	{
		return;
	}

	UObject* AssetObject = InAssets[0].GetAsset();
	if (verse::entity* Entity = Cast<verse::entity>(AssetObject))
	{
		SetEntityReference(Entity);
	}
	if (AEntityProxyActor* EntityProxy = Cast<AEntityProxyActor>(AssetObject))
	{
		SetEntityReference(EntityProxy->GetEntity());
	}
}

void FEntityReferenceCustomization::SetEntityReference(verse::entity* Entity)
{
	if (EntityComboButton.IsValid())
	{
		EntityComboButton->SetIsOpen(false);
	}

	if (!Entity)
	{
		return;
	}

	// Set using formatted string to avoid `!PropertyNode->HasNodeFlags(EPropertyNodeFlags::EditInlineNew)` 
	// check in `FPropertyHandleObject::SetValue`... this check is there as this property handle would normally 
	// have a `SPropertyEditorEditInline` UI for objects/interfaces and not call the handle to set a value as we do here.
	EntityReferencePropertyHandle->SetValueFromFormattedString(Entity->GetPathName());
}

verse::entity* FEntityReferenceCustomization::GetEntityFromTypedElementRowHandle(UE::Editor::DataStorage::RowHandle RowHandle)
{
	return UE::SceneGraphEditorUtil::GetEntityFromTEDSRowHandle(EditorDataStorage, RowHandle);
}

verse::entity* FEntityReferenceCustomization::InstantiateEntityFromTypeDataElementRowHandle(UE::Editor::DataStorage::RowHandle RowHandle) const
{
	const FTypedElementClassTypeInfoColumn* TypeInfoColumn = EditorDataStorage->GetColumn<FTypedElementClassTypeInfoColumn>(RowHandle);

	if (!TypeInfoColumn)
	{
		checkf(false, TEXT("Type column info missing from entity class row. Unable to instantiate new entity"));
		return nullptr;
	}

	const UClass* EntityType = TypeInfoColumn->TypeInfo.Get();

	if (!EntityType || !EntityType->IsChildOf(verse::entity::StaticClass()))
	{
		checkf(false, TEXT("Selected type info is not an entity type. Unable to instantiate new entity"));
		return nullptr;
	}

	TArray<UObject*> PropertyOuters;
	EntityReferencePropertyHandle->GetOuterObjects(PropertyOuters);

	// We will only operate on selections with one outer
	// simplifies grabbing the parent object for entity instantiation
	if (PropertyOuters.Num() != 1)
	{
		checkf(false, TEXT("Selected entity property has more than one outer. Unable to instantiate new entity"));
		return nullptr;
	}

	UObject* PropertyOuter = PropertyOuters[0];

	const UClass* EntityClass = EntityType ? EntityType : verse::entity::StaticClass();
	// Named after the class, made a legal entity name as entity creation does elsewhere.
	const FName NewEntityName = MakeUniversallyUniqueObjectName(PropertyOuter, UE::EntityNameHelpers::MakeValidEntityName(EntityClass->GetFName()));

	verse::entity* NewEntity = NewObject<verse::entity>(PropertyOuter, EntityClass, NewEntityName, RF_Transactional);
	checkf(NewEntity, TEXT("Failed to create new entity during instantiation"));

	return NewEntity;
}

#undef LOCTEXT_NAMESPACE // "EntityReferenceCustomization"

