// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Read/EntityMetaDataReaders.h"

#include "Algo/AnyOf.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/MeshComponentMetaData.h"
#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "MetaData/Read/TransformComponentMetaData.h"
#include "Read/EntityMetaDataReadersPrivate.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/MeshComponentMetaDataReaders.h"
#include "MeshEntityComponent.h"
#include "TransformEntityComponent.h"
#include "VerseVM/VVMNames.h"

namespace UE::EntityMetaData
{

namespace Read
{

/** Loading does not create the entity (nor any entity under it in the tree): there is nothing to read. */
static constexpr EIssue NotCreatedIssues = EIssue::ClassMissing | EIssue::TemplateChildMissing;

/** The metadata cannot say what the entity is: only loading it does. */
static constexpr EIssue UnavailableIssues = EIssue::BaseUnavailable | EIssue::RecordMissing | EIssue::NotRepresentable | EIssue::DuplicateMetadata | EIssue::MetaDataUnreadable;

/** Some of what the record says may differ from loading; the record's components say which parts (StaleFields, UncomposedComponents). */
static constexpr EIssue StaleIssues = EIssue::StaleRecord | EIssue::InheritsStaleRecord;

} // namespace Read

using Read::Private::FindRecordToRead;
using Read::Private::IsWaitingForCompose;
using Read::Private::FoldTransformOrigin;

/** The issues of the entity: the record's, or for a template-only entity the same hierarchy issues decided from its levels (GetResolvedEntityIssues). */
static EIssue GetIssues(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	// Every reader of a store starts here: readers are game thread only, as the store, the class metadata and the generated structs are
	check(IsInGameThread());
	return Read::GetResolvedEntityIssues(InEntityChain, InClassMetaData);
}

/** An empty composed record: what a reader reads for an entity no level recorded anything for. */
static const FEntityMetaDataComposedRecord& GetEmptyRecord()
{
	static const FEntityMetaDataComposedRecord Empty;
	return Empty;
}

/**
 * An empty composed record whose component list is unknown (FEntityMetaDataComposedRecord::bComponentListUnknown): what a reader reads for an
 * entity flagged stale that no level recorded anything for, so that the readers say the entity may hold components they cannot list.
 */
static const FEntityMetaDataComposedRecord& GetEmptyRecordOfUnknownComponents()
{
	static const FEntityMetaDataComposedRecord Empty = []()
	{
		FEntityMetaDataComposedRecord Record;
		Record.bComponentListUnknown = true;
		return Record;
	}();
	return Empty;
}

const FEntityMetaDataComposedRecord* Read::Private::PrepareRecordToRead(const FEntityMetaDataComposedRecord* InRecord, Read::FReadResult& InOutResult)
{
	if (EnumHasAnyFlags(InOutResult.Issues, Read::NotCreatedIssues))
	{
		InOutResult.Status = Read::EReadStatus::NotPresent;
		return nullptr;
	}
	if (EnumHasAnyFlags(InOutResult.Issues, Read::UnavailableIssues))
	{
		InOutResult.Status = Read::EReadStatus::Unavailable;
		return nullptr;
	}
	if (InRecord != nullptr)
	{
		return InRecord;
	}
	return EnumHasAnyFlags(InOutResult.Issues, Read::StaleIssues) ? &GetEmptyRecordOfUnknownComponents() : &GetEmptyRecord();
}

bool Read::Private::IsWaitingForCompose(const Compose::Private::FPrefabInheritanceChain& InEntityChain)
{
	if (InEntityChain.HasStoreEntity())
	{
		return InEntityChain.GetStore().IsComposeDirty(InEntityChain.StoreEntityId);
	}
	return InEntityChain.Store != nullptr && InEntityChain.Store->NumComposeDirty() > 0;
}

const FEntityMetaDataComposedRecord* Read::Private::FindRecordToRead(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, Read::FReadResult& OutResult)
{
	OutResult.Issues = GetIssues(InEntityChain, InClassMetaData);
	// Before the issues: they may be the ones of the entity's previous compose (a ClassMissing its new record no longer has), so neither Valid
	// nor NotPresent can be told
	if (IsWaitingForCompose(InEntityChain))
	{
		OutResult.Status = Read::EReadStatus::Unavailable;
		return nullptr;
	}
	// The record is not looked up when the issues stop the read
	if (EnumHasAnyFlags(OutResult.Issues, Read::NotCreatedIssues | Read::UnavailableIssues))
	{
		return PrepareRecordToRead(nullptr, OutResult);
	}
	return PrepareRecordToRead(Read::FindComposedRecord(InEntityChain, InClassMetaData), OutResult);
}

/**
 * Whether the record may lack or misplace a component:
 * - a component compose could not resolve (the component's class, hence its kind, is unknown, see
 *   FEntityMetaDataComposedRecord::UncomposedComponents);
 * - a component list that could not be read, at this level or a parent level, or an entity flagged stale that no level recorded anything
 *   for (FEntityMetaDataComposedRecord::bComponentListUnknown, see PrepareRecordToRead);
 * - a composed component whose class is gone (null).
 */
static bool MayHideComponents(const FEntityMetaDataComposedRecord& InRecord)
{
	// A composed component whose class is gone (reinstanced, then collected before a compose) may be the one a reader looks for: unresolved
	return !InRecord.UncomposedComponents.IsEmpty() || InRecord.bComponentListUnknown || Algo::AnyOf(InRecord.Components, [](const TPair<FName, FEntityMetaDataComposedComponent>& Pair) { return Pair.Value.Class == nullptr; });
}

/** Adds EIssue::PlaceholderClass to OutResult's issues when an unresolved component of InRecord has a placeholder class once loaded. */
static void AddPlaceholderIssue(const FEntityMetaDataComposedRecord& InRecord, Read::FReadResult& OutResult)
{
	if (InRecord.UncomposedComponents.ContainsByPredicate([](const FEntityMetaDataUncomposedComponent& Entry) { return Entry.bPlaceholderClass; }))
	{
		OutResult.Issues |= EIssue::PlaceholderClass;
	}
}

/**
 * Adds the name of each uncomposed component of InRecord to OutResult's UnresolvedComponents, and EIssue::PlaceholderClass when one has a
 * placeholder class.
 *
 * An unknown component list (FEntityMetaDataComposedRecord::bComponentListUnknown) names no component, so it adds no field. The reader's
 * status already says it (MayHideComponents).
 */
static void AddUnresolvedFields(const FEntityMetaDataComposedRecord& InRecord, Read::FReadResult& OutResult)
{
	for (const FEntityMetaDataUncomposedComponent& Uncomposed : InRecord.UncomposedComponents)
	{
		OutResult.UnresolvedComponents.AddUnique(Uncomposed.Name);
	}
	AddPlaceholderIssue(InRecord, OutResult);
}

/**
 * The status of a reader of one component (InComponent, null when the record has none) that reads the fields InIsUsed says:
 * - NotPresent when the component is absent;
 * - Unavailable when the component is absent but an unresolved component may be that component, or when the record rules of the
 *   component's class are refused (RecordRulesRefused);
 * - Stale when a field the reader reads is stale or an unresolved component may replace the component;
 * - Valid otherwise.
 */
static void SetComponentStatus(const FEntityMetaDataComposedRecord& InRecord, const FEntityMetaDataComposedComponent* InComponent, TFunctionRef<bool(FName Field)> InIsUsed, Read::FReadResult& InOutResult)
{
	const bool bMayHide = MayHideComponents(InRecord);
	if (InComponent == nullptr)
	{
		InOutResult.Status = bMayHide ? Read::EReadStatus::Unavailable : Read::EReadStatus::NotPresent;
		AddPlaceholderIssue(InRecord, InOutResult);
		return;
	}
	if (InComponent->Class != nullptr && Generated::AreRecordRulesRefused(*InComponent->Class))
	{
		InOutResult.Status = Read::EReadStatus::Unavailable;
		InOutResult.Issues |= EIssue::RecordRulesRefused;
		return;
	}
	for (const FEntityMetaDataRecordPath& Path : InComponent->StaleFields)
	{
		// The reader is asked about the path's first segment as one name, as a component field is named ("Details[D0]" for an array element).
		// A segment too long for a name counts as used: the reader reads Stale, the safe side
		FName Field;
		if (Path.IsEmpty() || !Path[0].TryMakeName(Field) || InIsUsed(Field))
		{
			InOutResult.StaleFields.AddUnique(Path);
		}
	}
	if (bMayHide)
	{
		AddUnresolvedFields(InRecord, InOutResult);
	}
	InOutResult.Status = bMayHide || InOutResult.HasStaleEntries() ? Read::EReadStatus::Stale : Read::EReadStatus::Valid;
}

/**
 * The status of a read of InComponent's values, once SetComponentStatus decided its presence.
 *
 * Results:
 *   - Unavailable, stale entries cleared, when the component holds no values: no defaults level for its class, or an inherited component
 *     kept without values because a parent level could not compose it;
 *   - else the status is left as it is.
 *
 * The status is Unavailable because the value is unknown, not absent.
 *   - A world transform folding it reads Unavailable rather than skipping it as an entity without a transform.
 *   - A mesh is not read as having no material slot.
 */
static void RefineStatusForMissingValues(const FEntityMetaDataComposedComponent* InComponent, Read::FReadResult& InOutResult)
{
	if (InOutResult.HasOutput() && InComponent->Payload.GetScriptStruct() == nullptr)
	{
		InOutResult.Status = Read::EReadStatus::Unavailable;
		InOutResult.ResetStaleEntries();
	}
}

/**
 * The mesh component the readers of InEntityChain's mesh class read (GetMeshAssetPath, GetMeshComponentClass), or null when there is
 * nothing to read: OutResult's status then says why (the entity's, FindRecordToRead, or the component's, SetComponentStatus). OutRecord is
 * the record holding it.
 *
 * No field is used, because the mesh follows from the component's class, which no stale value changes.
 */
static const FEntityMetaDataComposedComponent* FindMeshComponentToRead(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, Read::FReadResult& OutResult, const FEntityMetaDataComposedRecord*& OutRecord)
{
	OutRecord = FindRecordToRead(InEntityChain, InClassMetaData, OutResult);
	if (OutRecord == nullptr)
	{
		return nullptr;
	}
	const FEntityMetaDataComposedComponent* Component = OutRecord->FindComponentOfKeyType<verse::mesh_component>();
	SetComponentStatus(*OutRecord, Component, [](FName) { return false; }, OutResult);
	return OutResult.HasOutput() ? Component : nullptr;
}

/** The registered component reader that fills InValuesStruct (FComponentReader::GetValuesStruct), or null when none does. */
static const Read::FComponentReader* FindComponentReaderOfValues(const UScriptStruct* InValuesStruct)
{
	const Read::FComponentReader* Found = nullptr;
	Read::ForEachComponentReader([InValuesStruct, &Found](const Read::FComponentReader& Reader)
	{
		if (Found == nullptr && InValuesStruct != nullptr && Reader.GetValuesStruct && Reader.GetValuesStruct() == InValuesStruct)
		{
			Found = &Reader;
		}
	});
	return Found;
}

Read::FReadResult Read::Private::ReadComponentValues(const FEntityMetaDataComposedRecord& InRecord, EIssue InIssues, const UScriptStruct* InValuesStruct, void* OutValues)
{
	const FMetaDataUseScope UseScope;
	FReadResult Result;
	Result.Issues = InIssues;
	if (PrepareRecordToRead(&InRecord, Result) == nullptr)
	{
		return Result;
	}
	const FComponentReader* Reader = FindComponentReaderOfValues(InValuesStruct);
	if (!ensureMsgf(Reader != nullptr && Reader->FindComponent && Reader->Read, TEXT("No component reader fills %s"), *GetNameSafe(InValuesStruct)))
	{
		Result.Status = EReadStatus::Unavailable;
		return Result;
	}
	const FEntityMetaDataComposedComponent* Component = Reader->FindComponent(InRecord);
	const UClass* ComponentClass = Component != nullptr ? Component->Class.Get() : nullptr;
	SetComponentStatus(InRecord, Component, [Reader, ComponentClass](FName Field) { return ComponentClass != nullptr && Reader->IsFieldUsed && Reader->IsFieldUsed(*ComponentClass, Field); }, Result);
	// Without a component SetComponentStatus gives no output (NotPresent, or Unavailable when an unresolved component may be it)
	if (Component == nullptr || !Result.HasOutput())
	{
		return Result;
	}
	if (Reader->RefineStatus)
	{
		Reader->RefineStatus(InRecord, *Component, Result);
	}
	RefineStatusForMissingValues(Component, Result);
	TArray<FName> StaleSources;
	if (Result.HasOutput() && !Reader->Read(InRecord, OutValues, &StaleSources))
	{
		// A Read may refuse a record the rules accept (the transform's, when the payload holds no local transform of the expected type): the
		// component is present but has no value to build, unknown, not absent. Unavailable rather than values left half built
		Result.Status = EReadStatus::Unavailable;
		Result.ResetStaleEntries();
	}
	else if (Result.HasOutput() && !StaleSources.IsEmpty())
	{
		// A field the reader reads kept its seed for this entity: its value may differ from loading's
		for (const FName Source : StaleSources)
		{
			Result.StaleSources.AddUnique(Source);
		}
		Result.Status = EReadStatus::Stale;
	}
	return Result;
}

Read::FReadResult Read::Private::ReadComponentValues(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, const UScriptStruct* InValuesStruct, void* OutValues)
{
	const FMetaDataUseScope UseScope;
	FReadResult Result;
	const FEntityMetaDataComposedRecord* Record = FindRecordToRead(InEntityChain, InClassMetaData, Result);
	if (Record == nullptr)
	{
		return Result;
	}
	return Private::ReadComponentValues(*Record, Result.Issues, InValuesStruct, OutValues);
}

void Read::Private::FoldTransformOrigin(const FEntityMetaDataTransformComponentValues& InLocal, Read::FReadResult& OutWorld)
{
	if (!InLocal.bOriginSet)
	{
		return;
	}
	// @todo_sg_metadata support entity origins (entity_origin): record the origin entity's reference so that the world transform is the local
	// transform times the origin entity's world transform; needs an object reference table in the record
	const FProperty* Origin = Rules::FindPropertyByVerseName(*verse::transform_component::StaticClass(), verse::transform_component::GetOriginVerseName());
	OutWorld.Issues |= EIssue::UnrecordedValueSet;
	OutWorld.Status = Read::EReadStatus::Unavailable;
	OutWorld.UnavailableFields.AddUnique(FEntityMetaDataRecordPath(Origin != nullptr ? Origin->GetFName() : ::Verse::Names::VersePropToUEFName(verse::transform_component::GetOriginVerseName().ToString())));
}

void Read::Private::FoldReadResult(const Read::FReadResult& InSource, Read::FReadResult& InOutResult)
{
	InOutResult.Issues |= InSource.Issues;
	for (const FEntityMetaDataRecordPath& Field : InSource.UnavailableFields)
	{
		InOutResult.UnavailableFields.AddUnique(Field);
	}
	if (InSource.Status == Read::EReadStatus::Unavailable)
	{
		InOutResult.Status = Read::EReadStatus::Unavailable;
	}
	else if (InSource.Status == Read::EReadStatus::Stale && InOutResult.Status != Read::EReadStatus::Unavailable)
	{
		InOutResult.Status = Read::EReadStatus::Stale;
		InOutResult.AppendStaleEntries(InSource);
	}
	if (InOutResult.Status == Read::EReadStatus::Unavailable)
	{
		InOutResult.ResetStaleEntries();
	}
}

const FEntityMetaDataComposedRecord* Read::FindComposedRecord(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	return FindComposedMetaData<FEntityMetaDataComposedRecord>(InEntityChain, InClassMetaData);
}

void Read::GetComponentClasses(const FEntityMetaDataComposedRecord& InRecord, TArray<TPair<FName, FTopLevelAssetPath>>& OutComponents)
{
	OutComponents.Reset();
	for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : InRecord.Components)
	{
		OutComponents.Emplace(Pair.Key, Pair.Value.ClassPath);
	}
}

