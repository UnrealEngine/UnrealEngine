// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePathRowUtils.h"

#include "Algo/Reverse.h"
#include "Containers/Array.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/Char.h"
#include "Misc/StringBuilder.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathRegistry.h"
#include "TedsVersePathRegistryColumns.h"

namespace UE::Editor::DataStorage::VersePathRowUtils::Private
{
	// The domains the Verse compiler treats as epic_internal scopes; see CSemanticProgram::_EpicInternalModulePrefixes. Ignores case because
	// lookup keys lowercase the domain.
	bool IsEpicInternalScopeDomain(FStringView DomainSegment)
	{
		return DomainSegment.Equals(TEXTVIEW("Verse.org"), ESearchCase::IgnoreCase)
			|| DomainSegment.Equals(TEXTVIEW("UnrealEngine.com"), ESearchCase::IgnoreCase)
			|| DomainSegment.Equals(TEXTVIEW("Fortnite.com"), ESearchCase::IgnoreCase)
			|| DomainSegment.Equals(TEXTVIEW("Script"), ESearchCase::IgnoreCase);
	}

	// The first segment of Path, e.g. "Fortnite.com" for "/Fortnite.com/Devices".
	FStringView GetVersePathDomainSegment(FStringView Path)
	{
		const FStringView Rest = Path.StartsWith(TEXT('/')) ? Path.RightChop(1) : Path;
		int32 SlashIndex = INDEX_NONE;
		return Rest.FindChar(TEXT('/'), SlashIndex) ? Rest.Left(SlashIndex) : Rest;
	}

	void ForEachDescendantKeyRecursive(
		ICoreProvider& Storage,
		RelationTypeHandle ChildOfRelation,
		RowHandle Row,
		const FString& OldPath,
		const FString& NewPath,
		int32 Depth,
		TFunctionRef<void(RowHandle, const FString&, const FString&)> Visitor)
	{
		if (Depth >= VersePathMaxAncestorDepth)
		{
			return;
		}

		TArray<RowHandle> Children;
		Storage.GetRelationSubjects(ChildOfRelation, Row, Children);
		for (const RowHandle Child : Children)
		{
			const FVersePathNameSegmentColumn* NameSegment = Storage.GetColumn<FVersePathNameSegmentColumn>(Child);
			if (!NameSegment || NameSegment->NameSegment.IsNone())
			{
				continue;
			}
			const FString SegmentString = NameSegment->NameSegment.ToString();
			const FString OldKey = NormalizeVersePathForLookup(OldPath + TEXT("/") + SegmentString);
			const FString NewKey = NormalizeVersePathForLookup(NewPath + TEXT("/") + SegmentString);
			Visitor(Child, OldKey, NewKey);
			ForEachDescendantKeyRecursive(Storage, ChildOfRelation, Child, OldKey, NewKey, Depth + 1, Visitor);
		}
	}
} // namespace UE::Editor::DataStorage::VersePathRowUtils::Private

namespace UE::Editor::DataStorage::VersePathRowUtils
{
	bool IsVersePathRow(const ICoreProvider& Storage, RowHandle Row)
	{
		return Storage.IsRowAvailable(Row) && Storage.HasColumns<FVersePathNameSegmentColumn>(Row);
	}

	bool HasVersePathRegistryHandle(ICoreProvider& Storage, RowHandle Row)
	{
		const FVersePathRegistryHandleColumn* Handle = Storage.IsRowAvailable(Row) ? Storage.GetColumn<FVersePathRegistryHandleColumn>(Row) : nullptr;
		return Handle != nullptr && (Handle->Index != 0 || Handle->Generation != 0);
	}

	FStringView GetVersePathLastSegment(FStringView Path)
	{
		const int32 LastSep = FindLastVersePathSeparator(Path);
		return LastSep == INDEX_NONE ? Path : Path.RightChop(LastSep + 1);
	}

	void BuildVersePathLookupKey(FStringView Path, FStringBuilderBase& OutKey)
	{
		OutKey.Reset();
		OutKey.Append(Path);
		TCHAR* Key = OutKey.GetData();
		const int32 KeyLen = OutKey.Len();

		// Lowercase the domain (between the leading '/' and the next one), as FVersePath::MakeKeyString does.
		if (KeyLen > 0 && Key[0] == TEXT('/'))
		{
			for (int32 Index = 1; Index < KeyLen && Key[Index] != TEXT('/'); ++Index)
			{
				Key[Index] = FChar::ToLower(Key[Index]);
			}
		}

		const int32 LastSep = FindLastVersePathSeparator(OutKey.ToView());
		if (LastSep != INDEX_NONE)
		{
			Key[LastSep] = TEXT('/');
		}
	}

