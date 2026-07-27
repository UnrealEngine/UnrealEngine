// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseFieldAccessAnnotation.h"

#if WITH_EDITOR

#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Serialization/Archive.h"
#include "Templates/UnrealTemplate.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseFields/VerseFieldsColumns.h"

namespace VerseFieldAccessAnnotationLocals
{
	using namespace UE::Editor::DataStorage;

	// Object -> value row -> Field row (via VerseFieldValueOf).
	RowHandle ResolveFieldRow(ICoreProvider& Storage, ICompatibilityProvider& Compatibility, const UObject& ValueObject)
	{
		const RowHandle ValueRow = Compatibility.FindRowWithCompatibleObject(&ValueObject);
		return UE::EntityEditor::VerseFields::FindFieldRowForValue(Storage, ValueRow);
	}

	// Helper to add/remove columns depending on presence of value
	template <typename ColumnType, typename ValueType>
	void SetColumnValueOrRemove(ICoreProvider& Storage, RowHandle Row, ValueType ColumnType::* Member, const TOptional<ValueType>& Value)
	{
		if (Value.IsSet())
		{
			ColumnType NewColumn{};
			NewColumn.*Member = Value.GetValue();
			Storage.AddColumn(Row, MoveTemp(NewColumn));
		}
		else
		{
			Storage.RemoveColumns<ColumnType>(Row);
		}
	}

	// Adds or removes TagType so its presence matches bShouldBePresent.
	template <typename TagType>
	void SetTagPresence(ICoreProvider& Storage, RowHandle Row, bool bShouldBePresent)
	{
		if (bShouldBePresent)
		{
			Storage.AddColumn<TagType>(Row);
		}
		else
		{
			Storage.RemoveColumns<TagType>(Row);
		}
	}
}

FVerseFieldAccessAnnotation::FVerseFieldAccessAnnotation(const UObject& ValueObject)
{
	using namespace UE::Editor::DataStorage;
	using namespace VerseFieldAccessAnnotationLocals;

	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	if (!Storage || !Compatibility)
	{
		return;
	}
	const RowHandle FieldRow = ResolveFieldRow(*Storage, *Compatibility, ValueObject);
	if (FieldRow == InvalidRowHandle)
	{
		return;
	}

	if (const FVerseReadAccessColumn* ReadColumn = Storage->GetColumn<FVerseReadAccessColumn>(FieldRow))
	{
		Snapshot.ReadAccess = ReadColumn->ReadAccess;
	}
	if (const FVerseWriteAccessColumn* WriteColumn = Storage->GetColumn<FVerseWriteAccessColumn>(FieldRow))
	{
		Snapshot.WriteAccess = WriteColumn->WriteAccess;
	}
	Snapshot.bHadVarTag = Storage->HasColumns<FVerseIsVarTag>(FieldRow);
	Snapshot.bHadFinalTag = Storage->HasColumns<FVerseIsFinalTag>(FieldRow);
	Snapshot.bValid = true;
}

void FVerseFieldAccessAnnotation::AddReferencedObjects(FReferenceCollector& Collector)
{
	// No UObject references; the snapshot only carries enum values and bools.
}

void FVerseFieldAccessAnnotation::Serialize(FArchive& Ar)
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
	SerializeEnum(Snapshot.ReadAccess);
	SerializeEnum(Snapshot.WriteAccess);
	Ar << Snapshot.bHadVarTag;
	Ar << Snapshot.bHadFinalTag;
	Ar << Snapshot.bValid;
}

void FVerseFieldAccessAnnotation::Restore(const UObject& ValueObject) const
{
	using namespace UE::Editor::DataStorage;
	using namespace VerseFieldAccessAnnotationLocals;

	if (!Snapshot.bValid)
	{
		return;
	}
	ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	if (!Storage || !Compatibility)
	{
		return;
	}
	const RowHandle FieldRow = ResolveFieldRow(*Storage, *Compatibility, ValueObject);
	if (FieldRow == InvalidRowHandle)
	{
		return;
	}

	// Reproduce the exact column present/absent shape captured at transaction open (see FSnapshot).
	SetColumnValueOrRemove(*Storage, FieldRow, &FVerseReadAccessColumn::ReadAccess, Snapshot.ReadAccess);
	SetColumnValueOrRemove(*Storage, FieldRow, &FVerseWriteAccessColumn::WriteAccess, Snapshot.WriteAccess);
	SetTagPresence<FVerseIsVarTag>(*Storage, FieldRow, Snapshot.bHadVarTag);
	SetTagPresence<FVerseIsFinalTag>(*Storage, FieldRow, Snapshot.bHadFinalTag);
}

#endif // WITH_EDITOR