Read::FReadResult Read::Private::GetEntityReadResult(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	const FMetaDataUseScope UseScope;
	FReadResult Result;
	const FEntityMetaDataComposedRecord* Record = FindRecordToRead(InEntityChain, InClassMetaData, Result);
	if (Record == nullptr)
	{
		return Result;
	}
	const bool bMayHide = MayHideComponents(*Record);
	if (bMayHide)
	{
		AddUnresolvedFields(*Record, Result);
	}
	bool bStaleValues = false;
	for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : Record->Components)
	{
		bStaleValues |= !Pair.Value.StaleFields.IsEmpty();
	}
	Result.Status = bMayHide || bStaleValues || EnumHasAnyFlags(Result.Issues, Read::StaleIssues) ? EReadStatus::Stale : EReadStatus::Valid;
	return Result;
}

Read::FReadResult Read::Private::GetComponentReadResult(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FName InComponentName)
{
	const FMetaDataUseScope UseScope;
	FReadResult Result;
	const FEntityMetaDataComposedRecord* Record = FindRecordToRead(InEntityChain, InClassMetaData, Result);
	if (Record == nullptr)
	{
		return Result;
	}
	const FEntityMetaDataComposedComponent* Component = Record->Components.Find(InComponentName);
	SetComponentStatus(*Record, Component, [](FName) { return true; }, Result);
	RefineStatusForMissingValues(Component, Result);
	return Result;
}

