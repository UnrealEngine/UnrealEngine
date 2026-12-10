// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Queries/PrefabRemovedItemsFactory.h"

#include "Columns/EntityIdentificationColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphSubobjectEditorUtil.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "UObject/OverridableManager.h"
#include "VerseVM/VVMNames.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PrefabRemovedItemsFactory)

namespace UE::EntityFramework::Editor::Private
{
	// Returns true for classes being swapped out by a Verse recompile or UObject hot reload. These show up transiently as VERSE_DEAD_ prefixed
	// classes (or with CLASS_NewerVersionExists set) and should not be treated as real user-authored component removals.
	static bool IsStaleReloadClass(const UClass* ComponentClass)
	{
		if (!ComponentClass)
		{
			return false;
		}
		return ComponentClass->HasAnyClassFlags(CLASS_NewerVersionExists) || ::Verse::Names::HasVerseDeadPrefix(ComponentClass->GetName());
	}

	// Only a prefab's root entity row carries FPrefabColumn, so nested entities need a walk up to check if they are part of a prefab
	static bool IsWithinPrefabInstance(UE::Editor::DataStorage::IQueryContext& Context, UE::Editor::DataStorage::RowHandle StartRow, int32 HierarchyWalkSubqueryIndex)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Queries;

		for (RowHandle CurrentRow = StartRow; CurrentRow != InvalidRowHandle; )
		{
			bool bIsPrefab = false;
			RowHandle NextRow = InvalidRowHandle;
			Context.RunSubquery(HierarchyWalkSubqueryIndex, CurrentRow, CreateSubqueryCallbackBinding(
				[&bIsPrefab, &NextRow](ISubqueryContext& SubContext, RowHandle Row)
					{
						bIsPrefab = SubContext.HasColumn<FPrefabColumn>();
						NextRow = SubContext.GetParentRow(Row);
					}));

			if (bIsPrefab)
			{
				return true;
			}
			CurrentRow = NextRow;
		}
		return false;
	}

	// Helper to visit all removed override descriptors of a given entity
	template <typename TFunc>
	static void VisitRemoveOverrideSubObjects(verse::entity* InstanceEntity, TFunc Visitor)
	{
		using namespace UE::SceneGraphEditorUtil;

		if (!InstanceEntity || FOverridableManager::Get().GetOverriddenProperties(InstanceEntity) == nullptr)
		{
			return;
		}

		TArray<FOverrideDesc> OverrideDescs;
		GetOverrideDescriptorsForObject(InstanceEntity, EOverrideDescsOptions::None, OverrideDescs);
		for (const FOverrideDesc& Desc : OverrideDescs)
		{
			if (Desc.Operation != EOverriddenPropertyOperation::Remove)
			{
				continue;
			}
			// Only surface removals authored on this instance. GetOverrideDescriptorsForObject walks the whole archetype chain, so removals
			// from inherited classes will be here too
			if (Desc.Object.Get() != InstanceEntity)
			{
				continue;
			}
			if (!Visitor(Desc.SubObject.Get()))
			{
				return;
			}
		}
	}

	// Returns true if InstanceEntity currently owns a component of exactly ComponentClass. A replace puts a different class in the
	// same key-type slot, so a key-type presence test (HasComponentOfType) isn't sufficient enough to check for removed components 
	static bool HasComponentOfExactClass(verse::entity* InstanceEntity, UClass* ComponentClass)
	{
		if (!InstanceEntity || !ComponentClass)
		{
			return false;
		}
		const verse::component* Existing = InstanceEntity->GetComponentByType(ComponentClass);
		return Existing && Existing->GetClass() == ComponentClass;
	}

	// Collects the classes of all components explicitly removed on a prefab entity instance.
	static TSet<UClass*> CollectRemovedComponentClasses(verse::entity* InstanceEntity)
	{
		TSet<UClass*> RemovedClasses;

		VisitRemoveOverrideSubObjects(InstanceEntity, [InstanceEntity, &RemovedClasses](UObject* SubObject) -> bool
			{
				verse::component* SubObjectComponent = Cast<verse::component>(SubObject);
				if (!SubObjectComponent)
				{
					return true;
				}

				UClass* ComponentClass = SubObjectComponent->GetClass();
				if (IsStaleReloadClass(ComponentClass))
				{
					return true;
				}

				// A Remove override can linger alongside an add (removal undone / re-added). Ignore only if the exact class is back;
				// a replace puts a different class in the same key slot, which should still count as this class being removed
				if (HasComponentOfExactClass(InstanceEntity, ComponentClass))
				{
					return true;
				}

				RemovedClasses.Add(ComponentClass);
				return true;
			});
		return RemovedClasses;
	}

	// Returns true if FOverridableManager records a Remove override on InstanceEntity targeting a component of ComponentClass. Same source of
	// truth as CollectRemovedComponentClasses; the component-side counterpart of HasRemoveOverrideForArchetype.
	static bool HasRemoveOverrideForComponentClass(verse::entity* InstanceEntity, const UClass* ComponentClass)
	{
		if (!InstanceEntity || !ComponentClass)
		{
			return false;
		}

		bool bFound = false;
		VisitRemoveOverrideSubObjects(InstanceEntity, [ComponentClass, &bFound](UObject* SubObject) -> bool
			{
				const verse::component* SubObjectComponent = Cast<verse::component>(SubObject);
				if (SubObjectComponent && SubObjectComponent->GetClass() == ComponentClass)
				{
					bFound = true;
					return false;
				}
				return true;
			});
		return bFound;
	}

	// Returns true if FOverridableManager records a Remove override on InstanceEntity targeting ArchetypeEntity. Same source of truth as
	// CollectRemovedEntityArchetypes / the prefab-init reconcile path.
	static bool HasRemoveOverrideForArchetype(verse::entity* InstanceEntity, const verse::entity* ArchetypeEntity)
	{
		if (!ArchetypeEntity)
		{
			return false;
		}

		bool bFound = false;
		VisitRemoveOverrideSubObjects(InstanceEntity, [ArchetypeEntity, &bFound](UObject* SubObject) -> bool
			{
				if (SubObject == ArchetypeEntity)
				{
					bFound = true;
					return false;
				}
				return true;
			});
		return bFound;
	}

	// Collects archetype entities for child entities explicitly removed on a prefab instance.
	static TArray<verse::entity*> CollectRemovedEntityArchetypes(verse::entity* InstanceEntity)
	{
		TArray<verse::entity*> RemovedArchetypes;
		if (!InstanceEntity)
		{
			return RemovedArchetypes;
		}

		// Pre-collect the archetypes of every entity currently owned by InstanceEntity so the descriptor loop below can reject Remove
		// overrides whose target archetype has been re-instantiated (deletion undone or re-added)
		TArray<TObjectPtr<verse::entity>> OwnedEntities;
		FForEachEntityHelper::CopyOwnedEntitiesToArray(InstanceEntity, OwnedEntities);
		TSet<const UObject*> InstantiatedArchetypes;
		InstantiatedArchetypes.Reserve(OwnedEntities.Num());
		for (const TObjectPtr<verse::entity>& Owned : OwnedEntities)
		{
			if (Owned)
			{
				InstantiatedArchetypes.Add(Owned->GetArchetype());
			}
		}

		VisitRemoveOverrideSubObjects(InstanceEntity, [&InstantiatedArchetypes, &RemovedArchetypes](UObject* SubObject) -> bool
		{
			verse::entity* Archetype = Cast<verse::entity>(SubObject);
			if (!Archetype || IsStaleReloadClass(Archetype->GetClass()))
			{
				return true;
			}
			if (InstantiatedArchetypes.Contains(Archetype))
			{
				return true;
			}
			RemovedArchetypes.Add(Archetype);
			return true;
		});

		return RemovedArchetypes;
	}

	// Collects a prefab instance's removed-item ghost rows at any depth under ParentRow. Ghost rows are parented under
	// whichever entity the item was removed from, not always ParentRow itself. Empty if the hierarchy isn't set up.
	static UE::Editor::DataStorage::FRowHandleArray GatherRemovedItemGhostRows(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle ParentRow)
	{
		using namespace UE::Editor::DataStorage;

		FRowHandleArray GhostRows;

		const FHierarchyHandle HierarchyHandle = DataStorage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (!DataStorage.IsValidHierarchyHandle(HierarchyHandle))
		{
			return GhostRows;
		}

		DataStorage.WalkDepthFirst(HierarchyHandle, ParentRow,
			[&GhostRows](const ICoreProvider& Provider, RowHandle Owner, RowHandle Target)
			{
				if (Provider.HasColumns<FPrefabRemovedComponentColumn>(Target) || Provider.HasColumns<FPrefabRemovedEntityTag>(Target))
				{
					GhostRows.Add(Target);
				}
			});

		return GhostRows;
	}

	// Adds a removed-component ghost row as a child of the ParentEntityRow
	static UE::Editor::DataStorage::RowHandle CreateRemovedComponentGhostRow(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::RowHandle ParentEntityRow,
		UE::Editor::DataStorage::TableHandle Table,
		UClass* ComponentClass)
	{
		using namespace UE::Editor::DataStorage;

		FHierarchyHandle HierarchyHandle = DataStorage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (!DataStorage.IsValidHierarchyHandle(HierarchyHandle))
		{
			return InvalidRowHandle;
		}

		// Avoid adding duplicate removed-component rows. The prefab-init reconcile and OnRemove observers can both fire for the same component 
		RowHandle ExistingRow = InvalidRowHandle;
		DataStorage.IterateChildren(HierarchyHandle, ParentEntityRow,
			[&ExistingRow, ComponentClass](const ICoreProvider& Provider, RowHandle Child) -> bool
			{
				const FPrefabRemovedComponentColumn* ClassCol = Provider.GetColumn<FPrefabRemovedComponentColumn>(Child);
				if (ClassCol && ClassCol->RemovedComponentClass.Get() == ComponentClass)
				{
					ExistingRow = Child;
					return false;
				}
				return true;
			});
		if (ExistingRow != InvalidRowHandle)
		{
			return ExistingRow;
		}

		RowHandle NewRow = DataStorage.AddRow(Table);

		FPrefabRemovedComponentColumn* ClassCol = DataStorage.GetColumn<FPrefabRemovedComponentColumn>(NewRow);
		FTypedElementLabelColumn* LabelCol = DataStorage.GetColumn<FTypedElementLabelColumn>(NewRow);
		FTypedElementClassTypeInfoColumn* TypeInfoCol = DataStorage.GetColumn<FTypedElementClassTypeInfoColumn>(NewRow);
		if (!ensure(ClassCol && LabelCol && TypeInfoCol))
		{
			DataStorage.RemoveRow(NewRow);
			return InvalidRowHandle;
		}

		ClassCol->RemovedComponentClass = ComponentClass;
		LabelCol->Label = ComponentClass->GetDisplayNameText().ToString();
		TypeInfoCol->TypeInfo = ComponentClass;

		DataStorage.SetParentRow(HierarchyHandle, NewRow, ParentEntityRow);

		const FTypedElementWorldColumn* ParentWorldCol = DataStorage.GetColumn<FTypedElementWorldColumn>(ParentEntityRow);
		DataStorage.AddColumn(NewRow, FTypedElementWorldColumn{.World = ParentWorldCol ? ParentWorldCol->World : nullptr});

		return NewRow;
	}
	
	// Adds a removed-entity ghost row as a child of ParentEntityRow.
	static UE::Editor::DataStorage::RowHandle CreateRemovedEntityGhostRow(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::RowHandle ParentEntityRow,
		UE::Editor::DataStorage::TableHandle GhostTable,
		verse::entity* Archetype)
	{
		using namespace UE::Editor::DataStorage;

		FHierarchyHandle HierarchyHandle = DataStorage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (!DataStorage.IsValidHierarchyHandle(HierarchyHandle) || !Archetype)
		{
			return InvalidRowHandle;
		}

		RowHandle GhostRow = DataStorage.AddRow(GhostTable);

		FEntityArchetypeColumn* GhostCol = DataStorage.GetColumn<FEntityArchetypeColumn>(GhostRow);
		FTypedElementLabelColumn* LabelCol = DataStorage.GetColumn<FTypedElementLabelColumn>(GhostRow);
		FTypedElementClassTypeInfoColumn* TypeInfoCol = DataStorage.GetColumn<FTypedElementClassTypeInfoColumn>(GhostRow);
		if (!ensure(GhostCol && LabelCol && TypeInfoCol))
		{
			DataStorage.RemoveRow(GhostRow);
			return InvalidRowHandle;
		}

		GhostCol->Archetype = Archetype;

		bool bWasVerseName = false;
		LabelCol->Label = ::Verse::Names::UEPropToVerseName(GetNameSafe(Archetype), &bWasVerseName);

		TypeInfoCol->TypeInfo = Archetype->GetClass();

		// Carry the archetype's own prefab class through if the archetype is itself a prefab instance, so the ghost can render the Type hyperlink
		if (const UClass* ArchetypeClass = Archetype->GetClass())
		{
			if (ArchetypeClass->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
			{
				DataStorage.AddColumn(GhostRow, FPrefabColumn{.Prefab = ArchetypeClass, .Type = ECorePrefabType::Blueprint});
			}
		}

		DataStorage.SetParentRow(HierarchyHandle, GhostRow, ParentEntityRow);

		const FTypedElementWorldColumn* ParentWorldCol = DataStorage.GetColumn<FTypedElementWorldColumn>(ParentEntityRow);
		DataStorage.AddColumn(GhostRow, FTypedElementWorldColumn{.World = ParentWorldCol ? ParentWorldCol->World : nullptr});

		return GhostRow;
	}

	// Reconciles removed-component rows against RemovedComponentClasses: adds rows for classes in the set that
	// aren't tracked yet, and removes tracked rows whose class is no longer in the set.
	static void ReconcileRemovedComponentRows(UE::Editor::DataStorage::ICoreProvider& DataStorage,
											  UE::Editor::DataStorage::RowHandle EntityRow,
											  UE::Editor::DataStorage::TableHandle RemovedTableHandle,
											  const TSet<UClass*>& RemovedComponentClasses)
	{
		using namespace UE::Editor::DataStorage;

		if (!DataStorage.IsRowAvailable(EntityRow))
		{
			return;
		}

		FHierarchyHandle HierarchyHandle = DataStorage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (!DataStorage.IsValidHierarchyHandle(HierarchyHandle))
		{
			return;
		}

		// Collect existing removed-component rows already tracked as children of this entity row
		TMap<UClass*, RowHandle> ExistingRemovedRows;
		DataStorage.IterateChildren(HierarchyHandle, EntityRow,
			[&ExistingRemovedRows](const ICoreProvider& Provider, RowHandle Child) -> bool
			{
				if (const FPrefabRemovedComponentColumn* ClassCol = Provider.GetColumn<FPrefabRemovedComponentColumn>(Child))
				{
					if (ensure(ClassCol->RemovedComponentClass.IsValid()))
					{
						ExistingRemovedRows.Add(ClassCol->RemovedComponentClass.Get(), Child);
					}
				}
				return true;
			});

		// Add new removed-component rows not yet tracked
		for (UClass* ComponentClass : RemovedComponentClasses)
		{
			if (!ExistingRemovedRows.Contains(ComponentClass))
			{
				CreateRemovedComponentGhostRow(DataStorage, EntityRow, RemovedTableHandle, ComponentClass);
			}
		}

		// Delete removed-component rows no longer needed
		for (const TPair<UClass*, RowHandle>& Pair : ExistingRemovedRows)
		{
			if (!RemovedComponentClasses.Contains(Pair.Key))
			{
				DataStorage.RemoveRow(Pair.Value);
			}
		}
	}

	// Reconciles removed-entity ghost rows under EntityRow against RemovedArchetypes. Adds rows for archetypes not yet tracked, removes
	// rows whose archetype is no longer in the set or has gone null (e.g. prefab class deleted).
	static void ReconcileRemovedEntityRows(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	                                       UE::Editor::DataStorage::RowHandle EntityRow,
	                                       UE::Editor::DataStorage::TableHandle GhostTable,
	                                       const TArray<verse::entity*>& RemovedArchetypes)
	{
		using namespace UE::Editor::DataStorage;

		if (!DataStorage.IsRowAvailable(EntityRow))
		{
			return;
		}

		FHierarchyHandle HierarchyHandle = DataStorage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (!DataStorage.IsValidHierarchyHandle(HierarchyHandle))
		{
			return;
		}

		TMap<verse::entity*, RowHandle> ExistingGhosts;
		TArray<RowHandle> StaleGhosts;
		DataStorage.IterateChildren(HierarchyHandle, EntityRow,
			[&ExistingGhosts, &StaleGhosts](const ICoreProvider& Provider, RowHandle Child) -> bool
			{
				if (!Provider.HasColumns<FPrefabRemovedEntityTag>(Child))
				{
					return true;
				}

				if (const FEntityArchetypeColumn* GhostCol = Provider.GetColumn<FEntityArchetypeColumn>(Child))
				{
					if (verse::entity* Archetype = GhostCol->Archetype.Get())
					{
						ExistingGhosts.Add(Archetype, Child);
					}
					else
					{
						StaleGhosts.Add(Child);
					}
				}
				return true;
			});

		// Drop ghosts whose archetype has been GC'd (e.g. prefab class deleted while the override descriptor stayed behind)
		for (RowHandle StaleRow : StaleGhosts)
		{
			DataStorage.RemoveRow(StaleRow);
		}

		TSet<verse::entity*> DesiredArchetypes;
		DesiredArchetypes.Reserve(RemovedArchetypes.Num());
		for (verse::entity* Archetype : RemovedArchetypes)
		{
			DesiredArchetypes.Add(Archetype);
			if (!ExistingGhosts.Contains(Archetype))
			{
				CreateRemovedEntityGhostRow(DataStorage, EntityRow, GhostTable, Archetype);
			}
		}

		for (const TPair<verse::entity*, RowHandle>& Pair : ExistingGhosts)
		{
			if (!DesiredArchetypes.Contains(Pair.Key))
			{
				DataStorage.RemoveRow(Pair.Value);
			}
		}
	}
}

void UPrefabRemovedItemsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage,
                                                UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatibility)
{
	using namespace UE::Editor::DataStorage;

	PrefabRemovedComponentsTable = DataStorage.RegisterTable<
		FPrefabRemovedComponentColumn, FTypedElementLabelColumn, FTypedElementClassTypeInfoColumn>(TEXT("PrefabRemovedComponentsTable"));
	PrefabRemovedEntitiesTable = DataStorage.RegisterTable<FEntityArchetypeColumn, FPrefabRemovedEntityTag, FTypedElementLabelColumn, FTypedElementClassTypeInfoColumn>(
		TEXT("PrefabRemovedEntitiesTable"));
}

void UPrefabRemovedItemsFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::EntityFramework::Editor::Private;

	// Read-only subquery used to walk the editor object hierarchy one row at a time to look for Prefab entities (FPrefabColumn) up the hierarchy
	HierarchyWalkSubquery = DataStorage.RegisterQuery(
		Select()
		.ReadOnly<FPrefabColumn>(EOptional::Yes)
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Compile());

	SetupQueries_RemovedComponentObservers(DataStorage);
	SetupQueries_RemovedEntityObservers(DataStorage);
	SetupQueries_PrefabInitReconcile(DataStorage);
	SetupQueries_PropagateSyncFromWorldTag(DataStorage);
	SetupQueries_PropagateVisibilityToGhostRows(DataStorage);
	SetupQueries_SyncGhostWorldColumn(DataStorage);
	SetupQueries_AcquireRowElementHandles(DataStorage);
	SetupQueries_CleanupRowElementHandles(DataStorage);
}

