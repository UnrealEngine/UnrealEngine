// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabAccessSpecifierAnnotation.h"

#if WITH_EDITOR

#include "Containers/Map.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Misc/AssertionMacros.h"
#include "Serialization/Archive.h"

struct FRowResolution
{
	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
	UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;
	FString PathString;
};

static FRowResolution ResolvePrefabRow(const UEntityPrefab& Prefab)
{
	using namespace UE::Editor::DataStorage;

	FRowResolution Resolution;
	if (Prefab.GeneratedClass == nullptr)
	{
		return Resolution;
	}
	const UE::Core::FVersePath VersePath = Prefab.GeneratedClass->GetVersePath();
	if (!VersePath.IsValid())
	{
		return Resolution;
	}
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Storage == nullptr)
	{
		return Resolution;
	}
	Resolution.PathString = VersePath.ToString();
	Resolution.Row = Storage->LookupMappedRow(
		VersePathMappingDomain, FMapKeyView(FStringView(Resolution.PathString)));
	if (!Storage->IsRowAvailable(Resolution.Row))
	{
		return Resolution;
	}
	Resolution.Storage = Storage;
	return Resolution;
}

static TArray<FString> CaptureGrantPaths(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	UE::Editor::DataStorage::RowHandle PrefabRow,
	UE::Editor::DataStorage::RelationTypeHandle Relation)
{
	using namespace UE::Editor::DataStorage;

	TArray<FString> Result;
	if (Relation == InvalidRelationTypeHandle)
	{
		return Result;
	}
	Storage.ForEachRelationObject(Relation, PrefabRow,
		[&Storage, &Result](RowHandle Grantee)
		{
			FString Path = GetVersePathStringForRow(Storage, Grantee);
			if (!Path.IsEmpty())
			{
				Result.Add(MoveTemp(Path));
			}
		});
	Result.Sort();
	return Result;
}

static void RestoreGrants(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	UE::Editor::DataStorage::RowHandle PrefabRow,
	UE::Editor::DataStorage::RelationTypeHandle Relation,
	const TArray<FString>& DesiredPaths)
{
	using namespace UE::Editor::DataStorage;

	if (Relation == InvalidRelationTypeHandle)
	{
		return;
	}
	TMap<FString, RowHandle> CurrentByPath;
	Storage.ForEachRelationObject(Relation, PrefabRow,
		[&Storage, &CurrentByPath](RowHandle Grantee)
		{
			FString Path = GetVersePathStringForRow(Storage, Grantee);
			if (!Path.IsEmpty())
			{
				CurrentByPath.Add(MoveTemp(Path), Grantee);
			}
		});
	TSet<FString> DesiredSet(DesiredPaths);
	for (const TPair<FString, RowHandle>& Pair : CurrentByPath)
	{
		if (!DesiredSet.Contains(Pair.Key) && Storage.HasRelation(Relation, PrefabRow, Pair.Value))
		{
			Storage.DestroyRelation(Relation, PrefabRow, Pair.Value);
		}
	}
	for (const FString& Path : DesiredPaths)
	{
		if (CurrentByPath.Contains(Path))
		{
			continue;
		}

		const FString TargetKey = NormalizeVersePathForLookup(Path);
		const RowHandle TargetRow = Storage.LookupMappedRow(
			VersePathMappingDomain, FMapKeyView(FStringView(TargetKey)));
		if (!Storage.IsRowAvailable(TargetRow))
		{
			UE_LOG(LogEntity, Warning,
				TEXT("EntityPrefab access undo: grant target '%s' has no TEDS row; skipping."), *Path);
			continue;
		}
		if (!Storage.HasRelation(Relation, PrefabRow, TargetRow))
		{
			Storage.CreateRelation(Relation, PrefabRow, TargetRow);
		}
	}
}

FAccessSpecifierAnnotation::FAccessSpecifierAnnotation(const UEntityPrefab& Prefab)
{
	using namespace UE::Editor::DataStorage;

	const FRowResolution Resolution = ResolvePrefabRow(Prefab);
	if (Resolution.Storage == nullptr)
	{
		return;
	}
	ICoreProvider& Storage = *Resolution.Storage;
	const RowHandle PrefabRow = Resolution.Row;
	Snapshot.PrefabVersePath = Resolution.PathString;
	const FVersePathReadAccessColumn* ReadCol = Storage.GetColumn<FVersePathReadAccessColumn>(PrefabRow);
	Snapshot.bHadReadCol = (ReadCol != nullptr);
	Snapshot.ReadAccess = ReadCol ? TOptional<EVerseAccessLevel>(ReadCol->ReadAccess) : TOptional<EVerseAccessLevel>{};
	const FVersePathConstructorAccessColumn* ConstructCol = Storage.GetColumn<FVersePathConstructorAccessColumn>(PrefabRow);
	Snapshot.bHadConstructCol = (ConstructCol != nullptr);
	Snapshot.ConstructAccess = ConstructCol ? TOptional<EVerseAccessLevel>(ConstructCol->ConstructorAccess) : TOptional<EVerseAccessLevel>{};
	Snapshot.ReadGrantVersePaths = CaptureGrantPaths(Storage, PrefabRow,
		Storage.FindRelationType(VersePathGrantsReadAccessRelationName));
	Snapshot.ConstructGrantVersePaths = CaptureGrantPaths(Storage, PrefabRow,
		Storage.FindRelationType(VersePathGrantsConstructionAccessRelationName));
	Snapshot.bAuthored = Storage.HasColumns<FVersePathAccessAuthoredTag>(PrefabRow);
	Snapshot.bValid = true;
}

