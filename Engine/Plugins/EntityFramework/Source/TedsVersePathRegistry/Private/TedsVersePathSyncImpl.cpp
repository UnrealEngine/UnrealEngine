// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsVersePathSyncImpl.h"

#include "Algo/Copy.h"
#include "Algo/Reverse.h"
#include "Containers/PagedArray.h"
#include "Containers/Set.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"
#include "Misc/MemStack.h"
#include "Misc/VersePath.h"
#include "TedsVersePathRegistry.h"
#include "TedsVersePathRegistryColumns.h"
#include "Verse/VersePathRegistry.h"
#include "VersePathRegistryView.h"
#include "VersePathRowUtils.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

DEFINE_LOG_CATEGORY(LogTedsVersePathSync);

int32 GTedsVprLogPathInterning = 0;
FAutoConsoleVariableRef CVarTedsVprLogPathInterning(
	TEXT("TVPR.LogPathInterning"),
	GTedsVprLogPathInterning,
	TEXT("If non-zero, the TedsVersePathRegistry sync layer logs every path interned into VersePathMappingDomain (source site, path string, length)."),
	ECVF_Default);

namespace
{
	// Applies the var/abstract/final/EpicInternal/IgnoreAccessSpecifiers flag tags and the kind tag identifying the row
	void ApplyKindAndFlagTags(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle Row,
		const UE::VersePathRegistry::FPathData& PathData,
		bool bSwapKindTag)
	{
		using EPathKind = UE::VersePathRegistry::EPathKind;

		TArray<const UScriptStruct*, TInlineAllocator<4>> ToAdd;
		TArray<const UScriptStruct*, TInlineAllocator<4>> ToRemove;

		if (bSwapKindTag)
		{
			// Every kind tag a Verse path row can have, placeholders included.
			const UScriptStruct* const VersePathKindTags[] = {
				FVersePathKindDomainTag::StaticStruct(), FVersePathKindUndeterminedTag::StaticStruct(),
				FVersePathKindModuleTag::StaticStruct(), FVersePathKindClassTag::StaticStruct(),
				FVersePathKindInterfaceTag::StaticStruct(), FVersePathKindFunctionTag::StaticStruct(),
				FVersePathKindFieldTag::StaticStruct(), FVersePathKindAliasTag::StaticStruct()};

			const UScriptStruct* KindTag = nullptr;
			switch (PathData.Kind)
			{
			case EPathKind::Module: KindTag = FVersePathKindModuleTag::StaticStruct(); break;
			case EPathKind::Class: KindTag = FVersePathKindClassTag::StaticStruct(); break;
			case EPathKind::Interface: KindTag = FVersePathKindInterfaceTag::StaticStruct(); break;
			case EPathKind::Function: KindTag = FVersePathKindFunctionTag::StaticStruct(); break;
			case EPathKind::Data: KindTag = FVersePathKindFieldTag::StaticStruct(); break;
			case EPathKind::Alias: KindTag = FVersePathKindAliasTag::StaticStruct(); break;
			default: break;
			}

			if (KindTag)
			{
				ToAdd.Add(KindTag);
				// The kind can change on recompile, so every other kind tag goes.
				Algo::CopyIf(VersePathKindTags, ToRemove, [KindTag](const UScriptStruct* Tag) { return Tag != KindTag; });
			}
		}

		(PathData.IsVar() ? ToAdd : ToRemove).Add(FVersePathIsVarTag::StaticStruct());
		(PathData.IsAbstract() ? ToAdd : ToRemove).Add(FVersePathIsAbstractTag::StaticStruct());
		(PathData.IsFinal() ? ToAdd : ToRemove).Add(FVersePathIsFinalTag::StaticStruct());
		(PathData.IsEpicInternalScope() ? ToAdd : ToRemove).Add(FVersePathEpicInternalTag::StaticStruct());
		(PathData.IsIgnoreAccessSpecifiers() ? ToAdd : ToRemove).Add(FVersePathIgnoreAccessSpecifiersTag::StaticStruct());

		Storage.AddRemoveColumns(Row, ToAdd, ToRemove);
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
	, Registry(Init.Registry)
{
	check(Registry);
}

UE::Editor::DataStorage::TableHandle UTedsVersePathRegistryFactory::FWriterImpl::TableForKind(EPathKind Kind) const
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

UE::Editor::DataStorage::RowHandle UTedsVersePathRegistryFactory::FWriterImpl::ResolveInternedRow(
	ICoreProvider& Storage,
	const FString& VersePath) const
{
	using namespace UE::Editor::DataStorage;

	const RowHandle Row = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(VersePath));
	if (Row == InvalidRowHandle)
	{
		return InvalidRowHandle;
	}
	if (Storage.IsRowAvailable(Row))
	{
		return Row;
	}

	// The mapping outlived its row
	Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(VersePath));
	return InvalidRowHandle;
}