void UPrefabRemovedItemsFactory::SetupQueries_RemovedComponentObservers(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::EntityFramework::Editor::Private;

	// A component was removed from an entity. If that entity is (or is nested inside) a prefab instance and the
	// removal is a genuine authored override, add a removed-component ghost row.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Add removed-component rows when component is deleted on prefab instance"),
			FObserver::OnRemove<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
			[this, &DataStorage](IQueryContext& Context, RowHandle ComponentRow, const FTypedElementClassTypeInfoColumn& TypeInfoCol)
				{
					UClass* ComponentClass = const_cast<UClass*>(TypeInfoCol.TypeInfo.Get());
					if (!ComponentClass || IsStaleReloadClass(ComponentClass))
					{
						return;
					}

					RowHandle ParentEntityRow = Context.GetParentRow(ComponentRow);
					if (ParentEntityRow == InvalidRowHandle || !IsWithinPrefabInstance(Context, ParentEntityRow, /*HierarchyWalkSubqueryIndex=*/ 0))
					{
						return;
					}

					Context.PushCommand([ComponentClass, ParentEntityRow, TableHandle = PrefabRemovedComponentsTable, &DataStorage]()
						{
							if (!DataStorage.IsRowAvailable(ParentEntityRow))
							{
								return;
							}

							const FTypedElementUObjectColumn* ParentObjCol = DataStorage.GetColumn<FTypedElementUObjectColumn>(ParentEntityRow);
							verse::entity* InstanceEntity = ParentObjCol ? Cast<verse::entity>(ParentObjCol->Object.Get()) : nullptr;
							if (!InstanceEntity)
							{
								return;
							}

							// OnRemove<FEntityComponentTag> also fires from transactions (e.g. undoing an add), so only ghost row a genuine
							// authored removal: the instance must carry a Remove override for the class, and its exact class must not currently be present
							const bool bExactComponentPresent = HasComponentOfExactClass(InstanceEntity, ComponentClass);
							const bool bHasRemoveOverride = HasRemoveOverrideForComponentClass(InstanceEntity, ComponentClass);
							if (bExactComponentPresent || !bHasRemoveOverride)
							{
								return;
							}

							CreateRemovedComponentGhostRow(DataStorage, ParentEntityRow, TableHandle, ComponentClass);
						});
				})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.DependsOn()
			.SubQuery(HierarchyWalkSubquery)
		.Compile());

	// A component was added or restored on an entity. Clear any removed-component row for this component's class.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Clear removed-component rows when component is added/restored on prefab instance"),
			FObserver::OnAdd<FEntityComponentTag>().SetExecutionMode(EExecutionMode::GameThread),
			[this, &DataStorage](IQueryContext& Context, RowHandle ComponentRow, const FTypedElementUObjectColumn& UObjectColumn)
				{
					const verse::component* Component = Cast<verse::component>(UObjectColumn.Object.Get());
					UClass* ComponentClass = Component ? Component->GetClass() : nullptr;
					if (!ComponentClass)
					{
						return;
					}

					// Get the parent entity row. Newly created component rows may not have a parent wired yet
					RowHandle ParentEntityRow = Context.GetParentRow(ComponentRow);
					if (ParentEntityRow == InvalidRowHandle)
					{
						if (!Component->Entity.Get().IsInitialized())
						{
							return;
						}
						const UObject* Owner = Component->Entity;
						ParentEntityRow = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Owner));
					}

					if (ParentEntityRow == InvalidRowHandle || !IsWithinPrefabInstance(Context, ParentEntityRow, /*HierarchyWalkSubqueryIndex=*/ 0))
					{
						return;
					}

					// Delete the removed-component row if found
					Context.PushCommand([ComponentClass, ParentEntityRow, &DataStorage]()
						{
							if (!DataStorage.IsRowAvailable(ParentEntityRow))
							{
								return;
							}

							// OnAdd<FEntityComponentTag> fires both when the user restores a removed component AND when the component reinstanced
							// Use HasComponentOfType to validate that the component is truly re-added before cleaning up the ghost row
							const FTypedElementUObjectColumn* ParentObjCol = DataStorage.GetColumn<FTypedElementUObjectColumn>(ParentEntityRow);
							verse::entity* InstanceEntity = ParentObjCol ? Cast<verse::entity>(ParentObjCol->Object.Get()) : nullptr;
							if (!InstanceEntity || !InstanceEntity->HasComponentOfType(verse::component::GetComponentKeyType(ComponentClass)))
							{
								return;
							}

							FHierarchyHandle HierarchyHandle = DataStorage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
							if (!DataStorage.IsValidHierarchyHandle(HierarchyHandle))
							{
								return;
							}

							// Search the entity for a removed-component row and remove it since the component has been re-added
							DataStorage.IterateChildren(HierarchyHandle, ParentEntityRow,
								[ComponentClass, &DataStorage](const ICoreProvider& Provider, RowHandle Child) -> bool
								{
									const FPrefabRemovedComponentColumn* ClassCol = Provider.GetColumn<FPrefabRemovedComponentColumn>(Child);
									if (ClassCol && ClassCol->RemovedComponentClass.Get() == ComponentClass)
									{
										DataStorage.RemoveRow(Child);
										return false;
									}
									return true;
								});
						});
				})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.DependsOn()
			.SubQuery(HierarchyWalkSubquery)
		.Compile());
}