	RowHandle DestroyThenCreateExclusiveRelation(
		ICoreProvider& Storage,
		RelationTypeHandle RelationType,
		RowHandle Subject,
		RowHandle Object)
	{
		if (RelationType == InvalidRelationTypeHandle
			|| Subject == InvalidRowHandle
			|| Object == InvalidRowHandle)
		{
			return InvalidRowHandle;
		}

		const FTedsRelationTraits* Traits = Storage.GetRelationTypeTraits(RelationType);
		const bool bObjectExclusive = Traits ? Traits->Object.bExclusive : false;
		const bool bSubjectExclusive = Traits ? Traits->Subject.bExclusive : false;

		if (bObjectExclusive)
		{
			const RowHandle ExistingObject = Storage.GetRelationObject(RelationType, Subject);
			if (ExistingObject != InvalidRowHandle)
			{
				if (ExistingObject == Object)
				{
					return InvalidRowHandle;
				}
				Storage.DestroyRelation(RelationType, Subject, ExistingObject);
			}
		}

		if (bSubjectExclusive)
		{
			const RowHandle ExistingSubject = Storage.GetRelationSubject(RelationType, Object);
			if (ExistingSubject != InvalidRowHandle && ExistingSubject != Subject)
			{
				Storage.DestroyRelation(RelationType, ExistingSubject, Object);
			}
		}

		return Storage.CreateRelation(RelationType, Subject, Object);
	}

	void ClearRelationsWhereSubject(ICoreProvider& Storage, RelationTypeHandle RelationType, RowHandle Row)
	{
		if (RelationType == InvalidRelationTypeHandle || Row == InvalidRowHandle)
		{
			return;
		}
		TArray<RowHandle> Existing;
		Storage.GetRelationObjects(RelationType, Row, Existing);
		for (const RowHandle Object : Existing)
		{
			Storage.DestroyRelation(RelationType, Row, Object);
		}
	}

	bool AddGrantRelation(ICoreProvider& Storage, RelationTypeHandle GrantRelation, RowHandle Subject, RowHandle Grantee)
	{
		if (Grantee == InvalidRowHandle || Grantee == Subject)
		{
			return false;
		}
		if (Storage.HasRelation(GrantRelation, Subject, Grantee))
		{
			return false;
		}
		Storage.CreateRelation(GrantRelation, Subject, Grantee);
		return true;
	}

	RowHandle FindOrAddStubRow(ICoreProvider& Storage, TableHandle DomainTable, TableHandle ModuleTable, FStringView NormalizedPath)
	{
		RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		if (Storage.IsRowAvailable(Row))
		{
			return Row;
		}
		// Removing a row leaves its descendants' mappings behind, so drop a mapping to a dead row instead of reusing it.
		if (Row != InvalidRowHandle)
		{
			Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		}

		// Only a top-level row is a domain; anything deeper is almost always a folder module.
		const bool bIsDomainRow = FindLastVersePathSeparator(NormalizedPath) == 0;
		const TableHandle StubTable = bIsDomainRow ? DomainTable : ModuleTable;
		if (StubTable == InvalidTableHandle)
		{
			return InvalidRowHandle;
		}

		Row = Storage.AddRow(StubTable);
		if (GTedsVprLogPathInterning != 0)
		{
			UE_LOGF(LogTedsVersePathSync, Log,
				"Intern[FindOrAddStubRow]: path='%ls' len=%d",
				*FString(NormalizedPath), NormalizedPath.Len());
		}
		Storage.MapRow(VersePathMappingDomain, FMapKey(FString(NormalizedPath)), Row);

		const FStringView Segment = GetVersePathLastSegment(NormalizedPath);
		Storage.AddColumn(Row, FVersePathNameSegmentColumn{.NameSegment = FName(Segment)});

		// A deeper row with an Epic domain's name, such as a user module called Script, is not that domain.
		if (bIsDomainRow && Private::IsEpicInternalScopeDomain(Segment))
		{
			Storage.AddColumn<FVersePathEpicInternalTag>(Row);
		}
		return Row;
	}

	bool IsStubRow(ICoreProvider& Storage, RowHandle Row)
	{
		if (!Storage.IsRowAvailable(Row) || HasVersePathRegistryHandle(Storage, Row))
		{
			return false;
		}
		return Storage.HasColumns<FVersePathKindDomainTag>(Row) || Storage.HasColumns<FVersePathKindModuleTag>(Row)
			|| Storage.HasColumns<FVersePathKindUndeterminedTag>(Row);
	}

