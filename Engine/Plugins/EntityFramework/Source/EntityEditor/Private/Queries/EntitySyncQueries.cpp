// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/EntitySyncQueries.h"

#include "Entity.h"
#include "EntityProxyActor.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Editor/UnrealEdEngine.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementOverrideColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Columns/TypedElementTransformColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Engine/Level.h"
#include "LevelEntity.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "SimulationEntity.h"
#include "MeshEntityComponent.h"
#include "SceneGraphEditorUtil.h"
#include "TedsAlerts.h"
#include "Templates/Casts.h"
#include "TransformEntityComponent.h"
#include "UnrealEdGlobals.h" // GUnrealEd
#include "Columns/TedsActorMobilityColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Placeholders/PlaceholderUtils.h"
#include "Subsystems/PropertyVisibilityOverrideSubsystem.h"
#include "UObject/PropertyStateTracking.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyBagRepository.h"
#include "VerseVM/VVMNames.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseFields/VerseFieldsColumns.h"
#include "VerseFields/VerseFieldsRelations.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntitySyncQueries)

#define LOCTEXT_NAMESPACE "EditorDataStorage"

namespace EntitySyncQueriesLocals
{
	AEntityProxyActor* GetProxyActor(verse::entity* Entity)
	{
		if (!Entity || !Entity->GetWorld())
		{
			return nullptr;
		}

		if (ALevelEntity* LevelEntity = ALevelEntity::GetLevelEntityActor(Entity))
		{
			return LevelEntity->GetEntityProxyFromEntity(Entity);
		}

		return nullptr;
	}

	// Helper for collecting the uninitialized count from a component
	uint32 GetNumberOfUninitializedProperties(verse::component* Component)
	{
		if (!Component)
		{
			return 0;
		}

		uint32 NumberOfUninitialized = 0;

		// Components contain cycles in their property references. Keep track of already visited properties
		TSet<const FProperty*> VisitedProperties;

		// Explicitly add our component's owning entity to our visited node early. As we'd just loop back to self via the Entity's components property
		static FName MangledEntityName = Verse::Names::VersePropToUEFName(TEXT("Entity"));
		const FProperty* EntityProperty = verse::component::StaticClass()->FindPropertyByName(MangledEntityName);
		VisitedProperties.Emplace(EntityProperty);


		// Use PropertyVisitor API to walk all properties in component
		Component->GetClass()->Visit(Component, [&VisitedProperties, &NumberOfUninitialized](const FPropertyVisitorContext& Context)->EPropertyVisitorControlFlow
		{
			const FPropertyVisitorPath& Path = Context.Path;
			const FPropertyVisitorData& Data = Context.Data;
			const FProperty* Property = Path.Top().Property;
			if (!Property || VisitedProperties.Contains(Property))
			{
				// Move onto the next property
				return EPropertyVisitorControlFlow::StepOver;
			}
			VisitedProperties.Emplace(Property);

			// Only track Editable properties (Edit) that could be in a state of being uninitialized (RequiredParm)
			if (!Property->HasAllPropertyFlags(CPF_Edit | CPF_RequiredParm))
			{
				return EPropertyVisitorControlFlow::StepInto;
			}

			const UStruct* ParentType = Path.Top().ParentStructType;
			if (!ParentType || !ParentType->IsChildOf<UObject>())
			{
				return EPropertyVisitorControlFlow::StepInto;
			}

			// We need the owning instance for FInitializedPropertyValueState
			UObject* ParentInstance = static_cast<UObject*>(Data.ParentStructData);

			bool bIsUninitialized = ParentInstance ? !UE::FInitializedPropertyValueState(ParentInstance).IsSet(Property) : false;

			if (bIsUninitialized)
			{
				NumberOfUninitialized++;
			}

			// Even if we didn't visit a verse type we want to step in to check for sub properties. We could be a container of verse types for example
			return EPropertyVisitorControlFlow::StepInto;
		});

		return NumberOfUninitialized;
	}
	
	// Helper to get the first viable parent for an actor in the editor
	const UObject* GetEditorParentForEntity(const verse::entity* InEntity)
	{
		// For the editor hierarchy, the order to check is Owning Entity -> Owning Level -> Owning World
		if (const verse::entity* ParentEntity = InEntity->GetParentNative())
		{
			return ParentEntity;
		}
		else if (const ULevel* ParentLevel = InEntity->GetLevel())
		{
			return ParentLevel;
		}
		else if (const UWorld* ParentWorld = InEntity->GetWorld())
		{
			return ParentWorld;
		}
		
		return nullptr;
	}

	bool ShouldHideBecauseEntityIsRoot(TNotNull<const verse::entity*> Entity)
	{
		return UE::SceneGraphUtil::IsTopRootEntityInWorld(Entity);
	}

	/* Returns true if the component should be hidden from editor UIs (Outliner, details panel hierarchy, etc.). Mirrors the class flag checks
	 * used in EntityDetails/EntityDetailsFilter and hides components whose owning entity is a simulation/level root. */
	bool ShouldHideComponentFromUI(TNotNull<const verse::component*> Component)
	{
		const UClass* Class = Component->GetClass();
		if (Class->HasAnyClassFlags(CLASS_Hidden) && !UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(Class))
		{
			return true;
		}

		return ShouldHideBecauseEntityIsRoot(Component->Entity);
	}

	static void UpdateIDOStatus(
		UE::Editor::DataStorage::Queries::IQueryContext& Context,
		UE::Editor::DataStorage::RowHandle EntityRow,
		TNotNull<verse::entity*> Entity)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Columns;

		static const FName LoosePropertiesAlertName("EntityLoosePropertiesAlert");
		static const FName HasPlaceholderAlertName("EntityHasPlaceholderAlert");

		UE::FPropertyBagRepository& PropertyBagRepository = UE::FPropertyBagRepository::Get();
		const bool bPlaceholderSupportEnabled = UE::FPropertyBagRepository::IsPropertyBagPlaceholderObjectSupportEnabled();
		bool bRequiresFixup = PropertyBagRepository.RequiresFixup(Entity);
		bool bHasPlaceholder = false;