void UPrefabRemovedItemsFactory::SetupQueries_RemovedEntityObservers(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::EntityFramework::Editor::Private;

	// An entity was removed from its parent. If the parent is a prefab instance and the entity
	// belongs to the parent's prefab CDO, add a ghost row.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Add removed-entity ghost row when entity is deleted on prefab instance"),
			FObserver::OnRemove<FEntityTag>().SetExecutionMode(EExecutionMode::GameThread),
			[this, &DataStorage](IQueryContext& Context, RowHandle EntityRow, const FEntityArchetypeColumn& ArchetypeCol)
				{
					// Read the cached archetype. GetArchetype() on the UObjectColumn is unreliable here: during undo/redo
					// the object is trashed and Get(/*bEvenIfPendingKill*/).GetArchetype() returns the class CDO, not the instance.
					verse::entity* Archetype = ArchetypeCol.Archetype.Get();
					if (!Archetype || IsStaleReloadClass(Archetype->GetClass()))
					{
						return;
					}

					RowHandle ParentEntityRow = Context.GetParentRow(EntityRow);
					if (ParentEntityRow == InvalidRowHandle || !IsWithinPrefabInstance(Context, ParentEntityRow, /*HierarchyWalkSubqueryIndex=*/ 0))
					{
						return;
					}

					Context.PushCommand([Archetype, ParentEntityRow, GhostTable = PrefabRemovedEntitiesTable, &DataStorage]()
						{
							if (!DataStorage.IsRowAvailable(ParentEntityRow))
							{
								return;
							}

							const FTypedElementUObjectColumn* ParentObjCol = DataStorage.GetColumn<FTypedElementUObjectColumn>(ParentEntityRow);
							verse::entity* InstanceParent = ParentObjCol ? Cast<verse::entity>(ParentObjCol->Object.Get()) : nullptr;
							if (!HasRemoveOverrideForArchetype(InstanceParent, Archetype))
							{
								return;
							}

							CreateRemovedEntityGhostRow(DataStorage, ParentEntityRow, GhostTable, Archetype);
						});
				})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.DependsOn()
			.SubQuery(HierarchyWalkSubquery)
		.Compile());

	// An entity was added/restored to a parent. If the parent is a prefab instance, clear any ghost row whose archetype matches this entity's.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Clear removed-entity ghost row when entity is added/restored on prefab instance"),
			FObserver::OnAdd<FEntityTag>().SetExecutionMode(EExecutionMode::GameThread),
			[this, &DataStorage](IQueryContext& Context, RowHandle EntityRow, const FTypedElementUObjectColumn& UObjectColumn)
				{
					const verse::entity* Entity = Cast<verse::entity>(UObjectColumn.Object.Get());
					verse::entity* Archetype = Entity ? Cast<verse::entity>(Entity->GetArchetype()) : nullptr;
					if (!Archetype)
					{
						return;
					}

					// Parent linkage may not be wired yet (the SyncExternalToDataStorage processor that drives it runs after this observer).
					// Fall back to resolving the parent entity via the verse-side GetParentNative().
					RowHandle ParentEntityRow = Context.GetParentRow(EntityRow);
					if (ParentEntityRow == InvalidRowHandle)
					{
						const UObject* ParentObj = Entity->GetParentNative();
						if (!ParentObj)
						{
							return;
						}
						ParentEntityRow = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(ParentObj));
					}

					if (ParentEntityRow == InvalidRowHandle || !IsWithinPrefabInstance(Context, ParentEntityRow, /*HierarchyWalkSubqueryIndex=*/ 0))
					{
						return;
					}

					Context.PushCommand([Archetype, ParentEntityRow, &DataStorage]()
						{
							if (!DataStorage.IsRowAvailable(ParentEntityRow))
							{
								return;
							}

							FHierarchyHandle HierarchyHandle = DataStorage.
								FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
							if (!DataStorage.IsValidHierarchyHandle(HierarchyHandle))
							{
								return;
							}

							DataStorage.IterateChildren(HierarchyHandle, ParentEntityRow,
								[Archetype, &DataStorage](const ICoreProvider& Provider, RowHandle Child) -> bool
								{
									if (!Provider.HasColumns<FPrefabRemovedEntityTag>(Child))
									{
										return true;
									}
									const FEntityArchetypeColumn* GhostCol = Provider.GetColumn<FEntityArchetypeColumn>(Child);
									if (GhostCol && GhostCol->Archetype.Get() == Archetype)
									{
										DataStorage.RemoveRow(Child);
										return false;
									}
									return true;
								});
						});
				})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.DependsOn()
			.SubQuery(HierarchyWalkSubquery)
		.Compile());
}

