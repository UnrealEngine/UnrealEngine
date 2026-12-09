// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsVersePathRegistry.h"
#include "Containers/VersePath.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/StringBuilder.h"
#include "TedsVersePathRegistryColumns.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VersePathRowUtils.h"

UE_DEFINE_ERROR_MODULE(UE::Editor::DataStorage::VersePathRegistry);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, NotAVersePathRow);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, NoAccessLevel);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, NotConstructible);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, EpicInternalNotAllowed);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, RegistryNotReady);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, InvalidVersePath);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, EpicInternalScopeGrantNotAllowed);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, VersePathOccupied);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, NotAClassRow);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, NotAGrantableScope);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, AccessLevelNotAllowed);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, ScopesNeedScopedAccess);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, ScopedAccessNeedsScopes);
UE_DEFINE_ERROR(UE::Editor::DataStorage::VersePathRegistry, FieldAccessLevelNotAllowed);

namespace UE::Editor::DataStorage::VersePathRows::Private
{
	const UScriptStruct* GetVersePathKindTag(EVersePathKind Kind)
	{
		switch (Kind)
		{
		case EVersePathKind::Root: return FVersePathKindRootTag::StaticStruct();
		case EVersePathKind::Domain: return FVersePathKindDomainTag::StaticStruct();
		case EVersePathKind::Module: return FVersePathKindModuleTag::StaticStruct();
		case EVersePathKind::Class: return FVersePathKindClassTag::StaticStruct();
		case EVersePathKind::Interface: return FVersePathKindInterfaceTag::StaticStruct();
		case EVersePathKind::Function: return FVersePathKindFunctionTag::StaticStruct();
		case EVersePathKind::Field: return FVersePathKindFieldTag::StaticStruct();
		case EVersePathKind::Alias: return FVersePathKindAliasTag::StaticStruct();
		case EVersePathKind::Undetermined: return FVersePathKindUndeterminedTag::StaticStruct();
		}
		checkNoEntry();
		return nullptr;
	}

	const UScriptStruct* GetVersePathFlagTag(EVersePathFlag Flag)
	{
		switch (Flag)
		{
		case EVersePathFlag::Var: return FVersePathIsVarTag::StaticStruct();
		case EVersePathFlag::Abstract: return FVersePathIsAbstractTag::StaticStruct();
		case EVersePathFlag::Final: return FVersePathIsFinalTag::StaticStruct();
		case EVersePathFlag::EpicInternalScope: return FVersePathEpicInternalTag::StaticStruct();
		case EVersePathFlag::IgnoreAccessSpecifiers: return FVersePathIgnoreAccessSpecifiersTag::StaticStruct();
		}
		checkNoEntry();
		return nullptr;
	}
} // namespace UE::Editor::DataStorage::VersePathRows::Private

