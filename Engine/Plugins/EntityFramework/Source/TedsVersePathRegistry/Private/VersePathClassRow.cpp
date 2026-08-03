// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVerseAccessSpecifierProvider.h"

#include "Containers/Set.h"
#include "Containers/VersePath.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PathViews.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "VersePathRowUtils.h"

namespace UE::Editor::DataStorage::VersePathClassRowPrivate
{
	// Resolves the class's Verse path in normalized lookup form.
	bool TryGetNormalizedClassPath(const UClass& Class, FString& OutPath)
	{
		const UE::Core::FVersePath VersePath = Class.GetVersePath();
		if (!VersePath.IsValid())
		{
			return false;
		}
		OutPath = NormalizeVersePathForLookup(VersePath.ToString());
		return !OutPath.IsEmpty();
	}

	// True when the owning plugin's descriptor declares VerseScope InternalUser.
	bool OwningPluginIsInternalUser(const UClass& Class)
	{
		const FString ClassPath = Class.GetPathName();
		const FStringView MountPoint = FPathViews::GetMountPointNameFromPath(ClassPath);
		if (MountPoint.IsEmpty())
		{
			return false;
		}
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(MountPoint);
		return Plugin.IsValid() && Plugin->GetDescriptor().VerseScope == EVerseScope::InternalUser;
	}

