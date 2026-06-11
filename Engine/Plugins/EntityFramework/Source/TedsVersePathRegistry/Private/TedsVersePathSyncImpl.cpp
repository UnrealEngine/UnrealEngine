// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsVersePathSyncImpl.h"

#include "Algo/Reverse.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

DEFINE_LOG_CATEGORY_STATIC(LogTedsVersePathSync, Log, All);

namespace
{
	// When non-zero, every path interned into VersePathMappingDomain is logged
	// with its source site (CreateOrGetRow / EnsureStubRow / InitialSync / OnVprAppended),
	// the exact display string, and the string length. Use this to diagnose FName
	// case conflicts (e.g. /Verse.org vs /verse.org) by seeing which path-source actually
	// hands each casing.
	int32 GTedsVprLogPathInterning = 0;
	FAutoConsoleVariableRef CVarTedsVprLogPathInterning(
		TEXT("TVPR.LogPathInterning"),
		GTedsVprLogPathInterning,
		TEXT("If non-zero, the TedsVersePathRegistry sync layer logs every path interned into VersePathMappingDomain (source site, path string, length)."),
		ECVF_Default);
}

using namespace UE::Editor::DataStorage;
using namespace UE::VersePathRegistry;

namespace
{
	// Destroy every relation of `RelationType` where `Row` is the Subject.
	void ClearRelationsWhereSubject(
		ICoreProvider& Storage,
		RelationTypeHandle RelationType,
		RowHandle Row)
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

	// Destroy then create helper for exclusive relations.
	// If an row is already in an exclusive relationship, this helper will break it and create a new relation.
	// Needed because default behaviour in ICoreProvider is to silently not override the old relationship
	// Returns the new relation row, or InvalidRowHandle if CreateRelation still fails.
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

	// Find the last '/' or '.' separator in a Verse path. '.' counts as a
	// separator only when the path has 2+ '/' characters.
	// Reason for the complexity is because there is a bug in the verse compiler at the moment
	// that generates malformed verse paths for fields.  Fields are always preceded with a '.'
	// separator.
	// ie. /domain.com/ModuleA/ClassB.FieldQ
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
		for (int32 i = Path.Len() - 1; i >= 0; --i)
		{
			if (Path[i] == TEXT('/'))
			{
				return i;
			}
			if (Path[i] == TEXT('.') && SlashCount >= 2)
			{
				return i;
			}
		}
		return INDEX_NONE;
	}

	// Returns the last segment of a Verse path: the substring after the last
	// separator as defined by FindLastVersePathSeparator, or the full path when
	// no separator is present.
	FStringView GetVersePathLastSegment(FStringView Path)
	{
		const int32 LastSep = FindLastVersePathSeparator(Path);
		return LastSep == INDEX_NONE ? Path : Path.RightChop(LastSep + 1);
	}

	// Class-like discriminator used when reconstructing path separators from TEDS row data.
	bool IsVerseClassOrInterfaceRow(ICoreProvider& Storage, RowHandle Row)
	{
		return Storage.HasColumns<FVersePathKindClassTag>(Row)
			|| Storage.HasColumns<FVersePathKindInterfaceTag>(Row);
	}

	// Workaround for the verse-compiler bug described above FindLastVersePathSeparator:
	// some VPR-emitted paths use '.' between a class and its field where the canonical
	// separator is '/'. Force the last separator to '/' so every reader / writer agrees
	// on the row's key in VersePathMappingDomain.
	FString NormalizeVersePath(const FString& Path)
	{
		const int32 LastSep = FindLastVersePathSeparator(Path);
		if (LastSep == INDEX_NONE || Path[LastSep] == TEXT('/'))
		{
			return Path;
		}
		FString Result = Path;
		Result[LastSep] = TEXT('/');
		return Result;
	}
} // namespace