namespace UE::Editor::DataStorage
{
	TValueOrError<FString, UE::UnifiedError::FError> GetVersePathStringForRow(ICoreProvider& Storage, RowHandle Row)
	{
		if (Storage.IsRowAvailable(Row) && Storage.HasColumns<FVersePathKindRootTag>(Row))
		{
			return MakeValue(FString(VersePathRowUtils::RootVersePath));
		}
		if (!VersePathRowUtils::IsVersePathRow(Storage, Row))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(Row.AsNumber()));
		}

		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ChildOf == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		// Walk up to just below the root. Segments[i] is i levels above Row, and ParentIsClassLike[i] says whether its parent is a class or
		// interface, which joins them with '.' instead of '/'.
		TArray<FName, TInlineAllocator<8>> Segments;
		TArray<bool, TInlineAllocator<8>> ParentIsClassLike;

		RowHandle Current = Row;
		for (int32 Guard = 0;
			Storage.IsRowAvailable(Current) && !Storage.HasColumns<FVersePathKindRootTag>(Current) && Guard < VersePathMaxAncestorDepth;
			++Guard)
		{
			const FVersePathNameSegmentColumn* Seg = Storage.GetColumn<FVersePathNameSegmentColumn>(Current);
			Segments.Add(Seg ? Seg->NameSegment : FName());

			const RowHandle Parent = Storage.GetRelationObject(ChildOf, Current);
			ParentIsClassLike.Add(Storage.IsRowAvailable(Parent) && IsVerseClassOrInterfaceRow(Storage, Parent));
			Current = Parent;
		}
		if (Segments.IsEmpty() || Segments.Last().IsNone())
		{
			return MakeValue(FString());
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
		return MakeValue(MoveTemp(Path));
	}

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

	FString GetParentVersePath(FStringView VersePath)
	{
		const FString NormalizedPath = NormalizeVersePathForLookup(VersePath);
		const int32 Separator = FindLastVersePathSeparator(NormalizedPath);
		return Separator > 0 ? NormalizedPath.Left(Separator) : FString();
	}

	FString NormalizeVersePathForLookup(FStringView VersePath)
	{
		TStringBuilder<256> Key;
		VersePathRowUtils::BuildVersePathLookupKey(VersePath, Key);
		return FString(Key.ToView());
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ResolveVersePathRow(ICoreProvider& Storage, FStringView VersePath)
	{
		if (!VersePath.StartsWith(TEXT('/')))
		{
			return MakeError(VersePathRegistry::InvalidVersePath(FString(VersePath)));
		}

		TStringBuilder<256> Key;
		VersePathRowUtils::BuildVersePathLookupKey(VersePath, Key);
		const RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(Key.ToView()));
		return MakeValue(Storage.IsRowAvailable(Row) ? Row : FTedsRowHandle{});
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ResolveNearestVersePathRow(ICoreProvider& Storage, FStringView VersePath)
	{
		if (!VersePath.StartsWith(TEXT('/')))
		{
			return MakeError(VersePathRegistry::InvalidVersePath(FString(VersePath)));
		}

		FStringView LookupPath = VersePath;
		FTedsRowHandle Row = ResolveVersePathRow(Storage, LookupPath).GetValueOr(FTedsRowHandle{});
		int32 LastSlashIndex = INDEX_NONE;
		while (Row == FTedsRowHandle{} && LookupPath.FindLastChar(TEXT('/'), LastSlashIndex) && LastSlashIndex > 0)
		{
			LookupPath.LeftInline(LastSlashIndex);
			Row = ResolveVersePathRow(Storage, LookupPath).GetValueOr(FTedsRowHandle{});
		}
		return MakeValue(Row);
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetVersePathRootRow(const ICoreProvider& Storage)
	{
		const RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(VersePathRowUtils::RootVersePath));
		if (!Storage.IsRowAvailable(Row))
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}
		return MakeValue(Row);
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetVersePathParentRow(ICoreProvider& Storage, RowHandle Row)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, Row))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(Row.AsNumber()));
		}

		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ChildOf == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		const RowHandle ParentRow = Storage.GetRelationObject(ChildOf, Row);
		return MakeValue(Storage.IsRowAvailable(ParentRow) ? ParentRow : FTedsRowHandle{});
	}

	TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> GetVersePathChildRows(ICoreProvider& Storage, RowHandle Row)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, Row))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(Row.AsNumber()));
		}

		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ChildOf == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		TArray<RowHandle> ChildRows;
		Storage.ForEachRelationSubject(ChildOf, Row, [&ChildRows](const RowHandle ChildRow)
		{
			ChildRows.Add(ChildRow);
		});
		return MakeValue(MoveTemp(ChildRows));
	}

	TValueOrError<RelationTypeHandle, UE::UnifiedError::FError> GetVersePathParentRelation(const ICoreProvider& Storage)
	{
		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ChildOf == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}
		return MakeValue(ChildOf);
	}

	TTuple<FName, FMapKey> GetVersePathRootMapping()
	{
		return MakeTuple(VersePathMappingDomain, FMapKey(FString(VersePathRowUtils::RootVersePath)));
	}

	TValueOrError<EVersePathKind, UE::UnifiedError::FError> GetVersePathKind(const ICoreProvider& Storage, RowHandle Row)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, Row))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(Row.AsNumber()));
		}

		for (const EVersePathKind Kind : { EVersePathKind::Root, EVersePathKind::Domain, EVersePathKind::Module, EVersePathKind::Class,
			EVersePathKind::Interface, EVersePathKind::Function, EVersePathKind::Field, EVersePathKind::Alias })
		{
			if (Storage.HasColumns(Row, TConstArrayView<const UScriptStruct*>({ VersePathRows::Private::GetVersePathKindTag(Kind) })))
			{
				return MakeValue(Kind);
			}
		}
		return MakeValue(EVersePathKind::Undetermined);
	}

	TValueOrError<FName, UE::UnifiedError::FError> GetVersePathName(const ICoreProvider& Storage, RowHandle Row)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, Row))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(Row.AsNumber()));
		}
		return MakeValue(Storage.GetColumn<FVersePathNameSegmentColumn>(Row)->NameSegment);
	}

	TValueOrError<bool, UE::UnifiedError::FError> HasVersePathFlag(const ICoreProvider& Storage, RowHandle Row, EVersePathFlag Flag)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, Row))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(Row.AsNumber()));
		}
		return MakeValue(Storage.HasColumns(Row, TConstArrayView<const UScriptStruct*>({ VersePathRows::Private::GetVersePathFlagTag(Flag) })));
	}

	Queries::FConditions MatchVersePathKind(EVersePathKind Kind)
	{
		return Queries::TColumn(VersePathRows::Private::GetVersePathKindTag(Kind));
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetVersePathSuperClassRow(const ICoreProvider& Storage, RowHandle Row)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, Row))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(Row.AsNumber()));
		}

		const RelationTypeHandle SubClass = Storage.FindRelationType(VersePathSubClassRelationName);
		if (SubClass == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		const RowHandle SuperClassRow = Storage.GetRelationObject(SubClass, Row);
		return MakeValue(Storage.IsRowAvailable(SuperClassRow) ? SuperClassRow : FTedsRowHandle{});
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetVersePathTypeInfoRow(const ICoreProvider& Storage, RowHandle Row)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, Row))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(Row.AsNumber()));
		}

		const RelationTypeHandle TypeInfoOf = Storage.FindRelationType(VersePathTypeInfoOfRelationName);
		if (TypeInfoOf == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		const RowHandle TypeInfoRow = Storage.GetRelationSubject(TypeInfoOf, Row);
		return MakeValue(Storage.IsRowAvailable(TypeInfoRow) ? TypeInfoRow : FTedsRowHandle{});
	}

	FQueryDescription SelectVerseModuleInstanceRows()
	{
		using namespace UE::Editor::DataStorage::Queries;

		return Select().Where().All<FTypedElementUObjectColumn, FVerseModuleInstanceTag>().Compile();
	}

	RowHandle ResolveObjectDeclaringClassVersePathRow(ICoreProvider& Storage, const UObject& SourceObject)
	{
		const UObject* RootObject = SourceObject.GetOutermostObject();
		if (RootObject == nullptr)
		{
			return InvalidRowHandle;
		}

		const UClass* DeclaringClass = RootObject->GetClass();
		if (DeclaringClass->GetDefaultObject(/*bCreateIfNeeded=*/ false) != RootObject)
		{
			return InvalidRowHandle;
		}

		const RowHandle ClassRow = ResolveClassVersePathRow(Storage, *DeclaringClass).GetValueOr(FTedsRowHandle{});
		if (ClassRow == InvalidRowHandle || !Storage.HasColumns<FVersePathKindClassTag>(ClassRow))
		{
			return InvalidRowHandle;
		}
		return ClassRow;
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ResolveFieldDeclaringClassVersePathRow(ICoreProvider& Storage, RowHandle FieldRow)
	{
		// Also refuses rows that are not entity or component field rows.
		TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> OwnerRowResult = UE::EntityEditor::VerseFields::GetFieldOwnerRow(Storage, FieldRow);
		if (OwnerRowResult.HasError())
		{
			return MakeError(OwnerRowResult.StealError());
		}

		const RowHandle OwnerRow = OwnerRowResult.GetValue();
		if (OwnerRow == InvalidRowHandle)
		{
			return MakeValue(FTedsRowHandle{});
		}

		const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(OwnerRow);
		const UObject* OwnerObject = ObjectColumn != nullptr ? ObjectColumn->Object.Get() : nullptr;
		if (OwnerObject == nullptr)
		{
			return MakeValue(FTedsRowHandle{});
		}

		return MakeValue(ResolveObjectDeclaringClassVersePathRow(Storage, *OwnerObject));
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ResolveClassVersePathRow(ICoreProvider& Storage, const UClass& Class)
	{
		const UE::Core::FVersePath VersePath = Class.GetVersePath();
		if (!VersePath.IsValid())
		{
			return MakeError(VersePathRegistry::InvalidVersePath(Class.GetPathName()));
		}
		return ResolveVersePathRow(Storage, VersePath.ToString());
	}

#if WITH_AUTOMATION_WORKER
	RowHandle AddVersePathRowForTesting(ICoreProvider& Storage, EVersePathKind Kind, FStringView Path, RowHandle ParentRow)
	{
		FName TableName = VersePathTableName;
		switch (Kind)
		{
		case EVersePathKind::Domain: TableName = VersePathDomainTableName; break;
		case EVersePathKind::Module: TableName = VersePathModuleTableName; break;
		case EVersePathKind::Class: TableName = VersePathClassTableName; break;
		case EVersePathKind::Interface: TableName = VersePathInterfaceTableName; break;
		case EVersePathKind::Function: TableName = VersePathFunctionTableName; break;
		case EVersePathKind::Field: TableName = VersePathFieldTableName; break;
		case EVersePathKind::Alias: TableName = VersePathAliasTableName; break;
		case EVersePathKind::Undetermined: break;
		case EVersePathKind::Root: return InvalidRowHandle;
		}

		const TableHandle Table = Storage.FindTable(TableName);
		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);
		if (Table == InvalidTableHandle || ChildOf == InvalidRelationTypeHandle)
		{
			return InvalidRowHandle;
		}

		const FString NormalizedPath = NormalizeVersePathForLookup(Path);
		const RowHandle Existing = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		if (Storage.IsRowAvailable(Existing))
		{
			return InvalidRowHandle;
		}
		if (Existing != InvalidRowHandle)
		{
			Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NormalizedPath));
		}

		const RowHandle Row = Storage.AddRow(Table);
		const int32 LastSeparator = FindLastVersePathSeparator(NormalizedPath);
		const FString NameSegment = LastSeparator == INDEX_NONE ? NormalizedPath : NormalizedPath.RightChop(LastSeparator + 1);
		Storage.AddColumn(Row, FVersePathNameSegmentColumn{ .NameSegment = FName(NameSegment) });
		if (Kind == EVersePathKind::Undetermined)
		{
			Storage.AddColumn<FVersePathKindUndeterminedTag>(Row);
		}
		Storage.MapRow(VersePathMappingDomain, FMapKey(NormalizedPath), Row);
		if (ParentRow != InvalidRowHandle)
		{
			Storage.CreateRelation(ChildOf, Row, ParentRow);
		}
		return Row;
	}

	void RemoveVersePathRowMappingForTesting(ICoreProvider& Storage, FStringView Path)
	{
		Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(NormalizeVersePathForLookup(Path)));
	}

	void SetVersePathParentRowForTesting(ICoreProvider& Storage, RowHandle Row, RowHandle ParentRow)
	{
		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ChildOf == InvalidRelationTypeHandle || !Storage.IsRowAvailable(Row))
		{
			return;
		}
		const RowHandle ExistingParent = Storage.GetRelationObject(ChildOf, Row);
		if (ExistingParent == ParentRow)
		{
			return;
		}
		if (ExistingParent != InvalidRowHandle)
		{
			Storage.DestroyRelation(ChildOf, Row, ExistingParent);
		}
		if (ParentRow != InvalidRowHandle)
		{
			Storage.CreateRelation(ChildOf, Row, ParentRow);
		}
	}

	void AddVersePathSubClassForTesting(ICoreProvider& Storage, RowHandle ClassRow, RowHandle SuperClassRow)
	{
		const RelationTypeHandle SubClass = Storage.FindRelationType(VersePathSubClassRelationName);
		if (SubClass != InvalidRelationTypeHandle && Storage.IsRowAvailable(ClassRow) && Storage.IsRowAvailable(SuperClassRow))
		{
			Storage.CreateRelation(SubClass, ClassRow, SuperClassRow);
		}
	}

	bool IsVersePathSubClassForTesting(ICoreProvider& Storage, RowHandle ClassRow, RowHandle SuperClassRow)
	{
		const RelationTypeHandle SubClass = Storage.FindRelationType(VersePathSubClassRelationName);
		return SubClass != InvalidRelationTypeHandle && Storage.HasRelation(SubClass, ClassRow, SuperClassRow);
	}

	void AddVersePathImplementsForTesting(ICoreProvider& Storage, RowHandle ClassRow, RowHandle InterfaceRow)
	{
		const RelationTypeHandle Implements = Storage.FindRelationType(VersePathImplementsRelationName);
		if (Implements != InvalidRelationTypeHandle && Storage.IsRowAvailable(ClassRow) && Storage.IsRowAvailable(InterfaceRow))
		{
			Storage.CreateRelation(Implements, ClassRow, InterfaceRow);
		}
	}

	void SetVersePathFlagForTesting(ICoreProvider& Storage, RowHandle Row, EVersePathFlag Flag, bool bSet)
	{
		if (!Storage.IsRowAvailable(Row))
		{
			return;
		}
		const UScriptStruct* Tag[] = { VersePathRows::Private::GetVersePathFlagTag(Flag) };
		const TConstArrayView<const UScriptStruct*> NoTags;
		if (bSet)
		{
			Storage.AddRemoveColumns(Row, TConstArrayView<const UScriptStruct*>(Tag), NoTags);
		}
		else
		{
			Storage.AddRemoveColumns(Row, NoTags, TConstArrayView<const UScriptStruct*>(Tag));
		}
	}

	bool HasVersePathRegistryHandleForTesting(ICoreProvider& Storage, RowHandle Row)
	{
		return VersePathRowUtils::HasVersePathRegistryHandle(Storage, Row);
	}

	void SetVersePathRegistryHandleForTesting(ICoreProvider& Storage, RowHandle Row, bool bHasRegistryHandle)
	{
		if (!Storage.IsRowAvailable(Row))
		{
			return;
		}
		FVersePathRegistryHandleColumn Handle{ .Index = bHasRegistryHandle ? 1u : 0u, .Generation = 0 };
		if (FVersePathRegistryHandleColumn* Column = Storage.GetColumn<FVersePathRegistryHandleColumn>(Row))
		{
			*Column = Handle;
		}
		else
		{
			Storage.AddColumn(Row, MoveTemp(Handle));
		}
	}
#endif // WITH_AUTOMATION_WORKER
} // namespace UE::Editor::DataStorage