	// Rebuilds Row's grant edges for RelationName
	void ApplyAccessGrants(
		ICoreProvider& Storage,
		TableHandle StubTable,
		RelationTypeHandle ChildOfRelation,
		FName RelationName,
		RowHandle Row,
		const TArray<FString>& GrantPaths)
	{
		const RelationTypeHandle GrantRelation = Storage.FindRelationType(RelationName);
		if (GrantRelation == InvalidRelationTypeHandle)
		{
			return;
		}

		VersePathRowUtils::ClearRelationsWhereSubject(Storage, GrantRelation, Row);

		for (const FString& GrantPath : GrantPaths)
		{
			const FString NormalizedGrantPath = NormalizeVersePathForLookup(GrantPath);
			if (NormalizedGrantPath.IsEmpty())
			{
				continue;
			}

			RowHandle GranteeRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedGrantPath));
			if (GranteeRow != InvalidRowHandle && !Storage.IsRowAvailable(GranteeRow))
			{
				// Drop a dead mapping first.
				Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NormalizedGrantPath));
				GranteeRow = InvalidRowHandle;
			}

			if (GranteeRow == InvalidRowHandle)
			{
				GranteeRow = VersePathRowUtils::EnsureStubRow(Storage, StubTable, NormalizedGrantPath);
				VersePathRowUtils::EnsureAncestorChain(
					Storage, StubTable, ChildOfRelation, NormalizedGrantPath, GranteeRow);
			}

			if (GranteeRow == InvalidRowHandle)
			{
				UE_LOG(LogTedsVersePathSync, Warning,
					TEXT("CreateVersePathClassRow: could not resolve or mint a row for grant path '%s', the grant is lost."),
					*GrantPath);
				continue;
			}
			Storage.CreateRelation(GrantRelation, Row, GranteeRow);
		}
	}

	// A class under an Epic internal module inherits the tag.
	bool HasEpicInternalAncestor(ICoreProvider& Storage, RelationTypeHandle ChildOfRelation, RowHandle Row)
	{
		RowHandle Current = Storage.GetRelationObject(ChildOfRelation, Row);
		for (int32 Guard = 0; Storage.IsRowAvailable(Current) && Guard < VersePathMaxAncestorDepth; ++Guard)
		{
			if (Storage.HasColumns<FVersePathEpicInternalTag>(Current))
			{
				return true;
			}
			Current = Storage.GetRelationObject(ChildOfRelation, Current);
		}
		return false;
	}

	// Creates or refreshes the Data kind row for one prefab CDO member and returns its mapping key.
	// The key is composed from the normalized class path and then normalized again, so it is byte
	// identical to the keys the rename and remove descendant walks recompute. 
	// A compile-adopted row (non-zero registry handle) is left untouched because the VPR mirror owns it.
	FString SeedPrefabMemberRow(
		ICoreProvider& Storage,
		TableHandle FieldTable,
		RelationTypeHandle ChildOfRelation,
		RowHandle ClassRow,
		const FString& NormalizedClassPath,
		const FString& MemberName)
	{
		FString MemberKey = NormalizeVersePathForLookup(NormalizedClassPath + TEXT("/") + MemberName);
		RowHandle MemberRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(MemberKey));
		if (MemberRow != InvalidRowHandle && !Storage.IsRowAvailable(MemberRow))
		{
			// Drop a dead mapping first.
			Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(MemberKey));
			MemberRow = InvalidRowHandle;
		}

		if (MemberRow != InvalidRowHandle)
		{
			const FVersePathRegistryHandleColumn* Handle = Storage.GetColumn<FVersePathRegistryHandleColumn>(MemberRow);
			if (Handle && (Handle->Index != 0 || Handle->Generation != 0))
			{
				return MemberKey;
			}
		}
		else
		{
			MemberRow = Storage.AddRow(FieldTable);
			Storage.MapRow(VersePathMappingDomain, FMapKey(MemberKey), MemberRow);
		}

		if (FVersePathNameSegmentColumn* NameSegment = Storage.GetColumn<FVersePathNameSegmentColumn>(MemberRow))
		{
			NameSegment->NameSegment = FName(MemberName);
		}

		if (FVersePathReadAccessColumn* ReadAccess = Storage.GetColumn<FVersePathReadAccessColumn>(MemberRow))
		{
			ReadAccess->ReadAccess = EVerseAccessLevel::Internal;
		}
		else
		{
			Storage.AddColumn(MemberRow, FVersePathReadAccessColumn{.ReadAccess = EVerseAccessLevel::Internal});
		}
		VersePathRowUtils::DestroyThenCreateExclusiveRelation(Storage, ChildOfRelation, MemberRow, ClassRow);
		return MemberKey;
	}

	// Collects prefab member names from the class CDO, walking OwnedEntities and Components with
	// the same reflection the Verse compile path uses (FVersePathInjection::PopulatePrefabRegistry).
	// Returns false when the class is not a prefab (both array properties required, matching
	// the compile path) or has no CDO.
	bool TryGetPrefabMemberNames(const UClass& Class, TArray<FString>& OutMemberNames)
	{
		FProperty* OwnedEntitiesProperty = Class.FindPropertyByName(FName("OwnedEntities"));
		FProperty* ComponentsProperty = Class.FindPropertyByName(FName("Components"));
		if (!OwnedEntitiesProperty || !ComponentsProperty)
		{
			return false;
		}

		const UObject* ClassDefaultObject = Class.GetDefaultObject(false);
		if (!ClassDefaultObject)
		{
			return false;
		}

		if (const FArrayProperty* OwnedEntitiesArray = CastField<FArrayProperty>(OwnedEntitiesProperty))
		{
			const FObjectProperty* InnerProperty = CastFieldChecked<FObjectProperty>(OwnedEntitiesArray->Inner);
			FScriptArrayHelper ArrayHelper(OwnedEntitiesArray, OwnedEntitiesArray->ContainerPtrToValuePtr<void>(ClassDefaultObject));
			for (int32 Index = 0, Num = ArrayHelper.Num(); Index < Num; ++Index)
			{
				if (const UObject* Entity = InnerProperty->GetObjectPropertyValue(ArrayHelper.GetRawPtr(Index)))
				{
					OutMemberNames.Add(Entity->GetName());
				}
			}
		}

		if (const FArrayProperty* ComponentsArray = CastField<FArrayProperty>(ComponentsProperty))
		{
			const FObjectProperty* InnerProperty = CastFieldChecked<FObjectProperty>(ComponentsArray->Inner);
			FScriptArrayHelper ArrayHelper(ComponentsArray, ComponentsArray->ContainerPtrToValuePtr<void>(ClassDefaultObject));
			for (int32 Index = 0, Num = ArrayHelper.Num(); Index < Num; ++Index)
			{
				if (const UObject* Component = InnerProperty->GetObjectPropertyValue(ArrayHelper.GetRawPtr(Index)))
				{
					OutMemberNames.Add(Component->GetClass()->GetName());
				}
			}
		}
		return true;
	}
}