UTedsVersePathRegistryFactory::FWriterImpl::FWriterImpl(const FInit& Init)
	: VersePathTable(Init.VersePathTable)
	, VersePathDomainTable(Init.VersePathDomainTable)
	, VersePathModuleTable(Init.VersePathModuleTable)
	, VersePathClassTable(Init.VersePathClassTable)
	, VersePathInterfaceTable(Init.VersePathInterfaceTable)
	, VersePathFunctionTable(Init.VersePathFunctionTable)
	, VersePathFieldTable(Init.VersePathFieldTable)
	, VersePathAliasTable(Init.VersePathAliasTable)
	, VersePathChildOfRelation(Init.VersePathChildOfRelation)
	, VersePathSubClassRelation(Init.VersePathSubClassRelation)
	, VersePathImplementsRelation(Init.VersePathImplementsRelation)
	, VersePathGrantsReadAccessRelation(Init.VersePathGrantsReadAccessRelation)
	, VersePathGrantsWriteAccessRelation(Init.VersePathGrantsWriteAccessRelation)
	, VersePathGrantsConstructionAccessRelation(Init.VersePathGrantsConstructionAccessRelation)
{
}

FString UTedsVersePathRegistryFactory::FWriterImpl::GetVersePathForRow(ICoreProvider& Storage, RowHandle Row) const
{
	return UE::Editor::DataStorage::GetVersePathStringForRow(Storage, Row);
}

TableHandle UTedsVersePathRegistryFactory::FWriterImpl::TableForKind(EPathKind Kind) const
{
	switch (Kind)
	{
	case EPathKind::Module: return VersePathModuleTable;
	case EPathKind::Class: return VersePathClassTable;
	case EPathKind::Interface: return VersePathInterfaceTable;
	case EPathKind::Function: return VersePathFunctionTable;
	case EPathKind::Data: return VersePathFieldTable;
	case EPathKind::Alias: return VersePathAliasTable;
	default: return VersePathTable;
	}
}

RowHandle UTedsVersePathRegistryFactory::FWriterImpl::CreateOrGetRow(
	ICoreProvider& Storage,
	const FPathData& PathData,
	FPathHandle Handle)
{
	const FString VersePath = NormalizeVersePath(PathData.Path);
	RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(VersePath));
	if (Row == InvalidRowHandle)
	{
		Row = Storage.AddRow(TableForKind(PathData.Kind));
		if (GTedsVprLogPathInterning != 0)
		{
			UE_LOG(LogTedsVersePathSync, Log,
				TEXT("Intern[CreateOrGetRow]: path='%s' raw='%s' len=%d kind=%d"),
				*VersePath, *PathData.Path, VersePath.Len(), static_cast<int32>(PathData.Kind));
		}
		Storage.MapRow(VersePathMappingDomain, FMapKey(VersePath), Row);
	}
	else
	{
		// Stub promotion: the row may have been created earlier by EnsureStubRow in
		// VersePathDomainTable (which lacks FVersePathConstructorAccessColumn). If the
		// authoritative kind is Class or Interface, ensure the column is present before
		// PopulateRowColumns tries to write into it.
		if (PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface)
		{
			if (!Storage.GetColumn<FVersePathConstructorAccessColumn>(Row))
			{
				Storage.AddColumn<FVersePathConstructorAccessColumn>(Row);
			}
		}
	}

	PopulateRowColumns(Storage, Row, PathData, Handle);

	// Var/abstract flag tags. Kind tags come from the table schema for fresh rows; for
	// stubs being promoted (originally Domain-typed in VersePathDomainTable) we also add
	// the new kind tag and strip the stale Domain tag so HasColumns queries see the
	// authoritative kind.
	TArray<const UScriptStruct*, TInlineAllocator<4>> ToAdd;
	TArray<const UScriptStruct*, TInlineAllocator<4>> ToRemove;
	// Authoritative VPR data never carries Domain kind; if this row was a domain stub,
	// strip the tag now.
	ToRemove.Add(FVersePathKindDomainTag::StaticStruct());
	ToRemove.Add(FVersePathKindUndeterminedTag::StaticStruct());
	switch (PathData.Kind)
	{
	case EPathKind::Module: ToAdd.Add(FVersePathKindModuleTag::StaticStruct());
		break;
	case EPathKind::Class: ToAdd.Add(FVersePathKindClassTag::StaticStruct());
		break;
	case EPathKind::Interface: ToAdd.Add(FVersePathKindInterfaceTag::StaticStruct());
		break;
	case EPathKind::Alias: ToAdd.Add(FVersePathKindAliasTag::StaticStruct());
		break;
	case EPathKind::Data: ToAdd.Add(FVersePathKindFieldTag::StaticStruct());
		break;
	default: break;
	}
	(PathData.IsVar() ? ToAdd : ToRemove).Add(FVersePathIsVarTag::StaticStruct());
	(PathData.IsAbstract() ? ToAdd : ToRemove).Add(FVersePathIsAbstractTag::StaticStruct());
	Storage.AddRemoveColumns(Row, ToAdd, ToRemove);

	return Row;
}