const TCHAR* Read::LexToString(Read::EReadStatus InStatus)
{
	switch (InStatus)
	{
	case Read::EReadStatus::Valid:
		return TEXT("Valid");
	case Read::EReadStatus::Stale:
		return TEXT("Stale");
	case Read::EReadStatus::Unavailable:
		return TEXT("Unavailable");
	case Read::EReadStatus::NotPresent:
		return TEXT("NotPresent");
	}
	return TEXT("Unknown");
}

Read::FReadResult Read::GetMeshAssetPath(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FSoftObjectPath& OutPath)
{
	const FMetaDataUseScope UseScope;
	FReadResult Result;
	const FEntityMetaDataComposedRecord* Record = nullptr;
	if (FindMeshComponentToRead(InEntityChain, InClassMetaData, Result, Record) == nullptr)
	{
		return Result;
	}
	if (!Read::DrawsMeshAsset(*Record))
	{
		Read::SetMeshNotFromAsset(Result);
		return Result;
	}
	OutPath = GetMeshAssetPathFromRecord(*Record);
	return Result;
}

Read::FReadResult Read::GetMeshComponentClass(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FTopLevelAssetPath& OutClass)
{
	const FMetaDataUseScope UseScope;
	Read::FReadResult Result;
	const FEntityMetaDataComposedRecord* Record = nullptr;
	const FEntityMetaDataComposedComponent* Component = FindMeshComponentToRead(InEntityChain, InClassMetaData, Result, Record);
	if (Component == nullptr)
	{
		return Result;
	}
	OutClass = Component->ClassPath;
	return Result;
}

