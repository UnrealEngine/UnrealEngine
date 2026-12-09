// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsVersePathClassAccessAnnotation.h"

#if WITH_EDITOR

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "Serialization/Archive.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathClassRow.h"
#include "TedsVersePathRegistry.h"
#include "TedsVersePathRegistryColumns.h"
#include "UObject/Class.h"
#include "VersePathRowUtils.h"

namespace UE::Editor::DataStorage::VersePathClassAccessAnnotation::Private
{
	// Every live annotation, so a restore can tell its own annotations from any other ITransactionObjectAnnotation.
	TSet<const ITransactionObjectAnnotation*>& GetLiveAnnotations()
	{
		static TSet<const ITransactionObjectAnnotation*> LiveAnnotations;
		return LiveAnnotations;
	}

	struct FRowResolution
	{
		ICoreProvider* Storage = nullptr;
		RowHandle Row = InvalidRowHandle;
		FString PathString;
	};

	FRowResolution ResolveClassRow(const UClass& Class)
	{
		FRowResolution Resolution;
		const UE::Core::FVersePath VersePath = Class.GetVersePath();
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
		const RowHandle Row = ResolveClassVersePathRow(*Storage, Class).GetValueOr(FTedsRowHandle{});
		if (GetVersePathKind(*Storage, Row).GetValueOr(EVersePathKind::Undetermined) != EVersePathKind::Class)
		{
			return Resolution;
		}
		Resolution.Storage = Storage;
		Resolution.Row = Row;
		return Resolution;
	}

	// Unset when the grants can't be read, so a snapshot never records "no grants" by mistake.
	TOptional<TArray<FString>> CaptureGrantPaths(ICoreProvider& Storage, RowHandle Row, EVersePathAccessSetting Verb)
	{
		TValueOrError<TArray<FString>, UE::UnifiedError::FError> Grants = GetVersePathAccessGrants(Storage, Row, Verb);
		if (Grants.HasError())
		{
			UE_LOGF(LogTedsVersePathSync, Warning, "Prefab access undo: could not capture grants. %ls",
				*Grants.GetError().CreateErrorMessage().ToString());
			return {};
		}
		TArray<FString> Result = Grants.StealValue();
		Result.Sort();
		return Result;
	}

	void RestoreGrants(ICoreProvider& Storage, RowHandle Row, EVersePathAccessSetting Verb, const TArray<FString>& DesiredPaths)
	{
		const TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> Grantees = GetVersePathAccessGranteeRows(Storage, Row, Verb);
		if (Grantees.HasError())
		{
			UE_LOGF(LogTedsVersePathSync, Warning, "Prefab access undo: could not read grants. %ls",
				*Grantees.GetError().CreateErrorMessage().ToString());
			return;
		}

		TMap<FString, RowHandle> CurrentByPath;
		for (const RowHandle Grantee : Grantees.GetValue())
		{
			FString Path = GetVersePathStringForRow(Storage, Grantee).GetValueOr(FString());
			if (!Path.IsEmpty())
			{
				CurrentByPath.Add(MoveTemp(Path), Grantee);
			}
		}
		TSet<FString> DesiredSet(DesiredPaths);
		for (const TPair<FString, RowHandle>& Pair : CurrentByPath)
		{
			if (!DesiredSet.Contains(Pair.Key))
			{
				const TValueOrError<void, UE::UnifiedError::FError> Result =
					ReplaceVersePathAccessGrant(Storage, Row, Verb, /*OldGrantee=*/ Pair.Value, /*NewGrantee=*/ InvalidRowHandle);
				if (Result.HasError())
				{
					UE_LOGF(LogTedsVersePathSync, Warning, "Prefab access undo: could not remove the grant to '%ls'. %ls",
						*Pair.Key, *Result.GetError().CreateErrorMessage().ToString());
				}
			}
		}
		for (const FString& Path : DesiredPaths)
		{
			if (CurrentByPath.Contains(Path))
			{
				continue;
			}

			const RowHandle TargetRow = ResolveVersePathRow(Storage, Path).GetValueOr(FTedsRowHandle{});
			if (TargetRow == InvalidRowHandle)
			{
				UE_LOGF(LogTedsVersePathSync, Warning, "Prefab access undo: grant target '%ls' has no row; skipping.", *Path);
				continue;
			}
			const TValueOrError<void, UE::UnifiedError::FError> Result =
				ReplaceVersePathAccessGrant(Storage, Row, Verb, /*OldGrantee=*/ InvalidRowHandle, /*NewGrantee=*/ TargetRow);
			if (Result.HasError())
			{
				UE_LOGF(LogTedsVersePathSync, Warning, "Prefab access undo: could not grant '%ls'. %ls",
					*Path, *Result.GetError().CreateErrorMessage().ToString());
			}
		}
	}