void FAccessSpecifierAnnotation::AddReferencedObjects(FReferenceCollector& Collector)
{
	// No UObject references; the snapshot only carries verse-path strings and enum values.
}

void FAccessSpecifierAnnotation::Serialize(FArchive& Ar)
{
	auto SerializeEnum = [&Ar](TOptional<EVerseAccessLevel>& Value)
	{
		bool bIsSet = Value.IsSet();
		Ar << bIsSet;
		int32 AsInt = Value.IsSet() ? static_cast<int32>(Value.GetValue()) : 0;
		Ar << AsInt;
		if (Ar.IsLoading())
		{
			Value = bIsSet ? TOptional<EVerseAccessLevel>(static_cast<EVerseAccessLevel>(AsInt)) : TOptional<EVerseAccessLevel>{};
		}
	};
	Ar << Snapshot.PrefabVersePath;
	SerializeEnum(Snapshot.ReadAccess);
	SerializeEnum(Snapshot.ConstructAccess);
	Ar << Snapshot.ReadGrantVersePaths;
	Ar << Snapshot.ConstructGrantVersePaths;
	Ar << Snapshot.bHadReadCol;
	Ar << Snapshot.bHadConstructCol;
	Ar << Snapshot.bAuthored;
	Ar << Snapshot.bValid;
}

void FAccessSpecifierAnnotation::Restore(const UEntityPrefab& Prefab) const
{
	using namespace UE::Editor::DataStorage;

	if (!Snapshot.bValid)
	{
		return;
	}
	const FRowResolution Resolution = ResolvePrefabRow(Prefab);
	if (Resolution.Storage == nullptr)
	{
		return;
	}
	if (!ensureMsgf(
		Resolution.PathString == Snapshot.PrefabVersePath,
		TEXT("EntityPrefab access undo: prefab verse-path drifted (snapshot='%s', current='%s'). Skipping restore."),
		*Snapshot.PrefabVersePath,
		*Resolution.PathString))
	{
		return;
	}
	ICoreProvider& Storage = *Resolution.Storage;
	const RowHandle PrefabRow = Resolution.Row;
	// Branch on the captured column-presence flags. If the column did not exist pre-edit, the
	// row must end up without it; unconditionally writing back would materialize a column that
	// breaks downstream HasColumns<> predicates (e.g. RowHasConstructorAccess) that gate UI
	// visibility, leaving the UI in a state the user never asked for.
	if (Snapshot.bHadReadCol)
	{
		if (FVersePathReadAccessColumn* Col = Storage.GetColumn<FVersePathReadAccessColumn>(PrefabRow))
		{
			Col->ReadAccess = Snapshot.ReadAccess.GetValue();
		}
		else
		{
			FVersePathReadAccessColumn NewCol{};
			NewCol.ReadAccess = Snapshot.ReadAccess.GetValue();
			Storage.AddColumn(PrefabRow, MoveTemp(NewCol));
		}
	}
	else if (Storage.HasColumns<FVersePathReadAccessColumn>(PrefabRow))
	{
		Storage.RemoveColumns<FVersePathReadAccessColumn>(PrefabRow);
	}
	if (Snapshot.bHadConstructCol)
	{
		if (FVersePathConstructorAccessColumn* Col = Storage.GetColumn<FVersePathConstructorAccessColumn>(PrefabRow))
		{
			Col->ConstructorAccess = Snapshot.ConstructAccess.GetValue();
		}
		else
		{
			FVersePathConstructorAccessColumn NewCol{};
			NewCol.ConstructorAccess = Snapshot.ConstructAccess.GetValue();
			Storage.AddColumn(PrefabRow, MoveTemp(NewCol));
		}
	}
	else if (Storage.HasColumns<FVersePathConstructorAccessColumn>(PrefabRow))
	{
		Storage.RemoveColumns<FVersePathConstructorAccessColumn>(PrefabRow);
	}
	RestoreGrants(Storage, PrefabRow,
		Storage.FindRelationType(VersePathGrantsReadAccessRelationName),
		Snapshot.ReadGrantVersePaths);
	RestoreGrants(Storage, PrefabRow,
		Storage.FindRelationType(VersePathGrantsConstructionAccessRelationName),
		Snapshot.ConstructGrantVersePaths);
	const bool bHasAuthored = Storage.HasColumns<FVersePathAccessAuthoredTag>(PrefabRow);
	if (Snapshot.bAuthored && !bHasAuthored)
	{
		Storage.AddColumn<FVersePathAccessAuthoredTag>(PrefabRow);
	}
	else if (!Snapshot.bAuthored && bHasAuthored)
	{
		Storage.RemoveColumns<FVersePathAccessAuthoredTag>(PrefabRow);
	}
}

#endif // WITH_EDITOR