void UTedsVersePathRegistryFactory::FWriterImpl::PromoteRow(
	ICoreProvider& Storage,
	RowHandle Row,
	const FPathData& PathData,
	FPathHandle Handle)
{
	// The row was interned by a previous writer, for example, from FindOrAddStubRow
	const bool bNeedsReadAccess =
		PathData.Kind == EPathKind::Module
		|| PathData.Kind == EPathKind::Class
		|| PathData.Kind == EPathKind::Interface
		|| PathData.Kind == EPathKind::Function
		|| PathData.Kind == EPathKind::Data;
	if (bNeedsReadAccess && !Storage.HasColumns<FVersePathReadAccessColumn>(Row))
	{
		Storage.AddColumn<FVersePathReadAccessColumn>(Row);
	}
	if ((PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface)
		&& !Storage.HasColumns<FVersePathConstructorAccessColumn>(Row))
	{
		Storage.AddColumn<FVersePathConstructorAccessColumn>(Row);
	}

	PopulateRowColumns(Storage, Row, PathData, Handle);
	ApplyKindAndFlagTags(Storage, Row, PathData, /*bSwapKindTag*/ true);
}

UE::Editor::DataStorage::RowHandle UTedsVersePathRegistryFactory::FWriterImpl::CreateOrGetRow(
	ICoreProvider& Storage,
	const FPathData& PathData,
	FPathHandle Handle)
{
	using namespace UE::Editor::DataStorage;

	const FString VersePath = UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(PathData.Path.ToString()));
	RowHandle Row = ResolveInternedRow(Storage, VersePath);
	if (Row != InvalidRowHandle)
	{
		// The path was already interned. The policy is to allow last writer to win, effectively "updating" or "overriding" the row's data.
		// In practice though, it will usually be a promotion from a stub row (ie. a verse path that was seen before the declaration) into
		// a row that was seen by the compiler or as part of the VPR's deserialization of path data.
		PromoteRow(Storage, Row, PathData, Handle);
		return Row;
	}

	Row = Storage.AddRow(TableForKind(PathData.Kind));
	if (GTedsVprLogPathInterning != 0)
	{
		UE_LOGF(LogTedsVersePathSync, Log,
			"Intern[CreateOrGetRow]: path='%ls' raw='%s' len=%d kind=%d",
			*VersePath, *PathData.Path.ToString(), VersePath.Len(), static_cast<int32>(PathData.Kind));
	}
	Storage.MapRow(VersePathMappingDomain, FMapKey(VersePath), Row);

	PopulateRowColumns(Storage, Row, PathData, Handle);
	// The kind tag came from the table schema, so only the flag tags are left to apply.
	ApplyKindAndFlagTags(Storage, Row, PathData, /*bSwapKindTag*/ false);

	return Row;
}