void UTedsVersePathRegistryFactory::FWriterImpl::PopulateRowColumns(
	ICoreProvider& Storage, RowHandle Row, const FPathData& PathData, FPathHandle Handle)
{
	if (FVersePathNameSegmentColumn* Col = Storage.GetColumn<FVersePathNameSegmentColumn>(Row))
	{
		Col->NameSegment = FName(GetVersePathLastSegment(PathData.Path));
	}

	if (FVersePathRegistryHandleColumn* Col = Storage.GetColumn<FVersePathRegistryHandleColumn>(Row))
	{
		Col->Index = Handle.Index;
		Col->Generation = Handle.Generation;
	}

	if (FVersePathReadAccessColumn* Col = Storage.GetColumn<FVersePathReadAccessColumn>(Row))
	{
		Col->ReadAccess = PathData.ReadAccess;
	}

	if (PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface)
	{
		if (FVersePathConstructorAccessColumn* Col = Storage.GetColumn<FVersePathConstructorAccessColumn>(Row))
		{
			Col->ConstructorAccess = PathData.ConstructorAccess;
		}
	}

	if (PathData.Kind == EPathKind::Data && PathData.IsVar())
	{
		if (FVersePathWriteAccessColumn* Col = Storage.GetColumn<FVersePathWriteAccessColumn>(Row))
		{
			Col->WriteAccess = PathData.WriteAccess;
		}
		else
		{
			Storage.AddColumn(Row, FVersePathWriteAccessColumn{.WriteAccess = PathData.WriteAccess});
		}
	}
	else
	{
		Storage.RemoveColumn<FVersePathWriteAccessColumn>(Row);
	}
}

void UTedsVersePathRegistryFactory::FWriterImpl::RebuildRelations(
	ICoreProvider& Storage, RowHandle Row, const FPathData& PathData)
{
	if ((PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface)
		&& !PathData.ClassSuper.IsNull())
	{
		FPathData ParentData;
		if (FVersePathRegistry::Get().TryGetPathData(PathData.ClassSuper, ParentData))
		{
			const RowHandle ParentRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizeVersePath(ParentData.Path)));
			if (ParentRow != InvalidRowHandle)
			{
				DestroyThenCreateExclusiveRelation(Storage, VersePathSubClassRelation, Row, ParentRow);
			}
		}
	}
	else
	{
		ClearRelationsWhereSubject(Storage, VersePathSubClassRelation, Row);
	}

	// Read grants apply to any row that has a Scoped read access level. VPR
	// populates ReadScopeAccessPaths only when the level is Scoped, so processing
	// unconditionally is safe and necessary for data fields (e.g. `var X<scoped{...}>`).
	{
		ClearRelationsWhereSubject(Storage, VersePathGrantsReadAccessRelation, Row);

		FVersePathRegistry& VPR = FVersePathRegistry::Get();
		for (const FPathHandle GranteeHandle : PathData.ReadScopeAccessPaths)
		{
			FPathData GranteeData;
			if (!VPR.TryGetPathData(GranteeHandle, GranteeData))
			{
				continue;
			}
			const RowHandle GranteeRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizeVersePath(GranteeData.Path)));
			if (GranteeRow == InvalidRowHandle)
			{
				continue;
			}
			Storage.CreateRelation(VersePathGrantsReadAccessRelation, Row, GranteeRow);
		}
	}

	// Write grants apply only to var data fields. VPR populates
	// WriteScopeAccessPaths when the write level is Scoped.
	if (PathData.Kind == EPathKind::Data && PathData.IsVar())
	{
		ClearRelationsWhereSubject(Storage, VersePathGrantsWriteAccessRelation, Row);

		FVersePathRegistry& VPR = FVersePathRegistry::Get();
		for (const FPathHandle GranteeHandle : PathData.WriteScopeAccessPaths)
		{
			FPathData GranteeData;
			if (!VPR.TryGetPathData(GranteeHandle, GranteeData))
			{
				continue;
			}
			const RowHandle GranteeRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizeVersePath(GranteeData.Path)));
			if (GranteeRow == InvalidRowHandle)
			{
				continue;
			}
			Storage.CreateRelation(VersePathGrantsWriteAccessRelation, Row, GranteeRow);
		}
	}
	else
	{
		ClearRelationsWhereSubject(Storage, VersePathGrantsWriteAccessRelation, Row);
	}

	if (PathData.Kind == EPathKind::Class)
	{
		ClearRelationsWhereSubject(Storage, VersePathGrantsConstructionAccessRelation, Row);

		FVersePathRegistry& VPR = FVersePathRegistry::Get();
		for (const FPathHandle GranteeHandle : PathData.ConstructorScopeAccessPaths)
		{
			FPathData GranteeData;
			if (!VPR.TryGetPathData(GranteeHandle, GranteeData))
			{
				continue;
			}
			const RowHandle GranteeRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizeVersePath(GranteeData.Path)));
			if (GranteeRow == InvalidRowHandle)
			{
				continue;
			}
			Storage.CreateRelation(VersePathGrantsConstructionAccessRelation, Row, GranteeRow);
		}
	}
	else
	{
		ClearRelationsWhereSubject(Storage, VersePathGrantsConstructionAccessRelation, Row);
	}
}