		FForEachEntityComponentHelper::ForEachComponent(Entity,
			[&PropertyBagRepository, bPlaceholderSupportEnabled, &bRequiresFixup, &bHasPlaceholder](TNotNull<verse::component*> Component)
			{
				bRequiresFixup |= PropertyBagRepository.RequiresFixup(Component);
				bHasPlaceholder |= bPlaceholderSupportEnabled
					&& (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Component) || PlaceholderUtils::HasPlaceholderReferences(Component));
				return !bRequiresFixup || !bHasPlaceholder;
			});

		if (bRequiresFixup)
		{
			Context.AddColumns<FTypedElementLoosePropertyTag>(EntityRow);
			Alerts::AddAlert(Context, EntityRow, LoosePropertiesAlertName,
				LOCTEXT("EntityLoosePropertiesAlert",
					"This entity or its components have saved data that doesn't match its current properties.\n"
					"You may re-add those properties to your verse code to recover the lost data."),
				FAlertColumnType::Warning);
		}
		else
		{
			Context.RemoveColumns<FTypedElementLoosePropertyTag>(EntityRow);
			Alerts::RemoveAlert(Context, EntityRow, LoosePropertiesAlertName);
		}

		if (bHasPlaceholder)
		{
			constexpr uint8 DefaultAlertPriority = 127;
			Alerts::AddAlert(Context, EntityRow, HasPlaceholderAlertName,
				LOCTEXT("EntityHasPlaceholderAlert",
					"One or more of this entity's components or their subobjects is a placeholder.\n"
					"This is likely due to a Verse compilation error, or a renamed Verse class.\n"
					"You may delete the placeholders or fix your verse code to recover the unknown class."),
				FAlertColumnType::Error, DefaultAlertPriority, {}, UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		}
		else
		{
			Alerts::RemoveAlert(Context, EntityRow, HasPlaceholderAlertName);
		}
	}

	// Dirty every ancestor entity row: an ancestor re-evaluates the whole subtree with its own filter,
	// so a descendant change can flip an ancestor without flipping the rows in between. Caller must
	// .AccessesHierarchy + register the entity-row filter as its first .DependsOn().SubQuery(...).
	void MarkAncestorEntityRowsOverrideDirty(
		UE::Editor::DataStorage::Queries::IQueryContext& Context,
		UE::Editor::DataStorage::RowHandle Row)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Queries;

		RowHandle Current = Row;
		constexpr int32 MaxAncestorWalkDepth = 256; // Backstop against hierarchy cycles, not an expected depth.
		for (int32 Depth = 0; Depth < MaxAncestorWalkDepth; ++Depth)
		{
			const RowHandle ParentRow = Context.GetParentRow(Current);
			if (ParentRow == InvalidRowHandle)
			{
				return;
			}
			
			const FQueryResult Result = Context.RunSubquery(0 /*Entity Row Subquery*/, ParentRow, CreateSubqueryCallbackBinding(
				[](ISubqueryContext& SubContext, RowHandle TargetRow)
				{
					SubContext.AddColumns<FEntityOverrideAggregateDirtyTag>(TargetRow);
				}));
			if (Result.Count == 0)
			{
				return;
			}
			Current = ParentRow;
		}
		ensureMsgf(false, TEXT("MarkAncestorEntityRowsOverrideDirty aborted after %d levels - hierarchy cycle?"), MaxAncestorWalkDepth);
	}

	// Recompute a row's user-facing override column and, on an actual flip, dirty its ancestor entities. TColumn =
	// per-row override column, TObject = matching verse type. Shared by both processors below.
	template<typename TColumn, typename TObject>
	void RefreshUserFacingOverride(
		UE::Editor::DataStorage::Queries::IQueryContext& Context,
		UE::Editor::DataStorage::ICoreProvider& Storage,
		FOverridableManager& OverridableManager,
		UE::Editor::DataStorage::RowHandle Row,
		UObject* Object)
	{
		// No column == "NoOverrides" for the icon. Capture the prior state before we overwrite it so we can
		// detect a genuine flip and only then propagate.
		const TColumn* Existing = Storage.GetColumn<TColumn>(Row);
		const EOverriddenState OldState = Existing ? Existing->UserFacingOverriddenState : EOverriddenState::NoOverrides;
		EOverriddenState NewState = EOverriddenState::NoOverrides;

		TObject* Typed = Cast<TObject>(Object);
		if (Typed && OverridableManager.IsEnabled(Typed))
		{
			NewState = UE::SceneGraphEditorUtil::GetUserFacingOverriddenState(Typed);
			Context.AddColumn(Row, TColumn{ .UserFacingOverriddenState = NewState });
		}
		else
		{
			// Also clears a stale column when the object is gone, so the state can't linger past its row.
			Context.RemoveColumns<TColumn>(Row);
		}

		if (NewState != OldState)
		{
			MarkAncestorEntityRowsOverrideDirty(Context, Row);
		}
	}
}

void UEntitySyncQueries::PreRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	DataStorage.OnUpdateCompleted().AddUObject(this, &UEntitySyncQueries::PostEditorDataStorageUpdate);
}

void UEntitySyncQueries::PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	DataStorage.OnUpdateCompleted().RemoveAll(this);
}

void UEntitySyncQueries::PostEditorDataStorageUpdate()
{
	using namespace UE::Editor::DataStorage;

	static FName AlertName = FName("UninitializedAlert_Entity");
	
	// Iterate children in the Entity->Component hierarchy (i.e all child components) and gather their uninit component count to add an alert
	// to the entity; sub-entities report through their own alert
	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		FHierarchyHandle HierarchyHandle = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);

		if (Storage->IsValidHierarchyHandle(HierarchyHandle))
		{
			EntitiesToUpdateAlerts.MakeUnique();

			for (RowHandle Row : EntitiesToUpdateAlerts.GetRows())
			{
				uint32 UninitPropertyCount = 0;

				Storage->IterateChildren(HierarchyHandle, Row,
					[&UninitPropertyCount](const ICoreProvider& Context, RowHandle Child)
					{
						if (const FUninitializedPropertiesColumn* Column = Context.GetColumn<FUninitializedPropertiesColumn>(Child))
						{
							UninitPropertyCount += Column->UninitializedPropertyCount;
						}
						return true;
					});

				if (UninitPropertyCount == 0)
				{
					Alerts::RemoveAlert(*Storage, Row, AlertName);
				}
				else
				{
					constexpr int32 DefaultAlertPriority = 127;
					Alerts::AddAlert(*Storage, Row, AlertName,
							FText::Format(LOCTEXT("EntityUninitializedAlert", "This Entity contains {0}|plural(one=property, other=properties) that require initialization"), FText::AsNumber(UninitPropertyCount)),
							Columns::FAlertColumnType::Error, DefaultAlertPriority, {}, UTedsEditorHierarchyFactory::EditorObjectHierarchyName); // This alert should bubble up the entity parent chain
				}
			}

			EntitiesToUpdateAlerts.Empty();
		}
		
	}
}