void UTedsVersePathRegistryFactory::FWriterImpl::PopulateRowColumns(
	ICoreProvider& Storage, RowHandle Row, const FPathData& PathData, FPathHandle Handle)
{
	using namespace UE::Editor::DataStorage;

	if (FVersePathNameSegmentColumn* Col = Storage.GetColumn<FVersePathNameSegmentColumn>(Row))
	{
		Col->NameSegment = FName(PathData.Path.GetElementID());
	}

	if (FVersePathRegistryHandleColumn* Col = Storage.GetColumn<FVersePathRegistryHandleColumn>(Row))
	{
		Col->Index = Handle.Index;
		Col->Generation = Handle.Generation;
	}

	// Authored access outranks compiled access
	if (!Storage.HasColumns<FVersePathAccessAuthoredTag>(Row))
	{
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
	using namespace UE::Editor::DataStorage;
	using namespace UE::VersePathRegistry;

	if ((PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface)
		&& !PathData.ClassSuper.IsNull())
	{
		FPathData ParentData;
		if (Registry->TryGetPathData(PathData.ClassSuper, ParentData))
		{
			const RowHandle ParentRow = Storage.LookupMappedRow(
				VersePathMappingDomain, FMapKeyView(UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(ParentData.Path.ToString()))));
			if (ParentRow != InvalidRowHandle)
			{
				VersePathRowUtils::DestroyThenCreateExclusiveRelation(Storage, VersePathSubClassRelation, Row, ParentRow);
			}
		}
	}
	else
	{
		VersePathRowUtils::ClearRelationsWhereSubject(Storage, VersePathSubClassRelation, Row);
	}

	// A class implements the interfaces it lists, and an interface extends them. Cleared first, since a recompile can drop interfaces.
	VersePathRowUtils::ClearRelationsWhereSubject(Storage, VersePathImplementsRelation, Row);
	if (PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface)
	{
		for (const FPathHandle InterfaceHandle : PathData.Interfaces)
		{
			FPathData InterfaceData;
			if (!Registry->TryGetPathData(InterfaceHandle, InterfaceData))
			{
				continue;
			}
			const RowHandle InterfaceRow = Storage.LookupMappedRow(
				VersePathMappingDomain, FMapKeyView(UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(InterfaceData.Path.ToString()))));
			// TEDS does not accept a relation from a row to itself.
			if (InterfaceRow == InvalidRowHandle || InterfaceRow == Row || Storage.HasRelation(VersePathImplementsRelation, Row, InterfaceRow))
			{
				continue;
			}
			Storage.CreateRelation(VersePathImplementsRelation, Row, InterfaceRow);
		}
	}

	// Everything below is grant relations, i.e. access state the author owns once the row is
	// tagged; see FVersePathAccessAuthoredTag. The subclass and implements edges above are
	// structural, so they stay on the VPR side of the precedence rule.
	if (Storage.HasColumns<FVersePathAccessAuthoredTag>(Row))
	{
		return;
	}

	// Read grants apply to any row that has a Scoped read access level. VPR
	// populates ReadScopeAccessPaths only when the level is Scoped, so processing
	// unconditionally is safe and necessary for data fields (e.g. `var X<scoped{...}>`).
	{
		VersePathRowUtils::ClearRelationsWhereSubject(Storage, VersePathGrantsReadAccessRelation, Row);

		// A grant names its module by path, and only registered paths have rows, so a grant to an unregistered module is skipped.
		for (const FScopeAccessPath& Grant : PathData.ReadScopeAccessPaths)
		{
			const RowHandle GranteeRow = Storage.LookupMappedRow(
				VersePathMappingDomain, FMapKeyView(UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(Grant.Path.ToString()))));
			if (GranteeRow == InvalidRowHandle)
			{
				continue;
			}
			VersePathRowUtils::AddGrantRelation(Storage, VersePathGrantsReadAccessRelation, Row, GranteeRow);
		}
	}

	// Write grants apply only to var data fields. VPR populates
	// WriteScopeAccessPaths when the write level is Scoped.
	if (PathData.Kind == EPathKind::Data && PathData.IsVar())
	{
		VersePathRowUtils::ClearRelationsWhereSubject(Storage, VersePathGrantsWriteAccessRelation, Row);

		for (const FScopeAccessPath& Grant : PathData.WriteScopeAccessPaths)
		{
			const RowHandle GranteeRow = Storage.LookupMappedRow(
				VersePathMappingDomain, FMapKeyView(UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(Grant.Path.ToString()))));
			if (GranteeRow == InvalidRowHandle)
			{
				continue;
			}
			VersePathRowUtils::AddGrantRelation(Storage, VersePathGrantsWriteAccessRelation, Row, GranteeRow);
		}
	}
	else
	{
		VersePathRowUtils::ClearRelationsWhereSubject(Storage, VersePathGrantsWriteAccessRelation, Row);
	}

	if (PathData.Kind == EPathKind::Class)
	{
		VersePathRowUtils::ClearRelationsWhereSubject(Storage, VersePathGrantsConstructionAccessRelation, Row);

		for (const FScopeAccessPath& Grant : PathData.ConstructorScopeAccessPaths)
		{
			const RowHandle GranteeRow = Storage.LookupMappedRow(
				VersePathMappingDomain, FMapKeyView(UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(Grant.Path.ToString()))));
			if (GranteeRow == InvalidRowHandle)
			{
				continue;
			}
			VersePathRowUtils::AddGrantRelation(Storage, VersePathGrantsConstructionAccessRelation, Row, GranteeRow);
		}
	}
	else
	{
		VersePathRowUtils::ClearRelationsWhereSubject(Storage, VersePathGrantsConstructionAccessRelation, Row);
	}
}

