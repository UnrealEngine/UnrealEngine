// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVerseAccessSpecifierProvider.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/Char.h"

namespace UE::Editor::DataStorage
{
	int32 FindLastVersePathSeparator(FStringView Path)
	{
		int32 SlashCount = 0;
		for (TCHAR Ch : Path)
		{
			if (Ch == TEXT('/'))
			{
				++SlashCount;
			}
		}
		for (int32 Index = Path.Len() - 1; Index >= 0; --Index)
		{
			if (Path[Index] == TEXT('/'))
			{
				return Index;
			}
			if (Path[Index] == TEXT('.') && SlashCount >= 2)
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	const FName VerseAccessSpecifierFeatureName = "EditorDataStorageVerseAccessSpecifier";

	const FName VersePathMappingDomain = "VersePathDomain";
	const FName VersePathTableName = "VersePathTable";
	const FName VersePathDomainTableName = "VersePathDomainTable";
	const FName VersePathModuleTableName = "VersePathModuleTable";
	const FName VersePathClassTableName = "VersePathClassTable";
	const FName VersePathInterfaceTableName = "VersePathInterfaceTable";
	const FName VersePathFunctionTableName = "VersePathFunctionTable";
	const FName VersePathFieldTableName = "VersePathFieldTable";
	const FName VersePathAliasTableName = "VersePathAliasTable";
	const FName VersePathChildOfRelationName = "VersePathChildOf";
	const FName VersePathSubClassRelationName = "VersePathSubClass";
	const FName VersePathImplementsRelationName = "VersePathImplements";
	const FName VersePathGrantsReadAccessRelationName = "VersePathGrantsReadAccess";
	const FName VersePathGrantsWriteAccessRelationName = "VersePathGrantsWriteAccess";
	const FName VersePathGrantsConstructionAccessRelationName = "VersePathGrantsConstructionAccess";

	IVerseAccessSpecifierProvider* GetVerseAccessSpecifierProvider()
	{
		return GetMutableDataStorageFeature<IVerseAccessSpecifierProvider>(VerseAccessSpecifierFeatureName);
	}

	FString GetVersePathStringForRow(ICoreProvider& Storage, RowHandle Row)
	{
		if (Row == InvalidRowHandle || !Storage.IsRowAvailable(Row))
		{
			return FString();
		}

		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);

		// Walk up via VersePathChildOf. Segments[i] is i levels deep from Row;
		// ParentIsClassLike[i] records whether Segments[i]'s own parent (Segments[i+1]) is
		// class-like (so the separator joining them is '.').
		TArray<FName, TInlineAllocator<8>> Segments;
		TArray<bool, TInlineAllocator<8>> ParentIsClassLike;

		RowHandle Current = Row;
		for (int32 Guard = 0; Storage.IsRowAvailable(Current) && Guard < VersePathMaxAncestorDepth; ++Guard)
		{
			const FVersePathNameSegmentColumn* Seg = Storage.GetColumn<FVersePathNameSegmentColumn>(Current);
			Segments.Add(Seg ? Seg->NameSegment : FName());

			const RowHandle Parent = (ChildOf != InvalidRelationTypeHandle)
				? Storage.GetRelationObject(ChildOf, Current)
				: InvalidRowHandle;
			ParentIsClassLike.Add(Storage.IsRowAvailable(Parent) && IsVerseClassOrInterfaceRow(Storage, Parent));
			Current = Parent;
		}
		if (Segments.IsEmpty() || Segments.Last().IsNone())
		{
			return FString();
		}

		FString Path;
		for (int32 i = Segments.Num() - 1; i >= 0; --i)
		{
			if (i == Segments.Num() - 1)
			{
				Path += TEXT("/");
			}
			else
			{
				Path += ParentIsClassLike[i] ? TEXT(".") : TEXT("/");
			}
			Segments[i].AppendString(Path);
		}
		return Path;
	}

	FString NormalizeVersePathForLookup(FStringView Path)
	{
		FString Result(Path);

		const int32 LastSep = FindLastVersePathSeparator(Result);
		if (LastSep != INDEX_NONE && Result[LastSep] != TEXT('/'))
		{
			Result[LastSep] = TEXT('/');
		}

		// Lowercase only the domain segment (up to the 2nd '/'), matching FVersePath::NormalizeDomainCase.
		if (!Result.IsEmpty() && Result[0] == TEXT('/'))
		{
			for (int32 Index = 1; Index < Result.Len() && Result[Index] != TEXT('/'); ++Index)
			{
				Result[Index] = FChar::ToLower(Result[Index]);
			}
		}

		return Result;
	}
} // namespace UE::Editor::DataStorage