void UTedsVersePathRegistryFactory::FWriterImpl::EnsureVersePathChildOfRelations(
	ICoreProvider& Storage,
	const TArray<TPair<RowHandle, FPathData>>& TouchedRows)
{
	// For each touched row, walk up the path string to ensure every ancestor has a stub
	// row in TEDS and that the VersePathChildOf relation chain is fully connected.
	// We process ancestors from shallowest to deepest so that when we wire a ChildOf
	// link the parent row already exists.

	// Given a full path string, ensure a row exists for it and return the row.
	// Stubs are minted into VersePathDomainTable as the best-guess kind. VPR does not report domains
	auto EnsureStubRow = [&](const FString& Path) -> RowHandle
		{
			RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(Path));
			if (Row != InvalidRowHandle)
			{
				return Row;
			}

			Row = Storage.AddRow(VersePathDomainTable);
			if (GTedsVprLogPathInterning != 0)
			{
				UE_LOG(LogTedsVersePathSync, Log,
					TEXT("Intern[EnsureStubRow]: path='%s' len=%d"),
					*Path, Path.Len());
			}
			Storage.MapRow(VersePathMappingDomain, FMapKey(Path), Row);

			const FStringView Segment = GetVersePathLastSegment(Path);
			Storage.AddColumn(Row, FVersePathNameSegmentColumn{.NameSegment = FName(Segment)});

			// Hardcoded list mirrors Solaris SemanticProgram.cpp.
			if (Segment.Equals(TEXTVIEW("Verse.org")) ||
				Segment.Equals(TEXTVIEW("UnrealEngine.com")) ||
				Segment.Equals(TEXTVIEW("Fortnite.com")))
			{
				Storage.AddColumn<FVersePathEpicInternalTag>(Row);
			}
			return Row;
		};

	for (const TPair<RowHandle, FPathData>& Pair : TouchedRows)
	{
		const RowHandle LeafRow = Pair.Key;
		if (LeafRow == InvalidRowHandle)
		{
			continue;
		}

		const FString& LeafPath = Pair.Value.Path;

		// Collect all ancestor path strings from root toward the leaf.
		TArray<FString, TInlineAllocator<8>> AncestorPaths;
		{
			FStringView Remaining = LeafPath;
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

		if (AncestorPaths.IsEmpty())
		{
			continue;
		}

		// Ensure all ancestor stub rows exist, from root toward leaf.
		for (const FString& AncPath : AncestorPaths)
		{
			EnsureStubRow(AncPath);
		}

		// Wire ChildOf relations from leaf up through ancestors.
		// Each row points ChildOf to its immediate parent.
		RowHandle ChildRow = LeafRow;
		for (int32 i = AncestorPaths.Num() - 1; i >= 0; --i)
		{
			const RowHandle ParentRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(AncestorPaths[i]));
			if (ParentRow == InvalidRowHandle)
			{
				break;
			}

			const RowHandle ExistingParent = Storage.GetRelationObject(VersePathChildOfRelation, ChildRow);
			if (ExistingParent != ParentRow)
			{
				const RowHandle RelRow = DestroyThenCreateExclusiveRelation(
					Storage, VersePathChildOfRelation, ChildRow, ParentRow);
				if (RelRow != InvalidRowHandle)
				{
					++EnsureCreatedCount;
				}
			}

			ChildRow = ParentRow;
		}
	}
}