void UTedsVersePathRegistryFactory::FWriterImpl::EnsureVersePathChildOfRelations(
	ICoreProvider& Storage,
	const TArray<TPair<RowHandle, FPathData>>& TouchedRows)
{
	using namespace UE::Editor::DataStorage;

	// Ensures every ancestor of each touched row has a stub row and that the VersePathChildOf
	// chain is fully connected; the walk itself lives in VersePathRowUtils.
	for (const TPair<RowHandle, FPathData>& Pair : TouchedRows)
	{
		const RowHandle LeafRow = Pair.Key;
		if (LeafRow == InvalidRowHandle)
		{
			continue;
		}

		// Normalize before slicing so every ancestor stub inherits the canonical key form.
		const FString LeafPath = UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(Pair.Value.Path.ToString()));
		VersePathRowUtils::EnsureAncestorChain(
			Storage, VersePathDomainTable, VersePathModuleTable, VersePathChildOfRelation, LeafPath, LeafRow);
	}
}

void UTedsVersePathRegistryFactory::FWriterImpl::PerformInitialSync(ICoreProvider& Storage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::VersePathRegistry;

	const IVersePathRegistryView& VPR = *Registry;

	TArray<RowHandle> IsVarRows;
	TArray<RowHandle> IsAbstractRows;
	TArray<RowHandle> IsFinalRows;
	TArray<RowHandle> IsEpicInternalRows;
	TArray<RowHandle> IsIgnoreAccessSpecifiersRows;

	TArray<TPair<RowHandle, FPathData>> InitialRows;

	struct FPathSnapshot
	{
		FPathHandle Handle;
		FPathData PathData;
		UE::Core::FStrongVersePath StrongPath;
	};
	// Size in bytes of each mem-stack page of the snapshot.
	constexpr int32 SnapshotPageSize = 16384;
	// Lives until the function returns: PathData.Path is weak, and the strong paths here keep it valid once the
	// registry's lock is released, including for the copies in InitialRows. The mark then frees the pages.
	FMemMark Mark(FMemStack::Get());
	TPagedArray<FPathSnapshot, SnapshotPageSize, TMemStackAllocator<>> Snapshot;
	TSet<FPathHandle> FunctionHandles;

	// The walk holds the registry's lock, which is not recursive, so it only copies. Rows are written after it returns.
	VPR.ForEachPath([&Snapshot, &FunctionHandles](FPathHandle Handle, const FPathData& PathData)
		{
			if (PathData.Kind == EPathKind::Function)
			{
				FunctionHandles.Add(Handle);
				return;
			}

			Snapshot.Add(FPathSnapshot{.Handle = Handle, .PathData = PathData, .StrongPath = UE::Core::FStrongVersePath(PathData.Path)});
		});

	for (FPathSnapshot& Entry : Snapshot)
	{
		const FPathHandle Handle = Entry.Handle;
		FPathData& PathData = Entry.PathData;

		if (FunctionHandles.Contains(PathData.Parent))
		{
			continue;
		}

		const FString NormalizedPath = UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(PathData.Path.ToString()));

		if (const FTedsRowHandle ExistingRow = ResolveInternedRow(Storage, NormalizedPath);
			ExistingRow != FTedsRowHandle{})
		{
			PromoteRow(Storage, ExistingRow, PathData, Handle);
			InitialRows.Emplace(ExistingRow, MoveTemp(PathData));
			continue;
		}

		// Kind tag is provided by the per-kind table's schema; AddRow stamps it.
		const TableHandle TargetTable = TableForKind(PathData.Kind);
		const FTedsRowHandle Row = Storage.AddRow(TargetTable);

		if (GTedsVprLogPathInterning != 0)
		{
			UE_LOGF(LogTedsVersePathSync, Log,
				"Intern[InitialSync]: path='%ls' raw='%s' len=%d kind=%d",
				*NormalizedPath, *PathData.Path.ToString(), NormalizedPath.Len(), static_cast<int32>(PathData.Kind));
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
		if (PathData.IsFinal())
		{
			IsFinalRows.Add(Row);
		}
		if (PathData.IsEpicInternalScope())
		{
			IsEpicInternalRows.Add(Row);
		}
		if (PathData.IsIgnoreAccessSpecifiers())
		{
			IsIgnoreAccessSpecifiersRows.Add(Row);
		}

		InitialRows.Emplace(Row, MoveTemp(PathData));
	}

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
	BatchAdd(IsFinalRows, FVersePathIsFinalTag::StaticStruct());
	BatchAdd(IsEpicInternalRows, FVersePathEpicInternalTag::StaticStruct());
	BatchAdd(IsIgnoreAccessSpecifiersRows, FVersePathIgnoreAccessSpecifiersTag::StaticStruct());

	for (TPair<RowHandle, FPathData>& Pair : InitialRows)
	{
		RebuildRelations(Storage, Pair.Key, Pair.Value);
	}

	EnsureVersePathChildOfRelations(Storage, InitialRows);
}