void UPrefabRemovedItemsFactory::SetupQueries_PrefabInitReconcile(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::EntityFramework::Editor::Private;

	// Reconcile both removed-component and removed-entity ghost rows on prefab
	// initialization / undo: both are derived from FOverridableManager Remove overrides, so walking
	// them once per prefab-init event re-derives the full set. Needed because the per-component and
	// per-entity delta observers don't fire for items that were already removed in a prior session.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Reconcile removed-component and removed-entity rows on prefab initialization"),
			FObserver::OnAdd<FPrefabColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[this, &DataStorage](IQueryContext& Context, RowHandle EntityRow, const FTypedElementUObjectColumn& UObjectColumn)
				{
					verse::entity* InstanceEntity = Cast<verse::entity>(UObjectColumn.Object.Get());
					if (!InstanceEntity)
					{
						return;
					}

					// A removal can be authored on any entity in the subtree, not just the root, so reconcile all entities within this prefab
					Context.PushCommand(
						[InstanceEntity, EntityRow, ComponentsTable = PrefabRemovedComponentsTable, EntitiesTable = PrefabRemovedEntitiesTable, &DataStorage]()
						{
							ICompatibilityProvider* Compat = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
							if (!Compat)
							{
								return;
							}

							auto ReconcileEntity = [&DataStorage, ComponentsTable, EntitiesTable](verse::entity* Entity, RowHandle Row) -> void
								{
									ReconcileRemovedComponentRows(DataStorage, Row, ComponentsTable, CollectRemovedComponentClasses(Entity));
									ReconcileRemovedEntityRows(DataStorage, Row, EntitiesTable, CollectRemovedEntityArchetypes(Entity));
								};

							ReconcileEntity(InstanceEntity, EntityRow);

							FForEachEntityHelper::VisitDescendants(InstanceEntity,
								[Compat, &DataStorage, &ReconcileEntity](TNotNull<verse::entity*> Descendant) -> FForEachEntityHelper::EControlFlow
								{
									verse::entity* DescendantEntity = static_cast<verse::entity*>(Descendant);
									const RowHandle DescendantRow = Compat->FindRowWithCompatibleObject(DescendantEntity);
									if (DescendantRow == InvalidRowHandle)
									{
										return FForEachEntityHelper::EControlFlow::StepInto;
									}

									ReconcileEntity(DescendantEntity, DescendantRow);

									// Nested prefab instances get their own FPrefabColumn and their own reconcile firing, 
									// so don't re-walk their subtree here to avoid duplicate work
									const bool bIsNestedPrefabRoot = DataStorage.HasColumns<FPrefabColumn>(DescendantRow);
									return bIsNestedPrefabRoot ? FForEachEntityHelper::EControlFlow::StepOver : FForEachEntityHelper::EControlFlow::StepInto;
								});
						});
				})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Compile());

	// Tracking rows (removed-components) and ghost rows (removed-entities) both outlive their parent
	// prefab instance: when the parent is destroyed TEDS strips the hierarchy ChildTag off each of
	// its children but does not destroy the child rows. Observing that ChildTag removal lets us
	// delete any orphaned row from either table.
	//
	// .None<FSceneGraphSubobjectComponent>() excludes SubobjectEditor display rows: they also carry
	// FPrefabRemovedComponentColumn but live in SubobjectDataTable (not owned by this factory).
	const FHierarchyHandle EditorObjectHierarchy = DataStorage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
	if (!ensure(DataStorage.IsValidHierarchyHandle(EditorObjectHierarchy)))
	{
		return;
	}
	const UScriptStruct* ChildTag = DataStorage.GetChildTagType(EditorObjectHierarchy);
	if (ChildTag)
	{
		DataStorage.RegisterQuery(
			Select(
				TEXT("Cleanup removed-item row when its parent entity is destroyed"),
				FObserver(FObserver::EEvent::Remove, ChildTag).SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row)
					{
						Context.RemoveRow(Row);
					})
			.Where()
				.Any<FPrefabRemovedComponentColumn, FPrefabRemovedEntityTag>()
				.None<FSceneGraphSubobjectComponent>()
			.Compile());
	}
	else if (const UScriptStruct* ParentChangedColumn = DataStorage.GetParentChangedColumnType(EditorObjectHierarchy))
	{
		// The Relations backend has no child tag. A row whose parent is destroyed gets the parent-changed column instead, so rows that
		// have it and no parent left are removed. This runs at frame end, before that column is cleared, rather than as an observer:
		// a reparent stamps the column before the new parent is set.
		DataStorage.RegisterQuery(
			Select(
				TEXT("Cleanup removed-item row when its parent entity is destroyed"),
				FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default))
					.SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row)
					{
						if (Context.GetParentRow(Row) == InvalidRowHandle)
						{
							Context.RemoveRow(Row);
						}
					})
			.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
			.Where()
				.All(ParentChangedColumn)
				.Any<FPrefabRemovedComponentColumn, FPrefabRemovedEntityTag>()
				.None<FSceneGraphSubobjectComponent>()
				.None(DataStorage.GetUnresolvedParentColumnType(EditorObjectHierarchy))
			.Compile());
	}
}