Read::FReadResult Read::GetComponentClasses(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<TPair<FName, FTopLevelAssetPath>>& OutComponents)
{
	const FMetaDataUseScope UseScope;
	FReadResult Result;
	const FEntityMetaDataComposedRecord* Record = FindRecordToRead(InEntityChain, InClassMetaData, Result);
	if (Record == nullptr)
	{
		return Result;
	}
	OutComponents.Reset();
	GetComponentClasses(*Record, OutComponents);
	Result.Status = EReadStatus::Valid;
	if (MayHideComponents(*Record))
	{
		AddUnresolvedFields(*Record, Result);
		Result.Status = EReadStatus::Stale;
	}
	return Result;
}

Read::FReadResult Read::ReadResolvedChildren(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<Compose::Private::FPrefabInheritanceChain>& OutChildren)
{
	const FMetaDataUseScope UseScope;
	FReadResult Result;
	if (FindRecordToRead(InEntityChain, InClassMetaData, Result) == nullptr)
	{
		return Result;
	}
	// Waiting for its compose, a stored child of the entity: a child's compose-time issues (TemplateChildMissing, ClassMissing), which decide
	// whether it is listed, may be the ones of its previous compose. A child can wait under a parent that does not (the child's own package
	// applied)
	const bool bChildWaitingForCompose = InEntityChain.HasStoreEntity() && !InEntityChain.GetStore().ForEachChildBreakable(InEntityChain.StoreEntityId, [&InEntityChain](FEntityMetaDataId InChildId) { return !InEntityChain.GetStore().IsComposeDirty(InChildId); });
	if (bChildWaitingForCompose)
	{
		Result.Status = EReadStatus::Unavailable;
		return Result;
	}
	GetResolvedChildren(InEntityChain, InClassMetaData, OutChildren);
	// A stale level (the entity's own record, or a level the entity folds from) may hold removals or children that could not be read: the
	// list may miss a child or hold a child loading does not create. So may a listed stored child whose base is unknown (BaseUnavailable): a
	// child whose own record could not be read and that no level of the entity creates is kept so, as loading may or may not create it
	// (HierarchyLoadingRules::DoesLoadingCreateChildEntity answers Unknown)
	const bool bChildMayNotBeCreated = OutChildren.ContainsByPredicate([](const Compose::Private::FPrefabInheritanceChain& InChild) { return InChild.HasStoreEntity() && EnumHasAnyFlags(InChild.GetStore().GetEntityIssues(InChild.StoreEntityId), EIssue::BaseUnavailable); });
	Result.Status = EnumHasAnyFlags(Result.Issues, Read::StaleIssues) || bChildMayNotBeCreated ? EReadStatus::Stale : EReadStatus::Valid;
	return Result;
}

} // namespace UE::EntityMetaData