void UTedsVersePathRegistryFactory::FWriterImpl::OnVprAppended(
	ICoreProvider& Storage, const FRegistryEvents& Events)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::VersePathRegistry;

	TRACE_CPUPROFILER_EVENT_SCOPE(UTedsVersePathRegistryFactory::FWriterImpl::OnVprAppended);

	const IVersePathRegistryView& VPR = *Registry;
	++OnVprAppendedCallCount;

	if (GTedsVprLogPathInterning != 0)
	{
		UE_LOGF(LogTedsVersePathSync, Log,
			"OnVprAppended[#%d]: added=%d updated=%d removed=%d",
			OnVprAppendedCallCount, Events.AddedPaths.Num(), Events.UpdatedPaths.Num(), Events.RemovedPaths.Num());

		// Log each incoming path as VPR delivers it, BEFORE any normalization or row interning.
		// Comparing the raw VPR path here against the Intern[...] log lines below will reveal
		// whether casing differences originate inside VPR or arise during our processing.
		for (const FPathHandle Handle : Events.AddedPaths)
		{
			FPathData PathData;
			if (VPR.TryGetPathData(Handle, PathData))
			{
				UE_LOGF(LogTedsVersePathSync, Log,
					"  Added: path='%s' kind=%d",
					*PathData.Path.ToString(), static_cast<int32>(PathData.Kind));
			}
		}
		for (const FPathHandle Handle : Events.UpdatedPaths)
		{
			FPathData PathData;
			if (VPR.TryGetPathData(Handle, PathData))
			{
				UE_LOGF(LogTedsVersePathSync, Log,
					"  Updated: path='%s' kind=%d",
					*PathData.Path.ToString(), static_cast<int32>(PathData.Kind));
			}
		}
		for (const TPair<FPathHandle, UE::Core::FStrongVersePath>& RemovedPair : Events.RemovedPaths)
		{
			UE_LOGF(LogTedsVersePathSync, Log,
				"  Removed: path='%s'",
				*RemovedPair.Value.ToString());
		}
	}

	// Handles are stable across registration, so a path in RemovedPaths is never also added or updated by the same event.
	for (const TPair<FPathHandle, UE::Core::FStrongVersePath>& RemovedPair : Events.RemovedPaths)
	{
		const FString Path = UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(RemovedPair.Value.ToString()));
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

	for (const FPathHandle Handle : Events.UpdatedPaths)
	{
		FPathData PathData;
		if (VPR.TryGetPathData(Handle, PathData))
		{
			if (PathData.Kind == EPathKind::Function)
			{
				// Functions get no row, so a row left from the path's previous kind goes.
				const FString VersePath = UE::Editor::DataStorage::NormalizeVersePathForLookup(FString(PathData.Path.ToString()));
				if (const RowHandle StaleRow = ResolveInternedRow(Storage, VersePath); StaleRow != InvalidRowHandle)
				{
					Storage.RemoveRow(StaleRow);
					Storage.RemoveRowMapping(VersePathMappingDomain, FMapKeyView(VersePath));
				}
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

	for (TPair<RowHandle, FPathData>& Pair : RowsToProcess)
	{
		RebuildRelations(Storage, Pair.Key, Pair.Value);
	}

	EnsureVersePathChildOfRelations(Storage, RowsToProcess);
}
