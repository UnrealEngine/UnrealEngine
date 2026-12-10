// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Queries/QueryContextCapabilities/StatCapabilities.h"

#include "DataStorage/Debug/Log.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Debug/TedsStatsFactory.h"
#include "Elements/Columns/StatColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "GlobalLock.h"
#include "Hierarchy/EditorDataStorageHierarchyImplementation.h"
#include "Mass/Commands.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Queries/DirectContextEnvironment.h"
#include "Queries/ProcessorContextEnvironment.h"
#include "TableManager.h"
#include "TypedElementDatabase.h"
#include "TypedElementDatabaseEnvironment.h"
#include "TypedElementDatabaseIndexTable.h"

namespace UE::Editor::DataStorage::Queries
{
	namespace Private
	{
		static const UTedsStatsFactory& GetStatsFactory(const ICoreProvider& Storage)
		{
			const UTedsStatsFactory* Factory = Storage.FindFactory<UTedsStatsFactory>();
			checkf(Factory, TEXT("Statistics can't be used before the statistics factory has registered."));
			return *Factory;
		}

		template<typename ContextType>
		static void AddStatInfoColumns(ContextType& Context, FBuilderScope& Scope, const FName& StatName, const FText& Description)
		{
			Context.ChangeColumns(Scope).AddData(FStatNameColumn{ .Name = StatName }).Commit();
			if (!Description.IsEmpty())
			{
				Context.ChangeColumns(Scope).AddData(FStatDescriptionColumn{ .Description = Description }).Commit();
			}
		}

		static RowHandle FindChildStat(const ICoreProvider& Storage, FHierarchyHandle Hierarchy, RowHandle Parent, const FName& StatName)
		{
			RowHandle Result = InvalidRowHandle;
			Storage.IterateChildren(Hierarchy, Parent,
				[&StatName, &Result](const ICoreProvider& Context, RowHandle Child)
				{
					const FStatNameColumn* NameColumn =
						static_cast<const FStatNameColumn*>(Context.GetColumnData(Child, FStatNameColumn::StaticStruct()));
					if (NameColumn && NameColumn->Name == StatName)
					{
						Result = Child;
					}
					return Result == InvalidRowHandle;
				});
			return Result;
		}

		static void AttachStatToParent(
			ICoreProvider& Storage, FHierarchyHandle Hierarchy, RowHandle Stat, RowHandle Parent, const FName& StatName)
		{
			// A query callback's parent can be removed earlier in the same flush.
			if (Storage.IsRowAssigned(Parent))
			{
				// The new statistic's name isn't applied yet, so only an existing sibling can match.
				ensureMsgf(FindChildStat(Storage, Hierarchy, Parent, StatName) == InvalidRowHandle,
					TEXT("A statistic named '%s' already exists below this parent."), *StatName.ToString());
				Storage.SetParentRow(Hierarchy, Stat, Parent);
			}
			else
			{
				UE_LOGF(LogEditorDataStorage, Warning,
					"Statistic '%ls' was added without a parent, as parent row %llu isn't assigned.", *StatName.ToString(), Parent.AsNumber());
			}
		}

		/** Attaches the statistic to Parent, or to the root of Group if a group is provided. */
		static void AttachStat(ICoreProvider& Storage, RowHandle Stat, RowHandle Parent, const FName& Group, const FName& StatName)
		{
			const FHierarchyHandle Hierarchy = GetStatsFactory(Storage).GetStatsHierarchy();
			if (Group.IsNone())
			{
				AttachStatToParent(Storage, Hierarchy, Stat, Parent, StatName);
			}
			else
			{
				const RowHandle Root = Storage.LookupMappedRow(UTedsStatsFactory::StatsGroupMappingDomain, FMapKeyView(Group));
				if (Root != InvalidRowHandle)
				{
					AttachStatToParent(Storage, Hierarchy, Stat, Root, StatName);
				}
				else
				{
					Storage.SetUnresolvedParent(Hierarchy, Stat, FMapKey(Group), UTedsStatsFactory::StatsGroupMappingDomain);
				}
			}
		}