	bool IsEpicInternalAccessAllowedForPath(ICoreProvider& Storage, FStringView NormalizedPath)
	{
		// A row under an Epic domain always ends up linked to the tagged domain row, so the domain alone decides.
		if (Private::IsEpicInternalScopeDomain(Private::GetVersePathDomainSegment(NormalizedPath)))
		{
			return true;
		}

		// Any missing rows would be created untagged, so the nearest row that already exists decides, e.g. an InternalUser package root.
		FStringView Remaining = NormalizedPath;
		while (!Remaining.IsEmpty())
		{
			const RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(Remaining));
			if (Storage.IsRowAvailable(Row))
			{
				return IsEpicInternalAccessAllowed(Storage, Row).GetValueOr(false);
			}
			const int32 Sep = FindLastVersePathSeparator(Remaining);
			if (Sep <= 0)
			{
				return false;
			}
			Remaining = Remaining.Left(Sep);
		}
		return false;
	}

	RowHandle EnsureRootRow(ICoreProvider& Storage)
	{
		if (const RowHandle ExistingRoot = GetVersePathRootRow(Storage).GetValueOr(FTedsRowHandle{}); ExistingRoot != InvalidRowHandle)
		{
			return ExistingRoot;
		}

		const TableHandle VersePathTable = Storage.FindTable(VersePathTableName);
		if (VersePathTable == InvalidTableHandle)
		{
			return InvalidRowHandle;
		}

		const RowHandle RootRow = Storage.AddRow(VersePathTable);
		Storage.AddColumn<FVersePathKindRootTag>(RootRow);
		Storage.AddColumn(RootRow, FVersePathNameSegmentColumn{ .NameSegment = FName(RootVersePath) });
		Storage.MapRow(VersePathMappingDomain, FMapKey(FString(RootVersePath)), RootRow);
		return RootRow;
	}

	void EnsureAncestorChain(
		ICoreProvider& Storage,
		TableHandle DomainTable,
		TableHandle ModuleTable,
		RelationTypeHandle ChildOfRelation,
		FStringView NormalizedPath,
		RowHandle LeafRow)
	{
		// Collect all ancestor path strings from root toward the leaf.
		TArray<FString, TInlineAllocator<8>> AncestorPaths;
		{
			FStringView Remaining = NormalizedPath;
			while (true)
			{
				const int32 Sep = FindLastVersePathSeparator(Remaining);
				if (Sep <= 0)
				{
					break;
				}
				AncestorPaths.Add(FString(Remaining.Left(Sep)));
				Remaining = Remaining.Left(Sep);
			}
			Algo::Reverse(AncestorPaths);
		}

		// Ensure all ancestor stub rows exist, from root toward leaf.
		for (const FString& AncPath : AncestorPaths)
		{
			FindOrAddStubRow(Storage, DomainTable, ModuleTable, AncPath);
		}

		// Wire ChildOf relations from leaf up through ancestors.
		// Each row points ChildOf to its immediate parent.
		RowHandle ChildRow = LeafRow;
		for (int32 i = AncestorPaths.Num() - 1; i >= 0; --i)
		{
			const RowHandle ParentRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(AncestorPaths[i]));
			if (ParentRow == InvalidRowHandle)
			{
				ChildRow = InvalidRowHandle;
				break;
			}

			const RowHandle ExistingParent = Storage.GetRelationObject(ChildOfRelation, ChildRow);
			if (ExistingParent != ParentRow)
			{
				DestroyThenCreateExclusiveRelation(Storage, ChildOfRelation, ChildRow, ParentRow);
			}

			ChildRow = ParentRow;
		}

		// The top of every chain sits under the root, replacing any parent left from an old path
		const RowHandle RootRow = EnsureRootRow(Storage);
		if (ChildRow != InvalidRowHandle && RootRow != InvalidRowHandle && ChildRow != RootRow
			&& Storage.GetRelationObject(ChildOfRelation, ChildRow) != RootRow)
		{
			DestroyThenCreateExclusiveRelation(Storage, ChildOfRelation, ChildRow, RootRow);
		}
	}

	void ForEachDescendantKey(
		ICoreProvider& Storage,
		RelationTypeHandle ChildOfRelation,
		RowHandle Row,
		FStringView OldPath,
		FStringView NewPath,
		TFunctionRef<void(RowHandle DescendantRow, const FString& OldKey, const FString& NewKey)> Visitor)
	{
		if (ChildOfRelation == InvalidRelationTypeHandle || Row == InvalidRowHandle)
		{
			return;
		}
		Private::ForEachDescendantKeyRecursive(
			Storage, ChildOfRelation, Row, FString(OldPath), FString(NewPath), /*Depth*/ 0, Visitor);
	}
} // namespace UE::Editor::DataStorage::VersePathRowUtils