namespace UE::Editor::DataStorage
{
	RowHandle CreateVersePathClassRow(ICoreProvider& Storage, const UClass& Class, const FVersePathClassRowParams& Params)
	{
		using namespace VersePathClassRowPrivate;

		const TableHandle ClassTable = Storage.FindTable(VersePathClassTableName);
		const TableHandle DomainTable = Storage.FindTable(VersePathDomainTableName);
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ClassTable == InvalidTableHandle || DomainTable == InvalidTableHandle
			|| ChildOfRelation == InvalidRelationTypeHandle)
		{
			UE_LOG(LogTedsVersePathSync, Verbose,
				TEXT("CreateVersePathClassRow: tables are not registered yet, skipping '%s'."),
				*Class.GetName());
			return InvalidRowHandle;
		}

		FString NormalizedPath;
		if (!TryGetNormalizedClassPath(Class, NormalizedPath))
		{
			return InvalidRowHandle;
		}

		bool bAllocatedNewRow = false;
		RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		if (Row != InvalidRowHandle && Storage.IsRowAvailable(Row))
		{
			if (Storage.HasColumns<FVersePathKindClassTag>(Row))
			{
				// A compile-adopted row is returned untouched; any other class row has Params set below.
				const FVersePathRegistryHandleColumn* Handle = Storage.GetColumn<FVersePathRegistryHandleColumn>(Row);
				if (Handle && (Handle->Index != 0 || Handle->Generation != 0))
				{
					return Row;
				}
			}
			else if (Storage.HasColumns<FVersePathKindDomainTag>(Row) || Storage.HasColumns<FVersePathKindUndeterminedTag>(Row))
			{
				// A stub's table has neither access column, so add them before flipping the kind tag.
				Storage.AddColumn(Row, FVersePathReadAccessColumn{.ReadAccess = Params.ReadAccess});
				Storage.AddColumn(Row, FVersePathConstructorAccessColumn{.ConstructorAccess = Params.ConstructorAccess});

				const UScriptStruct* ToAdd[] = {FVersePathKindClassTag::StaticStruct()};
				const UScriptStruct* ToRemove[] = {FVersePathKindDomainTag::StaticStruct(), FVersePathKindUndeterminedTag::StaticStruct()};
				Storage.AddRemoveColumns(Row, ToAdd, ToRemove);
			}
			else
			{
				UE_LOG(LogTedsVersePathSync, Warning,
					TEXT("CreateVersePathClassRow: '%s' is already mapped to a row that is neither a class nor a promotable stub, refusing to set it."),
					*NormalizedPath);
				return InvalidRowHandle;
			}
		}
		else
		{
			// Clear a dead mapping before MapRow.
			if (Row != InvalidRowHandle)
			{
				Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NormalizedPath));
			}
			Row = Storage.AddRow(ClassTable);
			Storage.MapRow(VersePathMappingDomain, FMapKey(NormalizedPath), Row);
			bAllocatedNewRow = true;
		}

		// A row missing either access column is unusable; do not leave a new one mapped.
		FVersePathReadAccessColumn* ReadAccess = Storage.GetColumn<FVersePathReadAccessColumn>(Row);
		FVersePathConstructorAccessColumn* ConstructorAccess = Storage.GetColumn<FVersePathConstructorAccessColumn>(Row);
		if (!ReadAccess || !ConstructorAccess)
		{
			if (bAllocatedNewRow)
			{
				Storage.RemoveRow(Row);
				Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NormalizedPath));
			}
			return InvalidRowHandle;
		}

		if (FVersePathNameSegmentColumn* NameSegment = Storage.GetColumn<FVersePathNameSegmentColumn>(Row))
		{
			NameSegment->NameSegment = FName(VersePathRowUtils::GetVersePathLastSegment(NormalizedPath));
		}
		ReadAccess->ReadAccess = Params.ReadAccess;
		ConstructorAccess->ConstructorAccess = Params.ConstructorAccess;

		// Removed when not authored, so promoting a previously authored stub cannot keep a stale tag.
		if (Params.bAuthored)
		{
			Storage.AddColumn<FVersePathAccessAuthoredTag>(Row);
		}
		else
		{
			Storage.RemoveColumn<FVersePathAccessAuthoredTag>(Row);
		}
		ApplyAccessGrants(Storage, DomainTable, ChildOfRelation,
			VersePathGrantsReadAccessRelationName, Row, Params.ReadGrantPaths);
		ApplyAccessGrants(Storage, DomainTable, ChildOfRelation,
			VersePathGrantsConstructionAccessRelationName, Row, Params.ConstructGrantPaths);

		if (Class.HasAnyClassFlags(CLASS_Abstract))
		{
			Storage.AddColumn<FVersePathIsAbstractTag>(Row);
		}
		else
		{
			Storage.RemoveColumn<FVersePathIsAbstractTag>(Row);
		}

		// The ancestor chain has to exist before the Epic internal check walks it.
		VersePathRowUtils::EnsureAncestorChain(Storage, DomainTable, ChildOfRelation, NormalizedPath, Row);

		// Re-evaluated rather than only added, because a promoted stub may carry a tag that no longer holds.
		if (OwningPluginIsInternalUser(Class) || HasEpicInternalAncestor(Storage, ChildOfRelation, Row))
		{
			Storage.AddColumn<FVersePathEpicInternalTag>(Row);
		}
		else
		{
			Storage.RemoveColumn<FVersePathEpicInternalTag>(Row);
		}

		// Skipped silently when the superclass has no row yet, since a later compile creates it.
		if (const UClass* SuperClass = Class.GetSuperClass())
		{
			FString NormalizedSuperPath;
			if (TryGetNormalizedClassPath(*SuperClass, NormalizedSuperPath))
			{
				const RowHandle SuperRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedSuperPath));
				if (SuperRow != InvalidRowHandle)
				{
					const RelationTypeHandle SubClassRelation = Storage.FindRelationType(VersePathSubClassRelationName);
					VersePathRowUtils::DestroyThenCreateExclusiveRelation(Storage, SubClassRelation, Row, SuperRow);
				}
			}
		}

		// The asset factory adds CDO members before any Verse compile runs, so the compile path
		// has not seeded them yet; without this a fresh prefab has no member rows at all.
		SyncVersePathClassMemberRows(Storage, Class);

		return Row;
	}

	void SyncVersePathClassMemberRows(ICoreProvider& Storage, const UClass& Class)
	{
		using namespace VersePathClassRowPrivate;

		const TableHandle FieldTable = Storage.FindTable(VersePathFieldTableName);
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		if (FieldTable == InvalidTableHandle || ChildOfRelation == InvalidRelationTypeHandle)
		{
			UE_LOG(LogTedsVersePathSync, Verbose,
				TEXT("SyncVersePathClassMemberRows: tables are not registered yet, skipping '%s'."),
				*Class.GetName());
			return;
		}

		FString NormalizedClassPath;
		if (!TryGetNormalizedClassPath(Class, NormalizedClassPath))
		{
			return;
		}
		const RowHandle ClassRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedClassPath));
		if (ClassRow == InvalidRowHandle || !Storage.IsRowAvailable(ClassRow))
		{
			return;
		}

		TArray<FString> MemberNames;
		if (!TryGetPrefabMemberNames(Class, MemberNames))
		{
			return;
		}

		TSet<FString> DesiredKeys;
		DesiredKeys.Reserve(MemberNames.Num());
		for (const FString& MemberName : MemberNames)
		{
			DesiredKeys.Add(SeedPrefabMemberRow(
				Storage, FieldTable, ChildOfRelation, ClassRow, NormalizedClassPath, MemberName));
		}

		// Field rows whose member left the CDO are removed. The compiler path never prunes
		// them (the mirror only appends), so edit-time removal has to happen here.
		TArray<RowHandle> ChildRows;
		Storage.GetRelationSubjects(ChildOfRelation, ClassRow, ChildRows);
		for (const RowHandle ChildRow : ChildRows)
		{
			if (!Storage.HasColumns<FVersePathKindFieldTag>(ChildRow))
			{
				continue;
			}
			const FVersePathRegistryHandleColumn* Handle = Storage.GetColumn<FVersePathRegistryHandleColumn>(ChildRow);
			if (Handle && (Handle->Index != 0 || Handle->Generation != 0))
			{
				continue;
			}
			const FVersePathNameSegmentColumn* NameSegment = Storage.GetColumn<FVersePathNameSegmentColumn>(ChildRow);
			if (!NameSegment || NameSegment->NameSegment.IsNone())
			{
				continue;
			}
			const FString ChildKey = NormalizeVersePathForLookup(
				NormalizedClassPath + TEXT("/") + NameSegment->NameSegment.ToString());
			if (DesiredKeys.Contains(ChildKey))
			{
				continue;
			}

			const FName GrantRelationNames[] = {
				VersePathGrantsReadAccessRelationName,
				VersePathGrantsWriteAccessRelationName,
				VersePathGrantsConstructionAccessRelationName};
			bool bIsGrantTarget = false;
			for (const FName& RelationName : GrantRelationNames)
			{
				const RelationTypeHandle GrantRelation = Storage.FindRelationType(RelationName);
				if (GrantRelation != InvalidRelationTypeHandle && Storage.HasRelationSubject(GrantRelation, ChildRow))
				{
					bIsGrantTarget = true;
					break;
				}
			}
			if (bIsGrantTarget)
			{
				continue;
			}

			// Grandchildren die with the stale row through the ChildOf cascade
			// Unmap their keys first, the same way RemoveVersePathClassRow does before its RemoveRow.
			VersePathRowUtils::ForEachDescendantKey(Storage, ChildOfRelation, ChildRow, ChildKey, ChildKey,
				[&Storage](RowHandle DescendantRow, const FString& Key, const FString& /*NewKey*/)
				{
					if (Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(Key)) == DescendantRow)
					{
						Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(Key));
					}
				});
			if (Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(ChildKey)) == ChildRow)
			{
				Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(ChildKey));
			}
			Storage.RemoveRow(ChildRow);
		}
	}

	RowHandle RenameVersePathClassRow(ICoreProvider& Storage, FStringView OldVersePath, const UClass& Class)
	{
		using namespace VersePathClassRowPrivate;

		const TableHandle DomainTable = Storage.FindTable(VersePathDomainTableName);
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		if (DomainTable == InvalidTableHandle || ChildOfRelation == InvalidRelationTypeHandle)
		{
			UE_LOG(LogTedsVersePathSync, Verbose,
				TEXT("RenameVersePathClassRow: tables are not registered yet, skipping '%s'."),
				*Class.GetName());
			return InvalidRowHandle;
		}

		FString NewPath;
		if (!TryGetNormalizedClassPath(Class, NewPath))
		{
			return InvalidRowHandle;
		}
		const FString OldPath = NormalizeVersePathForLookup(OldVersePath);

		if (OldPath == NewPath)
		{
			return Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(OldPath));
		}

		const RowHandle SourceRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(OldPath));
		if (SourceRow == InvalidRowHandle || !Storage.IsRowAvailable(SourceRow))
		{
			// Clear a dead mapping; the caller decides whether to create a fresh row.
			if (SourceRow != InvalidRowHandle)
			{
				Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(OldPath));
			}
			return InvalidRowHandle;
		}

		// Check the destination before unmapping the old path.
		const RowHandle DestinationRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NewPath));
		if (DestinationRow != InvalidRowHandle && DestinationRow != SourceRow
			&& Storage.IsRowAvailable(DestinationRow))
		{
			UE_LOG(LogTedsVersePathSync, Warning,
				TEXT("RenameVersePathClassRow: destination '%s' is already occupied by a different row, refusing to rename '%s'."),
				*NewPath, *OldPath);
			return InvalidRowHandle;
		}

		Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(OldPath));
		if (DestinationRow != InvalidRowHandle)
		{
			Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NewPath));
		}
		Storage.MapRow(VersePathMappingDomain, FMapKey(NewPath), SourceRow);

		if (FVersePathNameSegmentColumn* NameSegment = Storage.GetColumn<FVersePathNameSegmentColumn>(SourceRow))
		{
			NameSegment->NameSegment = FName(VersePathRowUtils::GetVersePathLastSegment(NewPath));
		}
		VersePathRowUtils::EnsureAncestorChain(Storage, DomainTable, ChildOfRelation, NewPath, SourceRow);

		// A cross plugin move can change the owning plugin's Verse scope in either direction.
		if (OwningPluginIsInternalUser(Class) || HasEpicInternalAncestor(Storage, ChildOfRelation, SourceRow))
		{
			Storage.AddColumn<FVersePathEpicInternalTag>(SourceRow);
		}
		else
		{
			Storage.RemoveColumn<FVersePathEpicInternalTag>(SourceRow);
		}

		// Descendant rows keep their ChildOf edges through the rename.
		VersePathRowUtils::ForEachDescendantKey(Storage, ChildOfRelation, SourceRow, OldPath, NewPath,
			[&Storage](RowHandle DescendantRow, const FString& OldKey, const FString& NewKey)
			{
				if (Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(OldKey)) != DescendantRow)
				{
					return;
				}
				Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(OldKey));

				const RowHandle OccupyingRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NewKey));
				if (OccupyingRow != InvalidRowHandle && OccupyingRow != DescendantRow
					&& Storage.IsRowAvailable(OccupyingRow))
				{
					UE_LOG(LogTedsVersePathSync, Warning,
						TEXT("RenameVersePathClassRow: descendant destination '%s' is already occupied by a different row, dropping the old mapping without remapping."),
						*NewKey);
					return;
				}
				if (OccupyingRow != InvalidRowHandle)
				{
					Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NewKey));
				}
				Storage.MapRow(VersePathMappingDomain, FMapKey(NewKey), DescendantRow);
			});

		return SourceRow;
	}

	void RemoveVersePathClassRow(ICoreProvider& Storage, FStringView VersePath)
	{
		const FString NormalizedPath = NormalizeVersePathForLookup(VersePath);
		const RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		if (Row == InvalidRowHandle || !Storage.IsRowAvailable(Row))
		{
			return;
		}

		// Only class rows are removed.
		if (!Storage.HasColumns<FVersePathKindClassTag>(Row))
		{
			return;
		}

		// A compile-adopted row (non-zero registry handle) is left alone.
		const FVersePathRegistryHandleColumn* Handle = Storage.GetColumn<FVersePathRegistryHandleColumn>(Row);
		if (Handle && (Handle->Index != 0 || Handle->Generation != 0))
		{
			return;
		}

		// A row targeted by any grant relation is left in place and a new asset at the same path reuses it.
		const FName GrantRelationNames[] = {
			VersePathGrantsReadAccessRelationName,
			VersePathGrantsWriteAccessRelationName,
			VersePathGrantsConstructionAccessRelationName};
		for (const FName& RelationName : GrantRelationNames)
		{
			const RelationTypeHandle GrantRelation = Storage.FindRelationType(RelationName);
			if (GrantRelation != InvalidRelationTypeHandle && Storage.HasRelationSubject(GrantRelation, Row))
			{
				return;
			}
		}

		// Descendant rows die with the class row through the ChildOf cascade, but their key
		// mappings do not. Unmap them while the rows still exist to compare against.
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		VersePathRowUtils::ForEachDescendantKey(Storage, ChildOfRelation, Row, NormalizedPath, NormalizedPath,
			[&Storage](RowHandle DescendantRow, const FString& Key, const FString& /*NewKey*/)
			{
				if (Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(Key)) == DescendantRow)
				{
					Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(Key));
				}
			});

		Storage.RemoveRow(Row);
		Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NormalizedPath));
	}
}
