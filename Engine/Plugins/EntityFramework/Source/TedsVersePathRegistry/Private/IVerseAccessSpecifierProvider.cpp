// Copyright Epic Games, Inc. All Rights Reserved.

#include "IVerseAccessSpecifierProvider.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/Char.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VersePathRowUtils.h"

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

		if (Storage.HasColumns<FVersePathKindRootTag>(Row))
		{
			return FString(VersePathRowUtils::RootVersePath);
		}

		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);

		// Walk up via VersePathChildOf, stopping below the root. Segments[i] is i levels deep from Row;
		// ParentIsClassLike[i] records whether Segments[i]'s own parent (Segments[i+1]) is
		// class-like (so the separator joining them is '.').
		TArray<FName, TInlineAllocator<8>> Segments;
		TArray<bool, TInlineAllocator<8>> ParentIsClassLike;

		RowHandle Current = Row;
		for (int32 Guard = 0; Storage.IsRowAvailable(Current) && !Storage.HasColumns<FVersePathKindRootTag>(Current) && Guard < VersePathMaxAncestorDepth; ++Guard)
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

	RowHandle GetVersePathRootRow(const ICoreProvider& Storage)
	{
		const RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(VersePathRowUtils::RootVersePath));
		return Storage.IsRowAvailable(Row) ? Row : InvalidRowHandle;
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

	RowHandle ResolveObjectDeclaringClassVersePathRow(ICoreProvider& Storage, const UObject& SourceObject)
	{
		const UObject* RootObject = SourceObject.GetOutermostObject();
		if (RootObject == nullptr)
		{
			return InvalidRowHandle;
		}

		const UClass* DeclaringClass = RootObject->GetClass();
		if (DeclaringClass->GetDefaultObject(false) != RootObject)
		{
			return InvalidRowHandle;
		}

		const UE::Core::FVersePath VersePath = DeclaringClass->GetVersePath();
		if (!VersePath.IsValid())
		{
			return InvalidRowHandle;
		}

		const RowHandle ClassRow = Storage.LookupMappedRow(
			VersePathMappingDomain, FMapKeyView(NormalizeVersePathForLookup(VersePath.ToString())));
		return Storage.IsRowAvailable(ClassRow) && Storage.HasColumns<FVersePathKindClassTag>(ClassRow)
			? ClassRow
			: InvalidRowHandle;
	}

	RowHandle ResolveFieldDeclaringClassVersePathRow(ICoreProvider& Storage, RowHandle FieldRow)
	{
		// Get the field row's owning object. Also rejects rows that are not entity or component Field rows.
		const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> OwnerRowResult =
			UE::EntityEditor::VerseFields::GetFieldOwnerRow(Storage, FieldRow);
		const RowHandle OwnerRow = OwnerRowResult.HasValue() ? RowHandle(OwnerRowResult.GetValue()) : InvalidRowHandle;
		if (OwnerRow == InvalidRowHandle)
		{
			return InvalidRowHandle;
		}

		const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(OwnerRow);
		const UObject* OwnerObject = ObjectColumn != nullptr ? ObjectColumn->Object.Get() : nullptr;
		if (OwnerObject == nullptr)
		{
			return InvalidRowHandle;
		}

		return ResolveObjectDeclaringClassVersePathRow(Storage, *OwnerObject);
	}
} // namespace UE::Editor::DataStorage