void UEntitySyncQueries::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatibility)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	
	{
		TableHandle Table = DataStorage.RegisterTable(
			TTypedElementColumnTypeList<
				FEntityTag,
				FTypedElementLabelColumn,
				FLevelColumn,
				FTypedElementLabelHashColumn,
				FVisibleInEditorColumn,
				FTedsActorMobilityColumn,
				FEntityArchetypeColumn
			>{},
			ALevelEntity::GetEntityDataStorageTableName(),
			FTableRegistrationOptions{ .SourceTable = DataStorage.FindTable("Editor_StandardUObjectTable") });

		DataStorageCompatibility.RegisterTypeTableAssociation(verse::entity::StaticClass(), Table);
	}

	{
		TableHandle Table = DataStorage.RegisterTable<FEntityComponentTag, FLevelColumn, FTypedElementLabelColumn, FTypedElementLabelHashColumn, FVisibleInEditorColumn>(
			"EntityComponentTable", FTableRegistrationOptions{ .SourceTable = DataStorage.FindTable("Editor_StandardUObjectTable") });

		DataStorageCompatibility.RegisterTypeTableAssociation(verse::component::StaticClass(), Table);
	}
}

void UEntitySyncQueries::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	SetupQueries_AddPrefabInfoIfApplicable(DataStorage);
	SetupQueries_AddEntityTagsIfApplicable(DataStorage);
	SetupQueries_SyncNameLabel(DataStorage);
	SetupQueries_SyncTypeInfoName(DataStorage);
	SetupQueries_SyncPrefabOverride(DataStorage);
	SetupQueries_SyncParentEntity(DataStorage);
	SetupQueries_SyncArchetype(DataStorage);
	SetupQueries_SyncParentComponent(DataStorage);
	SetupQueries_SyncUninitializedStatus(DataStorage);
	SetupQueries_SyncIDOStatus(DataStorage);
	SetupQueries_SyncEditorVisibility(DataStorage);
	SetupQueries_SyncLevel(DataStorage);
	SetupQueries_SyncWorldColumn(DataStorage);
	SetupQueries_SyncComponentHierarchy(DataStorage);
	SetupQueries_CleanupStalePendingVerseFields(DataStorage);
}

void UEntitySyncQueries::RegisterRegistrationFilters(UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatibility) const
{
	using namespace UE::Editor::DataStorage;
	DataStorageCompatibility.RegisterRegistrationFilter(
		[](const ICompatibilityProvider& Interface, const UObject* Object)
		{
			return !(
				Object->IsA<AEntityProxyActor>() ||
				Object->IsA<UEntityProxyActorComponent>() ||
				Object->IsA<UEntitySceneComponent>() ||
				Object->IsA<ALevelEntity>());
		});
}

void UEntitySyncQueries::RegisterDealiaser(UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatibility) const
{
	using namespace UE::Editor::DataStorage;
	DataStorageCompatibility.RegisterDealiaserCallback(
		[](const ICompatibilityProvider& Interface, const UObject* Object)
		{
			if (const AEntityProxyActor* ActorProxy = Cast<AEntityProxyActor>(Object))
			{
				return Interface.FindRowWithCompatibleObject(ActorProxy->GetEntity());
			}

			if (const UEntityProxyActorComponent* ComponentProxy = Cast<UEntityProxyActorComponent>(Object))
			{
				return Interface.FindRowWithCompatibleObject(ComponentProxy->GetEntityComponent());
			}

			return UE::Editor::DataStorage::InvalidRowHandle;
		});
}