void UTedsVersePathRegistryFactory::FWriterImpl::PerformInitialSync(ICoreProvider& Storage)
{
	FVersePathRegistry& VPR = FVersePathRegistry::Get();

	TArray<RowHandle> IsVarRows;
	TArray<RowHandle> IsAbstractRows;

	TArray<TPair<RowHandle, FPathData>> InitialRows;

	VPR.ForEachPath([&](FPathHandle Handle, const FPathData& PathData)
		{
			if (PathData.Kind == EPathKind::Function)
			{
				return;
			}

			if (!PathData.Parent.IsNull())
			{
				FPathData ParentData;
				if (VPR.TryGetPathData(PathData.Parent, ParentData) && ParentData.Kind == EPathKind::Function)
				{
					return;
				}
			}

			// Kind tag is provided by the per-kind table's schema; AddRow stamps it.
			const TableHandle TargetTable = TableForKind(PathData.Kind);
			const RowHandle Row = Storage.AddRow(TargetTable);
			const FString NormalizedPath = NormalizeVersePath(PathData.Path);
			if (GTedsVprLogPathInterning != 0)
			{
				UE_LOG(LogTedsVersePathSync, Log,
					TEXT("Intern[InitialSync]: path='%s' raw='%s' len=%d kind=%d"),
					*NormalizedPath, *PathData.Path, NormalizedPath.Len(), static_cast<int32>(PathData.Kind));
			}
			Storage.MapRow(VersePathMappingDomain, FMapKey(NormalizedPath), Row);

			PopulateRowColumns(Storage, Row, PathData, Handle);

			if (PathData.IsVar())
			{
				IsVarRows.Add(Row);
			}
			if (PathData.IsAbstract())
			{
				IsAbstractRows.Add(Row);
			}

			InitialRows.Emplace(Row, PathData);
		});

	auto BatchAdd = [&Storage](const TArray<RowHandle>& Rows, const UScriptStruct* Tag)
		{
			if (!Rows.IsEmpty())
			{
				const UScriptStruct* AddArr[] = {Tag};
				Storage.BatchAddRemoveColumns(Rows, AddArr, {});
			}
		};
	BatchAdd(IsVarRows, FVersePathIsVarTag::StaticStruct());
	BatchAdd(IsAbstractRows, FVersePathIsAbstractTag::StaticStruct());

	for (TPair<RowHandle, FPathData>& Pair : InitialRows)
	{
		RebuildRelations(Storage, Pair.Key, Pair.Value);
	}

	EnsureVersePathChildOfRelations(Storage, InitialRows);
}