		static void RemoveStat(ICoreProvider& Storage, RowHandle Stat)
		{
			const UTedsStatsFactory& Factory = GetStatsFactory(Storage);
			if (Storage.IsRowAssigned(Stat)
				&& ensureMsgf(Storage.IsInTable(Stat, Factory.GetStatsTable()), TEXT("RemoveStat was given a row that isn't a statistic.")))
			{
				const FHierarchyHandle Hierarchy = Factory.GetStatsHierarchy();
				TArray<RowHandle, TInlineAllocator<32>> Rows;
				Rows.Add(Stat);
				// Indexed because the children of each row are appended while the array is walked.
				for (int32 Index = 0; Index < Rows.Num(); ++Index)
				{
					Storage.IterateChildren(Hierarchy, Rows[Index], [&Rows](const ICoreProvider&, RowHandle Child)
						{
							Rows.Add(Child);
							return true;
						});
				}
				Storage.BatchRemoveRows(Rows);
			}
		}
	} // namespace Private

	//
	// FStatManagementContextCapability
	//

	RowHandle FStatManagementContextCapability::FindOrAddStatGroup(
		FDirectContextEnvironment& Environment, const FName& Group, const FText& Description)
	{
		RowHandle Root = InvalidRowHandle;
		if (ensureMsgf(!Group.IsNone(), TEXT("A statistics group needs a name.")))
		{
			ICoreProvider& Storage = *Environment.DirectContext;
			Root = Storage.LookupMappedRow(UTedsStatsFactory::StatsGroupMappingDomain, FMapKeyView(Group));
			if (Root == InvalidRowHandle)
			{
				Root = Storage.AddRow(Private::GetStatsFactory(Storage).GetStatsTable());
				{
					FBuilderScope Scope = Storage.CreateBuilderScope(Root);
					Private::AddStatInfoColumns(Storage, Scope, Group, Description);
				}
				Storage.MapRow(UTedsStatsFactory::StatsGroupMappingDomain, FMapKey(Group), Root);
			}
		}
		return Root;
	}

	void FStatManagementContextCapability::RemoveStatGroup(FDirectContextEnvironment& Environment, const FName& Group)
	{
		ICoreProvider& Storage = *Environment.DirectContext;
		const RowHandle Root = Storage.LookupMappedRow(UTedsStatsFactory::StatsGroupMappingDomain, FMapKeyView(Group));
		if (Root != InvalidRowHandle)
		{
			Storage.RemoveRowMapping(UTedsStatsFactory::StatsGroupMappingDomain, FMapKeyView(Group));
			Private::RemoveStat(Storage, Root);
		}
	}

	RowHandle FStatManagementContextCapability::FindStat(const FDirectContextEnvironment& Environment,
		RowHandle Parent, const FName& StatName)
	{
		const ICoreProvider& Storage = *Environment.DirectContext;
		return Private::FindChildStat(Storage, Private::GetStatsFactory(Storage).GetStatsHierarchy(), Parent, StatName);
	}

	void FStatManagementContextCapability::ListStats(
		const FDirectContextEnvironment& Environment, RowHandle Parent, TFunctionRef<void(RowHandle)> Callback)
	{
		const ICoreProvider& Storage = *Environment.DirectContext;
		Storage.IterateChildren(Private::GetStatsFactory(Storage).GetStatsHierarchy(), Parent,
			[&Callback](const ICoreProvider&, RowHandle Child)
			{
				Callback(Child);
				return true;
			});
	}

	//
	// FStatsContextCapability
	//

	RowHandle FStatsContextCapability::FindStatGroup(const IContextEnvironment& Environment, const FName& Group)
	{
		// Use the internal lock if one is already held, as query callbacks do for their mapped lookups.
		const EGlobalLockScope Scope = FGlobalLock::GetLockStatus(EGlobalLockScope::Internal) == EGlobalLockStatus::Unlocked
			? EGlobalLockScope::Public
			: EGlobalLockScope::Internal;
		return Environment.GetEnvironment()->GetMappingTable().Lookup(Scope, UTedsStatsFactory::StatsGroupMappingDomain,
			FMapKeyView(Group));
	}

	FBuilderScope FStatsContextCapability::AddStat(
		FDirectContextEnvironment& Environment, RowHandle Parent, const FName& StatName, const FText& Description)
	{
		return AddStatImmediately(Environment, InvalidRowHandle, Parent, NAME_None, StatName, Description);
	}