	void RestoreReadAccess(ICoreProvider& Storage, RowHandle Row, const TOptional<EVerseAccessLevel>& Access)
	{
		if (!Access.IsSet())
		{
			Storage.RemoveColumns<FVersePathReadAccessColumn>(Row);
		}
		else if (FVersePathReadAccessColumn* Column = Storage.GetColumn<FVersePathReadAccessColumn>(Row))
		{
			Column->ReadAccess = Access.GetValue();
		}
		else
		{
			Storage.AddColumn(Row, FVersePathReadAccessColumn{ .ReadAccess = Access.GetValue() });
		}
	}

	void RestoreConstructAccess(ICoreProvider& Storage, RowHandle Row, const TOptional<EVerseAccessLevel>& Access)
	{
		if (!Access.IsSet())
		{
			Storage.RemoveColumns<FVersePathConstructorAccessColumn>(Row);
		}
		else if (FVersePathConstructorAccessColumn* Column = Storage.GetColumn<FVersePathConstructorAccessColumn>(Row))
		{
			Column->ConstructorAccess = Access.GetValue();
		}
		else
		{
			Storage.AddColumn(Row, FVersePathConstructorAccessColumn{ .ConstructorAccess = Access.GetValue() });
		}
	}
} // namespace UE::Editor::DataStorage::VersePathClassAccessAnnotation::Private

namespace UE::Editor::DataStorage
{
	FVersePathClassAccessAnnotation::FVersePathClassAccessAnnotation()
	{
		VersePathClassAccessAnnotation::Private::GetLiveAnnotations().Add(this);
	}

	FVersePathClassAccessAnnotation::FVersePathClassAccessAnnotation(const UClass& Class)
	{
		using namespace VersePathClassAccessAnnotation::Private;

		GetLiveAnnotations().Add(this);
		const FRowResolution Resolution = ResolveClassRow(Class);
		if (Resolution.Storage == nullptr)
		{
			return;
		}
		ICoreProvider& Storage = *Resolution.Storage;
		const RowHandle Row = Resolution.Row;
		Snapshot.ClassVersePath = Resolution.PathString;
		if (const FVersePathReadAccessColumn* ReadColumn = Storage.GetColumn<FVersePathReadAccessColumn>(Row))
		{
			Snapshot.ReadAccess = ReadColumn->ReadAccess;
		}
		if (const FVersePathConstructorAccessColumn* ConstructColumn = Storage.GetColumn<FVersePathConstructorAccessColumn>(Row))
		{
			Snapshot.ConstructAccess = ConstructColumn->ConstructorAccess;
		}
		TOptional<TArray<FString>> ReadGrantPaths = CaptureGrantPaths(Storage, Row, EVersePathAccessSetting::Read);
		TOptional<TArray<FString>> ConstructGrantPaths = CaptureGrantPaths(Storage, Row, EVersePathAccessSetting::Construct);
		if (!ReadGrantPaths.IsSet() || !ConstructGrantPaths.IsSet())
		{
			return;
		}
		Snapshot.ReadGrantVersePaths = MoveTemp(ReadGrantPaths.GetValue());
		Snapshot.ConstructGrantVersePaths = MoveTemp(ConstructGrantPaths.GetValue());
		Snapshot.bAuthored = Storage.HasColumns<FVersePathAccessAuthoredTag>(Row);
		Snapshot.bHasRegistryHandle = VersePathRowUtils::HasVersePathRegistryHandle(Storage, Row);
		Snapshot.bValid = true;
	}

	FVersePathClassAccessAnnotation::~FVersePathClassAccessAnnotation()
	{
		VersePathClassAccessAnnotation::Private::GetLiveAnnotations().Remove(this);
	}

	const FVersePathClassAccessAnnotation* FVersePathClassAccessAnnotation::TryGet(const ITransactionObjectAnnotation& Annotation)
	{
		return VersePathClassAccessAnnotation::Private::GetLiveAnnotations().Contains(&Annotation)
			? static_cast<const FVersePathClassAccessAnnotation*>(&Annotation)
			: nullptr;
	}