void UPrefabRemovedItemsFactory::SetupQueries_PropagateSyncFromWorldTag(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::EntityFramework::Editor::Private;

	// When a prefab instance re-syncs, flag its removed-item ghost row children with the same FTypedElementSyncFromWorldTag.
	// Ghost rows are not UObject based, so the sync tag needs to be manually propagated to all child ghost rows
	DataStorage.RegisterQuery(
		Select(
			TEXT("Propagate FTypedElementSyncFromWorldTag to ghost rows when their parent prefab re-syncs"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&DataStorage](IQueryContext& Context, RowHandle Row)
			{
				Context.PushCommand([ParentRow = Row, &DataStorage]()
				{
					if (!DataStorage.IsRowAvailable(ParentRow))
					{
						return;
					}
					// Gather this prefab's removed-item ghost row children
					FRowHandleArray GhostRows = GatherRemovedItemGhostRows(DataStorage, ParentRow);

					// Propagate the sync from world tag to all the child ghost rows
					for (RowHandle GhostRow : GhostRows.GetRows())
					{
						DataStorage.AddColumn<FTypedElementSyncFromWorldTag>(GhostRow);
					}
				});
			})
		.Where()
			.All<FPrefabColumn, FTypedElementSyncFromWorldTag>()
			.None<FPrefabRemovedComponentColumn, FPrefabRemovedEntityTag>() // ignore ghost rows with sync tags since these are artificially added
		.Compile());
}

