// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsVersePathClassRow.h"

#include "Containers/Set.h"
#include "Containers/VersePath.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PathViews.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathRegistry.h"
#include "TedsVersePathRegistryColumns.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "VersePathRowUtils.h"

namespace UE::Editor::DataStorage::VersePathClassRow::Private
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

	// Creates or refreshes the field row for one prefab CDO member and returns its mapping key, built the same way as the keys the rename
	// and remove walks recompute. A row a Verse compile owns is left alone.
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
			if (VersePathRowUtils::HasVersePathRegistryHandle(Storage, MemberRow))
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

	// Collects prefab member names from the class CDO the same way the Verse compile does (FVersePathInjection::PopulatePrefabRegistry).
	// Returns false when the class isn't a prefab or has no CDO.
	bool TryGetPrefabMemberNames(const UClass& Class, TArray<FString>& OutMemberNames)
	{
		FProperty* OwnedEntitiesProperty = Class.FindPropertyByName(FName("OwnedEntities"));
		FProperty* ComponentsProperty = Class.FindPropertyByName(FName("Components"));
		if (!OwnedEntitiesProperty || !ComponentsProperty)
		{
			return false;
		}

		const UObject* ClassDefaultObject = Class.GetDefaultObject(/*bCreateIfNeeded=*/ false);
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
	TValueOrError<bool, UE::UnifiedError::FError> IsEpicInternalAccessAllowedForClass(ICoreProvider& Storage, const UClass& Class)
	{
		using namespace VersePathClassRow::Private;

		// A live row already holds the answer, whichever compile or editor path tagged it.
		const RowHandle Row = ResolveClassVersePathRow(Storage, Class).GetValueOr(FTedsRowHandle{});
		if (Row != InvalidRowHandle)
		{
			return IsEpicInternalAccessAllowed(Storage, Row);
		}

		if (OwningPluginIsInternalUser(Class))
		{
			return MakeValue(true);
		}

		FString NormalizedPath;
		if (!TryGetNormalizedClassPath(Class, NormalizedPath))
		{
			return MakeError(VersePathRegistry::InvalidVersePath(Class.GetPathName()));
		}
		return MakeValue(VersePathRowUtils::IsEpicInternalAccessAllowedForPath(Storage, NormalizedPath));
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> CreateVersePathClassRow(
		ICoreProvider& Storage, const UClass& Class, const FVersePathClassRowParams& Params)
	{
		using namespace VersePathClassRow::Private;

		// The field table is checked too, so the member sync at the end can't fail after the row is made.
		const TableHandle ClassTable = Storage.FindTable(VersePathClassTableName);
		const TableHandle DomainTable = Storage.FindTable(VersePathDomainTableName);
		const TableHandle ModuleTable = Storage.FindTable(VersePathModuleTableName);
		const TableHandle FieldTable = Storage.FindTable(VersePathFieldTableName);
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ClassTable == InvalidTableHandle || DomainTable == InvalidTableHandle || ModuleTable == InvalidTableHandle
			|| FieldTable == InvalidTableHandle || ChildOfRelation == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		FString NormalizedPath;
		if (!TryGetNormalizedClassPath(Class, NormalizedPath))
		{
			return MakeError(VersePathRegistry::InvalidVersePath(Class.GetPathName()));
		}

		bool bAllocatedNewRow = false;
		RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		if (Row != InvalidRowHandle && Storage.IsRowAvailable(Row))
		{
			if (Storage.HasColumns<FVersePathKindClassTag>(Row))
			{
				// A row a Verse compile owns is returned untouched; any other class row has Params set below.
				if (VersePathRowUtils::HasVersePathRegistryHandle(Storage, Row))
				{
					return MakeValue(Row);
				}
			}
			else if (VersePathRowUtils::IsStubRow(Storage, Row))
			{
				// A stub may lack either access column, so add both before changing its kind.
				Storage.AddColumn(Row, FVersePathReadAccessColumn{.ReadAccess = Params.ReadAccess});
				Storage.AddColumn(Row, FVersePathConstructorAccessColumn{.ConstructorAccess = Params.ConstructorAccess});

				const UScriptStruct* ToAdd[] = {FVersePathKindClassTag::StaticStruct()};
				const UScriptStruct* ToRemove[] = {
					FVersePathKindDomainTag::StaticStruct(), FVersePathKindModuleTag::StaticStruct(), FVersePathKindUndeterminedTag::StaticStruct()};
				Storage.AddRemoveColumns(Row, ToAdd, ToRemove);
			}
			else
			{
				return MakeError(VersePathRegistry::VersePathOccupied(NormalizedPath));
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
			return MakeError(VersePathRegistry::NotAClassRow(NormalizedPath));
		}

		if (FVersePathNameSegmentColumn* NameSegment = Storage.GetColumn<FVersePathNameSegmentColumn>(Row))
		{
			NameSegment->NameSegment = FName(VersePathRowUtils::GetVersePathLastSegment(NormalizedPath));
		}
		ReadAccess->ReadAccess = Params.ReadAccess;
		ConstructorAccess->ConstructorAccess = Params.ConstructorAccess;

		if (Class.HasAnyClassFlags(CLASS_Abstract))
		{
			Storage.AddColumn<FVersePathIsAbstractTag>(Row);
		}
		else
		{
			Storage.RemoveColumn<FVersePathIsAbstractTag>(Row);
		}

		// The ancestor chain has to exist before the Epic internal check walks it.
		VersePathRowUtils::EnsureAncestorChain(Storage, DomainTable, ModuleTable, ChildOfRelation, NormalizedPath, Row);

		// Re-evaluated rather than only added, because a promoted stub may carry a tag that no longer holds.
		if (OwningPluginIsInternalUser(Class) || HasEpicInternalAncestor(Storage, ChildOfRelation, Row))
		{
			Storage.AddColumn<FVersePathEpicInternalTag>(Row);
		}
		else
		{
			Storage.RemoveColumn<FVersePathEpicInternalTag>(Row);
		}

		// After the Epic internal tag, which decides whether epic_internal scopes can be granted.
		for (const EVersePathAccessSetting Verb : { EVersePathAccessSetting::Read, EVersePathAccessSetting::Construct })
		{
			const TArray<FString>& GrantPaths = (Verb == EVersePathAccessSetting::Read) ? Params.ReadGrantPaths : Params.ConstructGrantPaths;
			TValueOrError<TArray<FString>, UE::UnifiedError::FError> GrantResult = SetVersePathAccessGrants(Storage, Row, Verb, GrantPaths);
			if (GrantResult.HasError())
			{
				UE_LOGF(LogTedsVersePathSync, Warning, "CreateVersePathClassRow: grants not applied to '%ls'. %ls",
					*NormalizedPath, *GrantResult.GetError().CreateErrorMessage().ToString());
			}
			else if (!GrantResult.GetValue().IsEmpty())
			{
				UE_LOGF(LogTedsVersePathSync, Warning, "CreateVersePathClassRow: dropped grant paths on '%ls': %ls",
					*NormalizedPath, *FString::Join(GrantResult.GetValue(), TEXT(", ")));
			}
		}

		// SetVersePathAccessGrants tags the row authored, so Params.bAuthored is applied after it. Removed when not authored, so
		// promoting a previously authored stub cannot keep a stale tag.
		if (Params.bAuthored)
		{
			Storage.AddColumn<FVersePathAccessAuthoredTag>(Row);
		}
		else
		{
			Storage.RemoveColumn<FVersePathAccessAuthoredTag>(Row);
		}

		// Skipped silently when the superclass has no row yet, since a later compile creates it.
		if (const UClass* SuperClass = Class.GetSuperClass())
		{
			FString NormalizedSuperPath;
			if (TryGetNormalizedClassPath(*SuperClass, NormalizedSuperPath))
			{
				const RowHandle SuperRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedSuperPath));
				if (Storage.IsRowAvailable(SuperRow))
				{
					const RelationTypeHandle SubClassRelation = Storage.FindRelationType(VersePathSubClassRelationName);
					VersePathRowUtils::DestroyThenCreateExclusiveRelation(Storage, SubClassRelation, Row, SuperRow);
				}
			}
		}

		// The asset factory adds CDO members before any Verse compile runs, so without this a new prefab has no member rows.
		TValueOrError<void, UE::UnifiedError::FError> SyncResult = SyncVersePathClassMemberRows(Storage, Class);
		if (SyncResult.HasError())
		{
			UE_LOGF(LogTedsVersePathSync, Warning, "CreateVersePathClassRow: member rows not synced for '%ls'. %ls",
				*NormalizedPath, *SyncResult.GetError().CreateErrorMessage().ToString());
		}
		return MakeValue(Row);
	}

	TValueOrError<void, UE::UnifiedError::FError> SyncVersePathClassMemberRows(ICoreProvider& Storage, const UClass& Class)
	{
		using namespace VersePathClassRow::Private;

		const TableHandle FieldTable = Storage.FindTable(VersePathFieldTableName);
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		if (FieldTable == InvalidTableHandle || ChildOfRelation == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		FString NormalizedClassPath;
		if (!TryGetNormalizedClassPath(Class, NormalizedClassPath))
		{
			return MakeError(VersePathRegistry::InvalidVersePath(Class.GetPathName()));
		}
		const RowHandle ClassRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedClassPath));
		if (ClassRow == InvalidRowHandle || !Storage.IsRowAvailable(ClassRow))
		{
			return MakeValue();
		}

		TArray<FString> MemberNames;
		if (!TryGetPrefabMemberNames(Class, MemberNames))
		{
			return MakeValue();
		}

		TSet<FString> DesiredKeys;
		DesiredKeys.Reserve(MemberNames.Num());
		for (const FString& MemberName : MemberNames)
		{
			DesiredKeys.Add(SeedPrefabMemberRow(
				Storage, FieldTable, ChildOfRelation, ClassRow, NormalizedClassPath, MemberName));
		}

		// A Verse compile never removes member rows, so a member that left the CDO is removed here.
		TArray<RowHandle> ChildRows;
		Storage.GetRelationSubjects(ChildOfRelation, ClassRow, ChildRows);
		for (const RowHandle ChildRow : ChildRows)
		{
			if (!Storage.HasColumns<FVersePathKindFieldTag>(ChildRow))
			{
				continue;
			}
			if (VersePathRowUtils::HasVersePathRegistryHandle(Storage, ChildRow))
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
		return MakeValue();
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> RenameVersePathClassRow(
		ICoreProvider& Storage, FStringView OldVersePath, const UClass& Class)
	{
		using namespace VersePathClassRow::Private;

		const TableHandle DomainTable = Storage.FindTable(VersePathDomainTableName);
		const TableHandle ModuleTable = Storage.FindTable(VersePathModuleTableName);
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		if (DomainTable == InvalidTableHandle || ModuleTable == InvalidTableHandle || ChildOfRelation == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		FString NewPath;
		if (!TryGetNormalizedClassPath(Class, NewPath))
		{
			return MakeError(VersePathRegistry::InvalidVersePath(Class.GetPathName()));
		}
		const FString OldPath = NormalizeVersePathForLookup(OldVersePath);

		const RowHandle SourceRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(OldPath));
		if (SourceRow == InvalidRowHandle || !Storage.IsRowAvailable(SourceRow))
		{
			// Clear a dead mapping; the caller decides whether to create a fresh row.
			if (SourceRow != InvalidRowHandle)
			{
				Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(OldPath));
			}
			return MakeValue(FTedsRowHandle{});
		}

		// Only a class row moves; a module or other definition at OldVersePath is left alone.
		if (!Storage.HasColumns<FVersePathKindClassTag>(SourceRow))
		{
			return MakeError(VersePathRegistry::NotAClassRow(OldPath));
		}

		if (OldPath == NewPath)
		{
			return MakeValue(SourceRow);
		}

		// Check the destination before unmapping the old path.
		const RowHandle DestinationRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NewPath));
		if (DestinationRow != InvalidRowHandle && DestinationRow != SourceRow
			&& Storage.IsRowAvailable(DestinationRow))
		{
			return MakeError(VersePathRegistry::VersePathOccupied(NewPath));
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
		VersePathRowUtils::EnsureAncestorChain(Storage, DomainTable, ModuleTable, ChildOfRelation, NewPath, SourceRow);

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
					UE_LOGF(LogTedsVersePathSync, Warning,
						"RenameVersePathClassRow: descendant destination '%ls' is already occupied by a different row, dropping the old mapping without remapping.",
						*NewKey);
					return;
				}
				if (OccupyingRow != InvalidRowHandle)
				{
					Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NewKey));
				}
				Storage.MapRow(VersePathMappingDomain, FMapKey(NewKey), DescendantRow);
			});

		return MakeValue(SourceRow);
	}

	TValueOrError<void, UE::UnifiedError::FError> RemoveVersePathClassRow(ICoreProvider& Storage, FStringView VersePath)
	{
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ChildOfRelation == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		const FString NormalizedPath = NormalizeVersePathForLookup(VersePath);
		const RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		if (Row == InvalidRowHandle || !Storage.IsRowAvailable(Row))
		{
			return MakeValue();
		}

		if (!Storage.HasColumns<FVersePathKindClassTag>(Row))
		{
			return MakeError(VersePathRegistry::NotAClassRow(NormalizedPath));
		}

		// A row a Verse compile owns is left alone.
		if (VersePathRowUtils::HasVersePathRegistryHandle(Storage, Row))
		{
			return MakeValue();
		}

		// Descendant rows die with the class row through the ChildOf cascade, but their key
		// mappings do not. Unmap them while the rows still exist to compare against.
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
		return MakeValue();
	}
}
