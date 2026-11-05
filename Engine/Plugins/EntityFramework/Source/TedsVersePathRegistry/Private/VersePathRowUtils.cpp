// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePathRowUtils.h"

#include "Algo/Reverse.h"
#include "Containers/Array.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "IVerseAccessSpecifierProvider.h"

namespace UE::Editor::DataStorage::VersePathRowUtils
{
	FStringView GetVersePathLastSegment(FStringView Path)
	{
		const int32 LastSep = FindLastVersePathSeparator(Path);
		return LastSep == INDEX_NONE ? Path : Path.RightChop(LastSep + 1);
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

	RowHandle EnsureStubRow(ICoreProvider& Storage, TableHandle StubTable, FStringView NormalizedPath)
	{
		RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		if (Row != InvalidRowHandle)
		{
			return Row;
		}

		Row = Storage.AddRow(StubTable);
		if (GTedsVprLogPathInterning != 0)
		{
			UE_LOGF(LogTedsVersePathSync, Log,
				"Intern[EnsureStubRow]: path='%ls' len=%d",
				*FString(NormalizedPath), NormalizedPath.Len());
		}
		Storage.MapRow(VersePathMappingDomain, FMapKey(FString(NormalizedPath)), Row);

		const FStringView Segment = GetVersePathLastSegment(NormalizedPath);
		Storage.AddColumn(Row, FVersePathNameSegmentColumn{.NameSegment = FName(Segment)});

		// Hardcoded list mirrors Solaris SemanticProgram.cpp. Compared case-insensitively
		// because stub paths are domain-normalized to lowercase by NormalizeVersePath.
		if (Segment.Equals(TEXTVIEW("Verse.org"), ESearchCase::IgnoreCase) ||
			Segment.Equals(TEXTVIEW("UnrealEngine.com"), ESearchCase::IgnoreCase) ||
			Segment.Equals(TEXTVIEW("Fortnite.com"), ESearchCase::IgnoreCase))
		{
			Storage.AddColumn<FVersePathEpicInternalTag>(Row);
		}
		return Row;
	}

	RowHandle EnsureRootRow(ICoreProvider& Storage)
	{
		if (const RowHandle ExistingRoot = GetVersePathRootRow(Storage); ExistingRoot != InvalidRowHandle)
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
		TableHandle StubTable,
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
			EnsureStubRow(Storage, StubTable, AncPath);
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

	namespace Private
	{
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