void UPrefabRemovedItemsFactory::SetupQueries_PropagateVisibilityToGhostRows(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::EntityFramework::Editor::Private;

	// When a prefab instance's visibility changes, mirror that state onto its removed-item ghost row children
	DataStorage.RegisterQuery(
		Select(
			TEXT("Propagate visibility to ghost rows when their parent prefab's visibility changes"),
			FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&DataStorage](IQueryContext& Context, RowHandle Row, const FVisibleInEditorColumn& VisibilityColumn)
			{
				Context.PushCommand([ParentRow = Row, bParentVisible = VisibilityColumn.bIsVisibleInEditor, &DataStorage]()
				{
					if (!DataStorage.IsRowAvailable(ParentRow))
					{
						return;
					}

					const bool bParentHiddenFromUI = DataStorage.HasColumns<FHideRowFromUITag>(ParentRow);

					// Gather the parent prefab's removed-item ghost rows
					FRowHandleArray GhostRows = GatherRemovedItemGhostRows(DataStorage, ParentRow);

					// Mirror the parent's visibility value and UI-hide state onto each ghost row
					for (RowHandle GhostRow : GhostRows.GetRows())
					{
						DataStorage.AddColumn(GhostRow, FVisibleInEditorColumn{ .bIsVisibleInEditor = bParentVisible });
						if (bParentHiddenFromUI)
						{
							DataStorage.AddColumn(GhostRow, FHideRowFromUITag::StaticStruct());
						}
						else
						{
							DataStorage.RemoveColumn(GhostRow, FHideRowFromUITag::StaticStruct());
						}
					}
				});
			})
		.Where()
			.All<FPrefabColumn, FVisibilityChangedTag>()
			.None<FPrefabRemovedComponentColumn, FPrefabRemovedEntityTag>()
		.Compile());
}