void UEntitySyncQueries::SetupQueries_AddPrefabInfoIfApplicable(UE::Editor::DataStorage::ICoreProvider & DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::SceneGraphUtil;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Add prefab column to entity"),
			FObserver::OnAdd<FTypedElementClassTypeInfoColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementClassTypeInfoColumn& ObjectType)
			{
				if (const UClass* Prefab = ObjectType.TypeInfo.Get())
				{
					// TSubclassOf can't convert from const Class*.
					EPrefabType PrefabType = GetPrefabType(const_cast<UClass*>(Prefab));
					switch (PrefabType)
					{
					case EPrefabType::NotPrefab:
						break;
					case EPrefabType::BluePrint:
						Context.AddColumn(Row, FPrefabColumn{ .Prefab = Prefab, .Type = ECorePrefabType::Blueprint });
						break;
					case EPrefabType::Verse:
						Context.AddColumn(Row, FPrefabColumn{ .Prefab = Prefab, .Type = ECorePrefabType::Verse });
						break;
					default:
						checkf(false, TEXT("Unknown prefab type: %i"), static_cast<int32>(PrefabType));
						break;
					}
				}
			})
		.Where()
			.All<FEntityTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_AddEntityTagsIfApplicable(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Add simulation/level entity tag to entity"),
			FObserver::OnAdd<FTypedElementUObjectColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (const verse::entity* Entity = CastChecked<verse::entity>(ObjectColumn.Object.Get(), ECastCheckedType::NullAllowed))
				{
					if (Cast<verse::simulation_entity>(Entity))
					{
						Context.AddColumns<FSimulationEntityTag>(Row);
					}
					else if (Cast<verse::level_entity>(Entity))
					{
						Context.AddColumns<FLevelEntityTag>(Row);
					}

					if (EntitySyncQueriesLocals::ShouldHideBecauseEntityIsRoot(Entity))
					{
						Context.AddColumns<FHideRowFromUITag>(Row);
					}
				}
			})
		.Where()
			.All<FEntityTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Add hide row from UI tag to entity component if the parent entity is a simulation/level entity"),
			FObserver::OnAdd<FTypedElementUObjectColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (const verse::component* Component = CastChecked<verse::component>(ObjectColumn.Object.Get(), ECastCheckedType::NullAllowed))
				{
					if (Component->Entity.Get().IsInitialized())
					{
						// Hide if the component's class is marked hidden or the parent is a simulation/level root entity
						if (EntitySyncQueriesLocals::ShouldHideComponentFromUI(Component))
						{
							Context.AddColumns<FHideRowFromUITag>(Row);
						}
					}
				}
			})
		.Where()
			.All<FEntityComponentTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncNameLabel(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;

	struct FRenameEntityCommand
	{
		void operator()()
		{
			// Before renaming, update the FObjectValueMementoColumn on the Field row that owns this
			// entity (the VerseFieldValueOf Object).  Downstream, we want field adoption to work against
			// the new entity.  This is a side-effect of actually allowing users to rename entity objects which
			// is not technically allowed by verse - only fields can be named.
			FName SavedMemento;
			RowHandle FieldRow = InvalidRowHandle;
			if (DataStorage && UE::EntityEditor::VerseFields::IsEnabled())
			{
				// VerseFieldValueOf schema: Subject = value holder (entity), Object = Field row.
				// Walk from this entity's TEDS row to find its unique Field row.
				const RelationTypeHandle FieldValueOf = DataStorage->FindRelationType(
					UE::EntityEditor::VerseFields::VerseFieldValueOfRelationName);
				if (FieldValueOf != InvalidRelationTypeHandle)
				{
					DataStorage->ForEachRelationObject(FieldValueOf, Row,
						[&FieldRow](RowHandle FR)
						{
							FieldRow = FR; // unique: one Field row per entity
						});
				}

				if (!ensureMsgf(FieldRow != InvalidRowHandle,
					TEXT("FRenameEntityCommand: entity %s has no VerseFieldValueOf Field row; memento not updated"),
					*Entity->GetPathName()))
				{
					// Concerning case: entity has no owning Field row (feature on but row absent).
					// Fall through to RenameEntity without rewriting memento.
				}
				else if (FObjectValueMementoColumn* Memento = DataStorage->GetColumn<FObjectValueMementoColumn>(FieldRow))
				{
					SavedMemento = Memento->ObjectValueMemento;
					Memento->ObjectValueMemento = FName(*NewLabel); // NewLabel already mangled if needed
				}
			}

			if (!UE::SceneGraphUtil::RenameEntity(Entity, NewLabel))
			{
				if (DataStorage)
				{
					if (FieldRow != InvalidRowHandle && !SavedMemento.IsNone())
					{
						if (FObjectValueMementoColumn* Memento = DataStorage->GetColumn<FObjectValueMementoColumn>(FieldRow))
						{
							Memento->ObjectValueMemento = SavedMemento;
						}
					}

					if (FTypedElementLabelHashColumn* LabelHashColumn = DataStorage->GetColumn<FTypedElementLabelHashColumn>(Row))
					{
						LabelHashColumn->LabelHash = CityHash64(reinterpret_cast<const char*>(*OriginalName), OriginalName.Len() * sizeof(**OriginalName));
					}
					if (FTypedElementLabelColumn* LabelColumn = DataStorage->GetColumn<FTypedElementLabelColumn>(Row))
					{
						LabelColumn->Label = MoveTemp(OriginalName);
					}
				}
			}
		}
		TNotNull<verse::entity*> Entity;
		FString NewLabel;
		
		// Data in case rename fails, revert to the previous name
		ICoreProvider* DataStorage = nullptr;
		RowHandle Row;
		FString OriginalName;
	};
	
	// Similar to FEntitySubobjectDataAdapter::GetDisplayString
	auto GetComponentDisplayString = [](const verse::component* Component) -> FString
	{
		const UClass* const Class = Component->GetClass();

		if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(Class))
		{
			return FText::Format(
				LOCTEXT("PlaceholderComponentDisplayName", "(Unresolved) {0}"),
				FText::FromString(Class->GetName()))
				.ToString();
		}

		const UVerseClass* const VerseClass = Cast<const UVerseClass>(Class);
		if (ensure(VerseClass))
		{
			return VerseClass->GetDisplayNameText().ToString();
		}

		FString Name = Class->GetName();
		if (!Class->HasAnyClassFlags(CLASS_Native))
		{
			Name.RemoveFromEnd(TEXT("_C"));
			Name.RemoveFromStart(TEXT("SKEL_"));
		}
		return Name;
	};

	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync entity name to label"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[GetComponentDisplayString](IQueryContext& Context, RowHandle Row,
				const FTypedElementUObjectColumn& Object, FTypedElementLabelColumn& Label, FTypedElementLabelHashColumn& LabelHash)
			{
				bool bWasVerseName = false;

				UObject* ObjectPtr = Object.Object.Get();

				FString NewLabelString;
				
				if (verse::component* Component = Cast<verse::component>(ObjectPtr))
				{
					NewLabelString = GetComponentDisplayString(Component);
				}
				else if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(ObjectPtr))
				{
					NewLabelString = FText::Format(
						LOCTEXT("PlaceholderDisplayName", "(Unresolved) {0}"),
						FText::FromString(GetNameSafe(ObjectPtr)))
						.ToString();
				}
				else
				{
					NewLabelString = ::Verse::Names::UEPropToVerseName(GetNameSafe(ObjectPtr), &bWasVerseName);
				}
				LabelHash.LabelHash = CityHash64(reinterpret_cast<const char*>(*NewLabelString), NewLabelString.Len() * sizeof(**NewLabelString));
				Label.Label = MoveTemp(NewLabelString);

				if (bWasVerseName)
				{
					Context.AddColumns<FIsMangledNameLabelTag>(Row);
				}
				else
				{
					Context.RemoveColumns<FIsMangledNameLabelTag>(Row);
				}
			})
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
			.Any<FEntityTag, FEntityComponentTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync label to entity"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&DataStorage](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& EntityTypeElement, FTypedElementLabelColumn& Label, FTypedElementLabelHashColumn& LabelHash)
			{
				if (verse::entity* Entity = Cast<verse::entity>(EntityTypeElement.Object.Get()))
				{
					// RenameEntity() ends up broadcasting an event which can potentially do some expensive proxy syncing, so we avoid it
					// if the name didn't actually change
					if (Label.Label != Entity->GetName())
					{
						Context.PushCommand(FRenameEntityCommand
							{
								.Entity = Entity,
								.NewLabel = Label.Label,
								.DataStorage = &DataStorage,
								.Row = Row,
								.OriginalName = EntityTypeElement.Object->GetFName().ToString()
							});
					}
				}
			})
		.Where()
			.All<FEntityTag, FTypedElementSyncBackToWorldTag>()
			// Placeholders should not be renamable and we don't want to sync placeholder labels back to the entity
			.None<FIsMangledNameLabelTag, FTypedElementPropertyBagPlaceholderTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync mangled label to entity"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&DataStorage](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& EntityTypeElement, FTypedElementLabelColumn& Label, FTypedElementLabelHashColumn& LabelHash)
			{
				FString UEVerseNewName = Verse::Names::VersePropToUEName(*Label.Label);

				if (verse::entity* Entity = Cast<verse::entity>(EntityTypeElement.Object.Get()))
				{
					// RenameEntity() ends up broadcasting an event which can potentially do some expensive proxy syncing, so we avoid it
					// if the name didn't actually change
					if (UEVerseNewName != Entity->GetName())
					{
						Context.PushCommand(FRenameEntityCommand
							{
								.Entity = Entity,
								.NewLabel = UEVerseNewName,
								.DataStorage = &DataStorage,
								.Row = Row,
                                .OriginalName = Verse::Names::UEPropToVerseName(EntityTypeElement.Object->GetFName())
							});
					}
				}
			})
		.Where()
			.All<FEntityTag, FTypedElementSyncBackToWorldTag, FIsMangledNameLabelTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncTypeInfoName(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	
	DataStorage.RegisterQuery(
		Select(
			TEXT("Add type display override column to a prefab"),
			FObserver::OnAdd<FPrefabColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FPrefabColumn& PrefabColumn)
			{
				if (const UClass* PrefabClass = PrefabColumn.Prefab)
				{
					Context.AddColumn(Row, FTypedElementTypeInfoDisplayOverrideColumn{
						.TypeDisplayName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(PrefabClass) });
				}
			})
		.Where()
			.All<FEntityTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Add type display override column to an entity or entity component"),
			FObserver::OnAdd<FTypedElementClassTypeInfoColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementClassTypeInfoColumn& TypeInfoColumn)
			{
				if (const UClass* TypeInfoClass = TypeInfoColumn.TypeInfo.Get())
				{
					Context.AddColumn(Row, FTypedElementTypeInfoDisplayOverrideColumn{
						.TypeDisplayName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(TypeInfoClass) });
				}
			})
		.Where()
			.Any<FEntityTag, FEntityComponentTag>()
			.None<FPrefabColumn>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncPrefabOverride(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace verse;
	using namespace EntitySyncQueriesLocals;

	FOverridableManager& OverridableManager = FOverridableManager::Get();

	DataStorage.RegisterQuery(
		Select(
			TEXT("Update Prefab Override"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&OverridableManager](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (entity* Entity = Cast<entity>(ObjectColumn.Object.Get()))
				{
					if (OverridableManager.IsEnabled(Entity)) // Make sure overrides are enabled for this entity
					{
						const EOverriddenState OverriddenState = OverridableManager.GetOverriddenState(Entity, &UE::PropertyVisibility::ConsiderPropertyForOverriddenState);
						Context.AddColumn(Row, FObjectOverrideColumn{ .OverriddenState = OverriddenState });
						return;
					}

					// If this entity doesn't have overrides, remove the column
					Context.RemoveColumns<FObjectOverrideColumn>(Row);
				}
			})
		.Where()
			.All<FEntityTag, FTypedElementSyncFromWorldTag>()
		.Compile());
	
	// Subquery used by the propagation observer and processors below to confirm an ancestor is an entity row
	// before dirtying it (MarkAncestorEntityRowsOverrideDirty). Level/simulation roots are excluded: they are
	// hidden from the UI, so recomputing their override state would be wasted work.
	const QueryHandle EntityRowSubquery = DataStorage.RegisterQuery(
		Select()
		.Where()
			.All<FEntityTag>()
			.None<FLevelEntityTag, FSimulationEntityTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Update Prefab User-Facing Override"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&OverridableManager, &DataStorage](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				// Recompute + propagate on flip. This processor path also catches an override toggled with no value
				// delta, which refreshes this row but fires no sync-tag OnAdd for the observer to see.
				RefreshUserFacingOverride<FEntityUserFacingOverrideColumn, entity>(
					Context, DataStorage, OverridableManager, Row, ObjectColumn.Object.Get());

				// The aggregate dirty tag only lives on entity rows; consume it now that we've recomputed. The sync
				// tag itself is cleaned up by the TEDS core at frame end, so we don't touch it.
				Context.RemoveColumns<FEntityOverrideAggregateDirtyTag>(Row);
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FEntityTag>()
			.Any<FTypedElementSyncFromWorldTag, FEntityOverrideAggregateDirtyTag>()
		.DependsOn()
			.SubQuery(EntityRowSubquery)
		.Compile());

	// Re-aggregate ancestor override icons on ANY descendant world-sync. This must be unconditional (not gated on
	// the descendant's own state flipping): an ancestor re-evaluates the subtree with its own filter, so an edit to
	// an already-overridden child changes the ancestor without flipping the child. The processors' flip-propagation
	// only supplements this for edits that refresh a row without firing a sync-tag OnAdd.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Propagate entity sync up the hierarchy for override aggregation"),
			FObserver::OnAdd<FTypedElementSyncFromWorldTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, const RowHandle Row)
			{
				MarkAncestorEntityRowsOverrideDirty(Context, Row);
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.Any<FEntityTag, FEntityComponentTag>()
		.DependsOn()
			.SubQuery(EntityRowSubquery)
		.Compile());

	// Currently, we only sync the user facing column for components since we don't utilize the FObjectOverrideColumn on components anywhere
	DataStorage.RegisterQuery(
		Select(
			TEXT("Update Component User-Facing Override"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&OverridableManager, &DataStorage](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				// On a component flip, dirty all ancestor entities so they re-aggregate (the observer covers the rest).
				RefreshUserFacingOverride<FComponentUserFacingOverrideColumn, component>(
					Context, DataStorage, OverridableManager, Row, ObjectColumn.Object.Get());
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FEntityComponentTag, FTypedElementSyncFromWorldTag>()
		.DependsOn()
			.SubQuery(EntityRowSubquery)
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncParentEntity(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace verse;

	const bool bVerseFieldEmulationEnabled = UE::EntityEditor::VerseFields::IsEnabled();
	// Some editor tools still use FTableRowParentColumn rather than the new hierarchy interface.
	// Set both until all tools migrate.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Update entity's parent"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[bVerseFieldEmulationEnabled](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Column)
			{
			if (const entity* Entity = Cast<entity>(Column.Object))
			{
				if (const UObject* Parent = EntitySyncQueriesLocals::GetEditorParentForEntity(Entity))
					{
						FMapKeyView IdKey = FMapKeyView(Parent);
						RowHandle ParentRow = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, IdKey);
						if (Context.IsRowAvailable(ParentRow))
						{
							Context.AddColumn(Row, FTableRowParentColumn{ .Parent = ParentRow });
							Context.SetParentRow(Row, ParentRow);
							if (bVerseFieldEmulationEnabled)
							{
								UE::EntityEditor::VerseFields::FindOrCreateEntityFieldRow(
									Context, ParentRow, Row, Entity->GetClass(), Entity->GetFName());
							}
						}
						else
						{
							Context.AddColumn(Row, FUnresolvedTableRowParentColumn{ .ParentIdKey = FMapKey(Parent) });
							Context.SetUnresolvedParent(Row, FMapKey(Parent), ICompatibilityProvider::ObjectMappingDomain);
						}
					}
					else
					{
						Context.RemoveColumns<FTableRowParentColumn, FUnresolvedTableRowParentColumn>(Row);
						Context.SetParentRow(Row, InvalidRowHandle);
					}
				}
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FEntityTag, FTypedElementSyncFromWorldTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncArchetype(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace verse;

	// Cache each entity's archetype. GetArchetype() derives the archetype from the object's outer and name, both of which are
	// invalidated when the object is trashed. This cached archetype remains available during Undo/Redo transactions that may
	// otherwise operate on trashed objects
	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync entity archetype"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Column, FEntityArchetypeColumn& ArchetypeColumn)
			{
				const entity* Entity = Cast<entity>(Column.Object);
				if (entity* Archetype = Entity ? Cast<entity>(Entity->GetArchetype()) : nullptr)
				{
					// Only write a resolved archetype
					ArchetypeColumn.Archetype = Archetype;
				}
			})
		.Where()
			.All<FEntityTag, FTypedElementSyncFromWorldTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncParentComponent(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace verse;
	
	const bool bVerseFieldEmulationEnabled = UE::EntityEditor::VerseFields::IsEnabled();
	if (!bVerseFieldEmulationEnabled)
	{
		return;
	}

	// Component Field rows are not rebuilt by NotifyEditorCreated after reinstancing,
	// so this query mirrors SetupQueries_SyncParentEntity for component rows.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Update component's entity field row"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Column)
			{
				const component* Component = Cast<component>(Column.Object);
				if (!Component)
				{
					return;
				}

				// Filter preview-world components (from the prefab editor's AdvancedPreviewScene).
				// if (UE::EntityEditor::VerseFields::IsEnabled()
				// 	&& UE::EntityEditor::VerseFields::IsPrefabEditorPreviewObject(Component))
				// {
				// 	return;
				// }

				const verse::entity* Parent = Component->GetEntity();
				if (!Parent)
				{
					return;
				}

				FMapKeyView IdKey = FMapKeyView(Parent);
				RowHandle ParentRow = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, IdKey);
				if (!Context.IsRowAvailable(ParentRow))
				{
					return;
				}

				UE::EntityEditor::VerseFields::FindOrCreateComponentFieldRow(
					Context, ParentRow, Row, Component->GetComponentKeyType(), Component->GetFName());
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FEntityComponentTag, FTypedElementSyncFromWorldTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncUninitializedStatus(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Columns;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace verse;
	using namespace EntitySyncQueriesLocals;

	/*
	 * Alerts can currently only walk up a single hierarchy while entity -> entity and entity -> component hierarchies are separate hierarchies.
	 * To work around this, everytime a component alert is updated due to an uninit property being added or removed we also mark the parent entity
	 * as needing an update and manually add an alert to the entity row. This can probably be replaced once alerts are reworked to support multiple
	 * hierarchies.
	 */

	static FName AlertName = FName("UninitializedAlert_Component");

	// Query to add an FUninitializedPropertiesColumn to the component row and add an alert (if necessary)
	// This also marks the parent entity alert as needing an update if necessary
	DataStorage.RegisterQuery(
    	Select(
    		TEXT("Add Entity Component non-concrete property state"),
    		FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
    			.SetExecutionMode(EExecutionMode::GameThread),
    		[this](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn, const FTypedElementLabelColumn& LabelColumn)
    		{
    			if (!UE::IsUninitializedAlertUIEnabled())
    			{
    				return;
    			}

    			if (component* Component = Cast<component>(ObjectColumn.Object.Get()))
    			{
    				uint32 UninitializedCount = GetNumberOfUninitializedProperties(Component);
    				if (UninitializedCount != 0)
    				{
    					Alerts::AddAlert(Context, Row, AlertName,
    						FText::Format(LOCTEXT("UninitializedAlert", "This {0} contains {1}|plural(one=property, other=properties) that require initialization"),
    							FText::FromString(LabelColumn.Label), FText::AsNumber(UninitializedCount)),
    							FAlertColumnType::Error);

    					Context.AddColumn(Row, FUninitializedPropertiesColumn{.UninitializedPropertyCount = UninitializedCount});
    					EntitiesToUpdateAlerts.Add(Context.GetParentRow(Row));
    				}
    				else
    				{
    					Alerts::RemoveAlert(Context, Row, AlertName);
    					Context.RemoveColumns<FUninitializedPropertiesColumn>(Row);
    					EntitiesToUpdateAlerts.Add(Context.GetParentRow(Row));
    				}
    			}
    		})
    	.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
    	.Where()
    		.All<FEntityComponentTag, FTypedElementSyncFromWorldTag>()
    		.None<FUninitializedPropertiesColumn>()
    	.Compile());

	// Query to update the uninit property status column on component rows, and update the alert if necessary
	// This also marks the parent entity alert as needing an update if necessary
	DataStorage.RegisterQuery(
		Select(
			TEXT("Update Entity Component non-concrete property state"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn, const FTypedElementLabelColumn& LabelColumn, FUninitializedPropertiesColumn& UninitializedPropertiesColumn)
			{
				if (!UE::IsUninitializedAlertUIEnabled())
				{
					return;
				}

				if (component* Component = Cast<component>(ObjectColumn.Object.Get()))
				{
					uint32 UninitializedCount = GetNumberOfUninitializedProperties(Component);

					if (UninitializedCount == 0)
					{
						Alerts::RemoveAlert(Context, Row, AlertName);
						Context.RemoveColumns<FUninitializedPropertiesColumn>(Row);
						EntitiesToUpdateAlerts.Add(Context.GetParentRow(Row));
					}
					else if (UninitializedCount != UninitializedPropertiesColumn.UninitializedPropertyCount)
					{
						UninitializedPropertiesColumn.UninitializedPropertyCount = UninitializedCount;
						Alerts::UpdateAlertText(Context, Row, AlertName,
							FText::Format(LOCTEXT("UninitializedAlert", "This {0} contains {1}|plural(one=property, other=properties) that require initialization"),
								FText::FromString(LabelColumn.Label), FText::AsNumber(UninitializedCount)));
						EntitiesToUpdateAlerts.Add(Context.GetParentRow(Row));
					}
				}
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FEntityComponentTag, FTypedElementSyncFromWorldTag>()
		.Compile());

	// Since alerts are manually propagated to the parent entity row, we also need to update it when the column is removed through other means
	// aside from the sync query above (.eg component is deleted or added via undo/redo)
	DataStorage.RegisterQuery(
		Select(
			TEXT("Update Entity Alert Count on component uninit property remove"),
			FObserver::OnRemove<FUninitializedPropertiesColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle Row)
			{
				if (!UE::IsUninitializedAlertUIEnabled())
				{
					return;
				}

				EntitiesToUpdateAlerts.Add(Context.GetParentRow(Row));
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FEntityComponentTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Update Entity Alert Count on component uninit property add"),
			FObserver::OnAdd<FUninitializedPropertiesColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle Row)
			{
				if (!UE::IsUninitializedAlertUIEnabled())
				{
					return;
				}

				EntitiesToUpdateAlerts.Add(Context.GetParentRow(Row));
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FEntityComponentTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncIDOStatus(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Columns;
	using namespace UE::Editor::DataStorage::Queries;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark entity IDO status dirty on entity added"),
			FObserver::OnAdd<FTypedElementUObjectColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				if (!UE::IsInstanceDataObjectSupportEnabled())
				{
					return;
				}

				Context.AddColumns<FEntityIDOStatusDirtyTag>(Row);
			})
		.Where()
			.All<FEntityTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark entity IDO status dirty when child placeholder is removed"),
			FObserver::OnRemove<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				if (!UE::IsInstanceDataObjectSupportEnabled())
				{
					return;
				}

				const RowHandle EntityRow = Context.GetParentRow(Row);
				if (Context.IsRowAvailable(EntityRow) && Context.HasColumn<FEntityTag>(EntityRow))
				{
					Context.AddColumns<FEntityIDOStatusDirtyTag>(EntityRow);
				}
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.Any<FEntityTag, FEntityComponentTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark entity IDO status dirty when subobject placeholder is removed"),
			FObserver::OnRemove<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				if (!UE::IsInstanceDataObjectSupportEnabled())
				{
					return;
				}

				const UObject* Placeholder = ObjectColumn.Object.GetEvenIfUnreachable();
				const verse::component* Component = Placeholder ? Placeholder->GetTypedOuter<verse::component>() : nullptr;
				if (!IsValid(Component))
				{
					return;
				}

				const verse::entity* Entity = Component->GetEntity();
				const RowHandle EntityRow = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Entity));
				if (Context.IsRowAvailable(EntityRow))
				{
					Context.AddColumns<FEntityIDOStatusDirtyTag>(EntityRow);
				}
			})
		.Where()
			.None<FEntityTag, FEntityComponentTag>()
		.Compile());

	// Placeholder references on a component can appear or disappear through details panel edits and their undo/redo.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Mark entity IDO status dirty on component sync"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				if (!UE::IsInstanceDataObjectSupportEnabled())
				{
					return;
				}

				const RowHandle EntityRow = Context.GetParentRow(Row);
				if (Context.IsRowAvailable(EntityRow))
				{
					Context.AddColumns<FEntityIDOStatusDirtyTag>(EntityRow);
				}
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FEntityComponentTag, FTypedElementSyncFromWorldTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Update entity IDO status on dirty entity"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
			{
				Context.RemoveColumns<FEntityIDOStatusDirtyTag>(Row);

				if (!UE::IsInstanceDataObjectSupportEnabled())
				{
					return;
				}

				if (verse::entity* Entity = Cast<verse::entity>(ObjectColumn.Object))
				{
					EntitySyncQueriesLocals::UpdateIDOStatus(Context, Row, Entity);
				}
			})
		.Where()
			.All<FEntityTag, FEntityIDOStatusDirtyTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncEditorVisibility(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace verse;
	using namespace EntitySyncQueriesLocals;

	//////////////////////////////////////////////////////////////////////////
	// Column -> Entity
	
	struct FSetComponentVisibilityCommand
	{
		void operator()()
		{
			if (Storage.IsRowAvailable(EntityRow))
			{
				FHierarchyHandle HierarchyHandle = Storage.FindHierarchyByName(HierarchyName);
					
				if (Storage.IsValidHierarchyHandle(HierarchyHandle))
				{
					// Grab all component children and sync the visibility column to their rows
					FRowHandleArray ComponentRows;
					Storage.IterateChildren(HierarchyHandle, EntityRow, 
					[this, &ComponentRows](const ICoreProvider& Context, const RowHandle Child)
						{
							if (Context.HasColumns<FEntityComponentTag>(Child))
							{
								ComponentRows.Add(Child);
							}
							return true; // continue iterating
						});
						
					// There is no way to batch add and initialize in one shot so we have to do this part one by one
					for (RowHandle Row : ComponentRows.GetRows())
					{
						Storage.AddColumn(Row, FVisibleInEditorColumn{.bIsVisibleInEditor = bIsVisible});
					}
					// Add the sync tag so the component processors can update
					Storage.BatchAddRemoveColumns(ComponentRows.GetRows(), {FVisibilityChangedTag::StaticStruct()}, {});
				}
			}
		}
		
		bool bIsVisible;
		RowHandle EntityRow;
		FName HierarchyName;
		ICoreProvider& Storage;
	};
 
 
	// When the visibility is set on the entity row, propagate that to all child components to stomp their states so setting the visibility on an entity
	// acts as a shortcut for setting it on all owned components. This mirrors how actor -> actor and entity -> entity hierarchies behave with visibility
	DataStorage.RegisterQuery(
		Select(
			TEXT("Entity Visibility Column to Components"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal)).SetExecutionMode(EExecutionMode::GameThread),
			[&DataStorage](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, const FVisibleInEditorColumn& VisibilityColumn)
			{
					// There is currently no way to iterate children from within a process so we defer using a command
					Context.PushCommand(FSetComponentVisibilityCommand{
						.bIsVisible = VisibilityColumn.bIsVisibleInEditor, 
						.EntityRow = Row, 
						.HierarchyName = UTedsEditorHierarchyFactory::EditorObjectHierarchyName, 
						.Storage = DataStorage});
			})
		.Where()
			.All<FEntityTag, FVisibilityChangedTag>()
		.Compile());
	
 
	// When the visibility of a component row is changed regardless of directly or via parent stomp, push the new state to the object
	DataStorage.RegisterQuery(
		Select(
			TEXT("Component Visibility Column to Object"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal)).SetExecutionMode(EExecutionMode::GameThread),
			[&DataStorage](IQueryContext& Context, RowHandle Row, FTypedElementUObjectColumn& Object, const FVisibleInEditorColumn& VisibilityColumn)
			{
				if (component* Component = Cast<component>(Object.Object))
				{
					TWeakObjectPtr<component> WeakComponent = Component;
					Context.PushCommand([WeakComponent, bHidden = !VisibilityColumn.bIsVisibleInEditor]()
					{
						TStrongObjectPtr<component> ComponentPinned = WeakComponent.Pin();
						if (ComponentPinned)
						{
							ComponentPinned->SetHiddenInEditor(bHidden);
						}
					});
				}
			})
		.Where()
			.All<FEntityComponentTag, FVisibilityChangedTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncLevel(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace verse;
	using namespace EntitySyncQueriesLocals;

	DataStorage.RegisterQuery(
		Select(
			TEXT("Entity Level to New Column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object)
			{
				if (const entity* Entity = Cast<entity>(Object.Object))
				{
					if (ULevel* EntityLevel = Entity->GetLevel())
					{
						Context.AddColumn(Row, FTypedElementLevelColumn{ .Level = EntityLevel });
					}
				}
			})
		.Where()
			.All<FEntityTag, FTypedElementSyncFromWorldTag>()
			.None<FTypedElementLevelColumn>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync Entity's Level to Column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object, FTypedElementLevelColumn& LevelColumn)
			{
				if (const entity* Entity = Cast<entity>(Object.Object))
				{
					if (ULevel* EntityLevel = Entity->GetLevel())
					{
						LevelColumn.Level = EntityLevel;
						return;
					}
				}
				Context.RemoveColumns<FTypedElementLevelColumn>(Row);
			})
		.Where()
			.All<FEntityTag, FTypedElementSyncFromWorldTag>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Entity Component Level to New Column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object)
			{
				if (const component* Component = Cast<component>(Object.Object))
				{
					if (const entity* Entity = Component->GetEntity())
					{
						if (ULevel* EntityLevel = Entity->GetLevel())
						{
							Context.AddColumn(Row, FTypedElementLevelColumn{ .Level = EntityLevel });
						}
					}
				}
			})
		.Where()
			.All<FEntityComponentTag, FTypedElementSyncFromWorldTag>()
			.None<FTypedElementLevelColumn>()
		.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync Entity Component's Level to Column"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object, FTypedElementLevelColumn& LevelColumn)
			{
				if (const component* Component = Cast<component>(Object.Object))
				{
					if (const entity* Entity = Component->GetEntity())
					{
						if (ULevel* EntityLevel = Entity->GetLevel())
						{
							LevelColumn.Level = EntityLevel;
							return;
						}
					}
				}
				Context.RemoveColumns<FTypedElementLevelColumn>(Row);
			})
		.Where()
			.All<FEntityComponentTag, FTypedElementSyncFromWorldTag>()
		.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncWorldColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;

	// Usually CDOs are not supposed to be part of any world. However, Entity CDOs are currently added and removed from worlds to be directly edited
	// by EntityPrefab editors. Thus, we specifically sync the World Column for these entities.
	
	DataStorage.RegisterQuery(
		Select(
			TEXT("Add world column to CDO Entity"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object)
			{
				// Not all objects, in particular actors, are always correctly cleaned up, resulting in dangling
				// pointers in TEDS.
				if (UObject* ObjectInstance = Object.Object.Get())
				{
					if (UWorld* World = ObjectInstance->GetWorld())
					{
						Context.AddColumn(Row, FTypedElementWorldColumn{ .World = World });
					}
				}
			})
		.Where()
			.All<FTypedElementSyncFromWorldTag, FEntityTag, FTypedElementClassDefaultObjectTag>()
			.None<FTypedElementWorldColumn>()
		.Compile());

	DataStorage.RegisterQuery(
	Select(
		TEXT("Sync CDO Entity's world to column"),
		FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(EExecutionMode::GameThread),
		[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object, FTypedElementWorldColumn& World)
		{
			// Not all objects, in particular actors, are always correctly cleaned up, resulting in dangling
			// pointers in TEDS.
			if (UObject* ObjectInstance = Object.Object.Get())
			{
				if (UWorld* UObjectWorld = ObjectInstance->GetWorld())
				{
					World.World = UObjectWorld;
					return;
				}
			}
			Context.RemoveColumns<FTypedElementWorldColumn>(Row);
		})
	.Where()
		.All<FTypedElementSyncFromWorldTag, FEntityTag, FTypedElementClassDefaultObjectTag>()
	.Compile());
}

void UEntitySyncQueries::SetupQueries_SyncComponentHierarchy(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;

	// Needed to stitch back the hierarchy after a restore from the undo transaction buffer, which does
	// not allow components to go through the same lifetime cycle as when they are created or deserialized from disk
	DataStorage.RegisterQuery(
	Select(
		TEXT("Sync verse::component parent hierarchy"),
		FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
		// Forced to game thread for now since we capture this to duplicate the alert to the entity row, can be removed once alerts support hierarchies properly
		.SetExecutionMode(EExecutionMode::GameThread),
		[this](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object)
		{
			// Not all objects, in particular actors, are always correctly cleaned up, resulting in dangling
			// pointers in TEDS.
			if (const UObject* ObjectInstance = Object.Object.Get())
			{
				const verse::component* Component = static_cast<const verse::component*>(ObjectInstance);
				if (Component->Entity.Get().IsInitialized())
				{
					const UObject* Owner = Component->Entity;
					RowHandle OwnerRow = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Owner));
					bool bParentChanged = OwnerRow != Context.GetParentRow(Row);
					Context.SetParentRow(Row, OwnerRow);

					if (bParentChanged)
					{
						// Component alerts are currently manually propagated to entities, so for now we need to update them when the hierarchy changes
						EntitiesToUpdateAlerts.Add(OwnerRow);

						// Hide if the component's class is marked hidden or the parent is a simulation/level root entity
						if (EntitySyncQueriesLocals::ShouldHideComponentFromUI(Component))
						{
							Context.AddColumns<FHideRowFromUITag>(Row);
						}
						else
						{
							Context.RemoveColumns<FHideRowFromUITag>(Row);
						}
					}
				}
			}
		})
	.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
	.Where()
		.All<FTypedElementSyncFromWorldTag, FEntityComponentTag>()
	.Compile());
}

void UEntitySyncQueries::SetupQueries_CleanupStalePendingVerseFields(UE::Editor::DataStorage::ICoreProvider& DataStorage) const
{
	using namespace UE::Editor::DataStorage::Queries;

	if (!UE::EntityEditor::VerseFields::IsEnabled())
	{
		return;
	}

	DataStorage.RegisterQuery(
		Select(
			TEXT("Destroy stale pending reinstancing Field rows"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncDataStorageToExternal))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle FieldRow, const FVerseFieldPendingReinstancingColumn& Pending)
			{
				if (Context.IsRowAvailable(RowHandle(Pending.NewRow)))
				{
					return;
				}

				const RowHandle NewRow = RowHandle(Pending.NewRow);
				if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
				{
					Storage->RemoveRowMapping(UE::EntityEditor::VerseFields::VerseFieldPendingDomain, FMapKeyView(NewRow));
				}
				Context.RemoveRow(FieldRow);
			})
		.Where()
		.Compile());
}

#undef LOCTEXT_NAMESPACE