	FBuilderScope FStatsContextCapability::AddStat(
		FDirectContextEnvironment& Environment, const FName& Group, const FName& StatName, const FText& Description)
	{
		return AddStatImmediately(Environment, InvalidRowHandle, InvalidRowHandle, Group, StatName, Description);
	}

	FBuilderScope FStatsContextCapability::AddStat(FDirectContextEnvironment& Environment,
		RowHandle ReservedRow, RowHandle Parent, const FName& StatName, const FText& Description)
	{
		const ICoreProvider& Storage = *Environment.DirectContext;
		return ensureMsgf(Storage.IsRowAvailable(ReservedRow) && !Storage.IsRowAssigned(ReservedRow),
				TEXT("AddStat below a parent needs a row reserved with ReserveRow that has no table yet."))
			? AddStatImmediately(Environment, ReservedRow, Parent, NAME_None, StatName, Description)
			: FBuilderScope();
	}

	FBuilderScope FStatsContextCapability::AddStat(FDirectContextEnvironment& Environment,
		RowHandle ReservedRow, const FName& Group, const FName& StatName, const FText& Description)
	{
		const ICoreProvider& Storage = *Environment.DirectContext;
		return ensureMsgf(Storage.IsRowAvailable(ReservedRow) && !Storage.IsRowAssigned(ReservedRow),
				TEXT("AddStat below a group needs a row reserved with ReserveRow that has no table yet."))
			? AddStatImmediately(Environment, ReservedRow, InvalidRowHandle, Group, StatName, Description)
			: FBuilderScope();
	}

	FBuilderScope FStatsContextCapability::AddStat(FProcessorContextEnvironment& Environment,
		RowHandle Parent, const FName& StatName, const FText& Description)
	{
		return QueueAddStat(Environment, InvalidRowHandle, Parent, NAME_None, StatName, Description);
	}

	FBuilderScope FStatsContextCapability::AddStat(FProcessorContextEnvironment& Environment,
		const FName& Group, const FName& StatName, const FText& Description)
	{
		return QueueAddStat(Environment, InvalidRowHandle, InvalidRowHandle, Group, StatName, Description);
	}

	FBuilderScope FStatsContextCapability::AddStat(FProcessorContextEnvironment& Environment,
		RowHandle ReservedRow, RowHandle Parent, const FName& StatName, const FText& Description)
	{
		const FMassEntityManager& EntityManager = Environment.Environment.GetMassEntityManager();
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(ReservedRow.AsNumber());
		// A row only gets built while commands are flushed on the game thread, so this is safe to read from a worker.
		return ensureMsgf(EntityManager.IsEntityValid(Entity) && !EntityManager.IsEntityBuilt(Entity),
				TEXT("AddStat below a parent from a query callback needs a row reserved with ReserveRow that has no table yet."))
			? QueueAddStat(Environment, ReservedRow, Parent, NAME_None, StatName, Description)
			: FBuilderScope();
	}

	FBuilderScope FStatsContextCapability::AddStat(FProcessorContextEnvironment& Environment,
		RowHandle ReservedRow, const FName& Group, const FName& StatName, const FText& Description)
	{
		const FMassEntityManager& EntityManager = Environment.Environment.GetMassEntityManager();
		const FMassEntityHandle Entity = FMassEntityHandle::FromNumber(ReservedRow.AsNumber());
		// A row only gets built while commands are flushed on the game thread, so this is safe to read from a worker.
		return ensureMsgf(EntityManager.IsEntityValid(Entity) && !EntityManager.IsEntityBuilt(Entity),
				TEXT("AddStat below a group from a query callback needs a row reserved with ReserveRow that has no table yet."))
			? QueueAddStat(Environment, ReservedRow, InvalidRowHandle, Group, StatName, Description)
			: FBuilderScope();
	}

	void FStatsContextCapability::RemoveStat(FDirectContextEnvironment& Environment, RowHandle Stat)
	{
		Private::RemoveStat(*Environment.DirectContext, Stat);
	}