void UPrefabRemovedItemsFactory::SetupQueries_SyncGhostWorldColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// Read-only subquery so the consumer can read the parent prefab instance's world column by row handle.
	WorldColumnReadOnlyQuery = DataStorage.RegisterQuery(
		Select()
		.ReadOnly<FTypedElementWorldColumn>()
		.Compile());

	// Mirror the parent prefab instance's world or drop the column when the parent has none. Runs at FrameEnd so this 
	// frame's FTypedElementSyncFromWorldTag flag is still present (the engine strips it in the later FrameEnd postamble).
	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync the world column from parent prefab entities to ghost entity/component rows"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				const RowHandle ParentRow = Context.GetParentRow(Row);
				if (ParentRow == InvalidRowHandle)
				{
					return;
				}

				// The subquery callback only fires if the parent row actually has the world column.
				bool bParentHasWorld = false;
				TWeakObjectPtr<UWorld> ParentWorld;
				Context.RunSubquery(0, ParentRow, CreateSubqueryCallbackBinding(
					[&bParentHasWorld, &ParentWorld](ISubqueryContext&, RowHandle, const FTypedElementWorldColumn& WorldColumn)
					{
						bParentHasWorld = true;
						ParentWorld = WorldColumn.World;
					}));

				if (bParentHasWorld)
				{
					Context.AddColumn(Row, FTypedElementWorldColumn{.World = ParentWorld});
				}
				else
				{
					Context.RemoveColumns<FTypedElementWorldColumn>(Row);
				}
			})
		.AccessesHierarchy(UTedsEditorHierarchyFactory::EditorObjectHierarchyName)
		.Where()
			.All<FTypedElementSyncFromWorldTag>()
			.Any<FPrefabRemovedComponentColumn, FPrefabRemovedEntityTag>()
		.DependsOn()
			.SubQuery(WorldColumnReadOnlyQuery)
		.Compile());
}

void UPrefabRemovedItemsFactory::SetupQueries_AcquireRowElementHandles(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// A removed-item ghost row was created. Give it a row-keyed TEv1 handle so the TypedElement interfaces can operate on the row
	// despite the lack of a live UObject backing
	DataStorage.RegisterQuery(
		Select(
			TEXT("Acquire row-keyed element handle when a removed-item ghost row is created"),
			FObserver::OnAdd<FTypedElementClassTypeInfoColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row)
			{
				FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireRemovedRowTypedElementHandle(Row, /*bAllowCreate=*/ true);
				Context.AddColumn(Row, Compatibility::FTypedElementColumn{ .Handle = MoveTemp(Handle) });
			})
		.Where()
			.Any<FPrefabRemovedComponentColumn, FPrefabRemovedEntityTag>()
		.Compile());
}

void UPrefabRemovedItemsFactory::SetupQueries_CleanupRowElementHandles(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// A removed-item ghost row was removed. Destroy the handle so the owner store doesn't leak.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Destroy row-keyed element handle when its removed-item ghost row is removed"),
			FObserver::OnRemove<FTypedElementClassTypeInfoColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext&, RowHandle Row)
			{
				UE::EntityTypedElementSupport::DestroyRemovedRowTypedElementHandle(Row);
			})
		.Where()
			.Any<FPrefabRemovedComponentColumn, FPrefabRemovedEntityTag>()
		.Compile());
}