	void FVersePathClassAccessAnnotation::AddReferencedObjects(FReferenceCollector& Collector)
	{
		// No UObject references; the snapshot only carries Verse path strings and enum values.
	}

	void FVersePathClassAccessAnnotation::Serialize(FArchive& Ar)
	{
		// Loaded bytes can come from another editor (multi-user sessions), so an unknown level invalidates the snapshot.
		bool bLoadedUnknownLevel = false;
		auto SerializeAccess = [&Ar, &bLoadedUnknownLevel](TOptional<EVerseAccessLevel>& Value) -> void
		{
			bool bIsSet = Value.IsSet();
			Ar << bIsSet;
			int32 AsInt = Value.IsSet() ? static_cast<int32>(Value.GetValue()) : 0;
			Ar << AsInt;
			if (Ar.IsLoading())
			{
				const bool bKnownLevel = StaticEnum<EVerseAccessLevel>()->IsValidEnumValue(AsInt);
				bLoadedUnknownLevel |= bIsSet && !bKnownLevel;
				Value = bIsSet && bKnownLevel ? TOptional<EVerseAccessLevel>(static_cast<EVerseAccessLevel>(AsInt)) : TOptional<EVerseAccessLevel>{};
			}
		};
		Ar << Snapshot.ClassVersePath;
		SerializeAccess(Snapshot.ReadAccess);
		SerializeAccess(Snapshot.ConstructAccess);
		Ar << Snapshot.ReadGrantVersePaths;
		Ar << Snapshot.ConstructGrantVersePaths;
		Ar << Snapshot.bAuthored;
		Ar << Snapshot.bHasRegistryHandle;
		Ar << Snapshot.bValid;
		if (bLoadedUnknownLevel)
		{
			Snapshot.bValid = false;
		}
	}

	void FVersePathClassAccessAnnotation::Restore(const UClass& Class) const
	{
		using namespace VersePathClassAccessAnnotation::Private;

		if (!Snapshot.bValid)
		{
			return;
		}
		const FRowResolution Resolution = ResolveClassRow(Class);
		if (Resolution.Storage == nullptr)
		{
			return;
		}
		if (!ensureMsgf(
			Resolution.PathString == Snapshot.ClassVersePath,
			TEXT("Prefab access undo: class Verse path drifted (snapshot='%s', current='%s'). Skipping restore."),
			*Snapshot.ClassVersePath,
			*Resolution.PathString))
		{
			return;
		}
		ICoreProvider& Storage = *Resolution.Storage;
		const RowHandle Row = Resolution.Row;

		// A row a Verse compile took over since the snapshot has the compile's access now, unless it is authored: the compile keeps authored
		// access, so the edit is still there to undo. A row the compile already owned was edited on purpose.
		if (!Snapshot.bHasRegistryHandle && VersePathRowUtils::HasVersePathRegistryHandle(Storage, Row)
			&& !Storage.HasColumns<FVersePathAccessAuthoredTag>(Row))
		{
			return;
		}

		RestoreReadAccess(Storage, Row, Snapshot.ReadAccess);
		RestoreConstructAccess(Storage, Row, Snapshot.ConstructAccess);
		RestoreGrants(Storage, Row, EVersePathAccessSetting::Read, Snapshot.ReadGrantVersePaths);
		RestoreGrants(Storage, Row, EVersePathAccessSetting::Construct, Snapshot.ConstructGrantVersePaths);

		// Grant restores tag the row authored; set last so the captured state wins.
		if (Snapshot.bAuthored)
		{
			Storage.AddColumn<FVersePathAccessAuthoredTag>(Row);
		}
		else
		{
			Storage.RemoveColumns<FVersePathAccessAuthoredTag>(Row);
		}
	}

	TSharedPtr<ITransactionObjectAnnotation> FVersePathClassTransactionAccess::MakeClassAccessAnnotation(const UClass* Class)
	{
		if (Class == nullptr)
		{
			return MakeShared<FVersePathClassAccessAnnotation>();
		}
		return MakeShared<FVersePathClassAccessAnnotation>(*Class);
	}

	void FVersePathClassTransactionAccess::RestoreClassAccessAnnotation(const UClass& Class, const ITransactionObjectAnnotation& Annotation)
	{
		if (const FVersePathClassAccessAnnotation* ClassAccessAnnotation = FVersePathClassAccessAnnotation::TryGet(Annotation))
		{
			ClassAccessAnnotation->Restore(Class);
		}
	}
} // namespace UE::Editor::DataStorage

#endif // WITH_EDITOR