	void FStatsContextCapability::RemoveStat(FProcessorContextEnvironment& Environment, RowHandle Stat)
	{
		Environment.MassContext.Defer().PushCommand<FMassDeferredCommand<EMassCommandOperationType::None>>(
			[Stat](FMassEntityManager&)
			{
				Private::RemoveStat(*GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName), Stat);
			});
	}

	FHierarchyHandle FStatsContextCapability::GetStatHierarchy(const IContextEnvironment& Environment)
	{
		return Environment.GetEnvironment()->GetHierarchyRegistrar().FindHierarchyByName(UTedsStatsFactory::StatsHierarchyName);
	}

	FBuilderScope FStatsContextCapability::AddStatImmediately(FDirectContextEnvironment& Environment,
		RowHandle ReservedRow, RowHandle Parent, const FName& Group, const FName& StatName, const FText& Description)
	{
		return ensureMsgf(Parent != InvalidRowHandle || !Group.IsNone(), TEXT("AddStat needs a parent row or a group name."))
			? AddStatToTable(Environment, ReservedRow, Parent, Group, StatName, Description)
			: FBuilderScope();
	}

	FBuilderScope FStatsContextCapability::AddStatToTable(FDirectContextEnvironment& Environment,
		RowHandle ReservedRow, RowHandle Parent, const FName& Group, const FName& StatName, const FText& Description)
	{
		ICoreProvider& Storage = *Environment.DirectContext;
		const TableHandle StatsTable = Private::GetStatsFactory(Storage).GetStatsTable();
		RowHandle Stat = ReservedRow;
		if (Stat == InvalidRowHandle)
		{
			Stat = Storage.AddRow(StatsTable);
		}
		else
		{
			Storage.AddRow(Stat, StatsTable);
		}
		Private::AttachStat(Storage, Stat, Parent, Group, StatName);

		FBuilderScope Scope = Storage.CreateBuilderScope(Stat);
		Private::AddStatInfoColumns(Storage, Scope, StatName, Description);
		return Scope;
	}

	FBuilderScope FStatsContextCapability::QueueAddStat(FProcessorContextEnvironment& Environment,
		RowHandle ReservedRow, RowHandle Parent, const FName& Group, const FName& StatName, const FText& Description)
	{
		FMassEntityHandle Entity;
		if (ensureMsgf(Parent != InvalidRowHandle || !Group.IsNone(), TEXT("AddStat needs a parent row or a group name.")))
		{
			Entity = ReservedRow != InvalidRowHandle
				? FMassEntityHandle::FromNumber(ReservedRow.AsNumber())
				: Environment.Environment.GetMassEntityManager().ReserveEntity();
		}
		// A missing target is reported above and a failed reservation by Mass, so an unset entity needs no further report.
		return Entity.IsSet()
			? QueueAddStatToEntity(Environment, Entity, Parent, Group, StatName, Description)
			: FBuilderScope();
	}

	FBuilderScope FStatsContextCapability::QueueAddStatToEntity(FProcessorContextEnvironment& Environment,
		FMassEntityHandle Entity, RowHandle Parent, const FName& Group, const FName& StatName, const FText& Description)
	{
		FEnvironment& TedsEnvironment = Environment.Environment;
		const RowHandle Stat{ Entity.AsNumber() };
		const FMassArchetypeHandle Archetype =
			TedsEnvironment.GetTableManager().GetArchetype(TedsEnvironment.GetTableManager().Find(UTedsStatsFactory::StatsTableName));
		checkf(Archetype.IsValid(), TEXT("Statistics can't be added from a query callback before the statistics table is registered."));

		// Mass runs creation commands before untyped ones, and staged columns are applied after the Mass commands, so the row is in
		// its table both when it's attached and when its columns are added.
		FMassCommandBuffer& Commands = Environment.MassContext.Defer();
		Commands.PushCommand<FMassDeferredCreateCommand>(
			[Entity, Archetype](FMassEntityManager& System)
			{
				const FMassArchetypeSharedFragmentValues SharedFragmentValues;
				System.BuildEntity(Entity, Archetype, SharedFragmentValues);
			});
		Commands.PushCommand<FMassDeferredCommand<EMassCommandOperationType::None>>(
			[Stat, Parent, Group, StatName](FMassEntityManager&)
			{
				Private::AttachStat(*GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName), Stat, Parent, Group, StatName);
			});

		QueryContext_ProcessorApi Context(Environment);
		FBuilderScope Scope = Context.CreateStagedBuilderScope(Stat);
		// Only the capability interface can build on a scope, so the context is used through that.
		Private::AddStatInfoColumns(static_cast<ColumnManagement&>(Context), Scope, StatName, Description);
		return Scope;
	}
} // namespace UE::Editor::DataStorage::Queries