void UTedsVersePathRegistryFactory::FWriterImpl::OnVprAppended(
	ICoreProvider& Storage, const FRegistryEvents& Events)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UTedsVersePathRegistryFactory::FWriterImpl::OnVprAppended);

	FVersePathRegistry& VPR = FVersePathRegistry::Get();
	++OnVprAppendedCallCount;

	if (GTedsVprLogPathInterning != 0)
	{
		UE_LOG(LogTedsVersePathSync, Log,
			TEXT("OnVprAppended[#%d]: added=%d updated=%d removed=%d"),
			OnVprAppendedCallCount, Events.AddedPaths.Num(), Events.UpdatedPaths.Num(), Events.RemovedPaths.Num());

		// Log each incoming path as VPR delivers it, BEFORE any normalization or row interning.
		// Comparing the raw VPR path here against the Intern[...] log lines below will reveal
		// whether casing differences originate inside VPR or arise during our processing.
		for (const FPathHandle Handle : Events.AddedPaths)
		{
			FPathData PathData;
			if (VPR.TryGetPathData(Handle, PathData))
			{
				UE_LOG(LogTedsVersePathSync, Log,
					TEXT("  Added: path='%s' len=%d kind=%d"),
					*PathData.Path, PathData.Path.Len(), static_cast<int32>(PathData.Kind));
			}
		}
		for (const TPair<FPathHandle, FPathHandle>& Pair : Events.UpdatedPaths)
		{
			FPathData PathData;
			if (VPR.TryGetPathData(Pair.Value, PathData))
			{
				UE_LOG(LogTedsVersePathSync, Log,
					TEXT("  Updated: path='%s' len=%d kind=%d"),
					*PathData.Path, PathData.Path.Len(), static_cast<int32>(PathData.Kind));
			}
		}
		for (const TPair<FPathHandle, FString>& RemovedPair : Events.RemovedPaths)
		{
			UE_LOG(LogTedsVersePathSync, Log,
				TEXT("  Removed: path='%s' len=%d"),
				*RemovedPair.Value, RemovedPair.Value.Len());
		}
	}

	TSet<FString> SurvivingPaths;
	for (const FPathHandle Handle : Events.AddedPaths)
	{
		FPathData PathData;
		if (VPR.TryGetPathData(Handle, PathData))
		{
			SurvivingPaths.Add(NormalizeVersePath(PathData.Path));
		}
	}
	for (const TPair<FPathHandle, FPathHandle>& Pair : Events.UpdatedPaths)
	{
		FPathData PD;
		if (VPR.TryGetPathData(Pair.Value, PD))
		{
			SurvivingPaths.Add(NormalizeVersePath(PD.Path));
		}
	}

	for (const TPair<FPathHandle, FString>& RemovedPair : Events.RemovedPaths)
	{
		const FString Path = NormalizeVersePath(RemovedPair.Value);
		if (SurvivingPaths.Contains(Path))
		{
			continue;
		}
		RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(Path));
		if (Row != InvalidRowHandle)
		{
			Storage.RemoveRow(Row);
			Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(Path));
		}
	}

	TArray<TPair<RowHandle, FPathData>> RowsToProcess;
	RowsToProcess.Reserve(Events.AddedPaths.Num() + Events.UpdatedPaths.Num());

	for (const FPathHandle Handle : Events.AddedPaths)
	{
		FPathData PathData;
		if (VPR.TryGetPathData(Handle, PathData))
		{
			if (PathData.Kind == EPathKind::Function)
			{
				continue;
			}

			if (!PathData.Parent.IsNull())
			{
				FPathData ParentData;
				// Workaround for bug in VPR/compiler which places nodes under the function nodes
				// Ignore these nodes
				if (VPR.TryGetPathData(PathData.Parent, ParentData) && ParentData.Kind == EPathKind::Function)
				{
					continue;
				}
			}
			
			

			RowHandle Row = CreateOrGetRow(Storage, PathData, Handle);
			RowsToProcess.Emplace(Row, MoveTemp(PathData));
		}
	}

	for (const TPair<FPathHandle, FPathHandle>& UpdatePair : Events.UpdatedPaths)
	{
		FPathData PathData;
		if (VPR.TryGetPathData(UpdatePair.Value, PathData))
		{
			if (PathData.Kind == EPathKind::Function)
			{
				continue;
			}

			if (!PathData.Parent.IsNull())
			{
				FPathData ParentData;
				// Workaround for bug in VPR/compiler which places nodes under the function nodes
				// Ignore these nodes
				if (VPR.TryGetPathData(PathData.Parent, ParentData) && ParentData.Kind == EPathKind::Function)
				{
					continue;
				}
			}

			RowHandle Row = CreateOrGetRow(Storage, PathData, UpdatePair.Value);
			RowsToProcess.Emplace(Row, MoveTemp(PathData));
		}
	}

	for (TPair<RowHandle, FPathData>& Pair : RowsToProcess)
	{
		RebuildRelations(Storage, Pair.Key, Pair.Value);
	}

	EnsureVersePathChildOfRelations(Storage, RowsToProcess);
}
