// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseFields/VerseFieldAccessAnnotation.h"

#if WITH_EDITOR

#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Serialization/Archive.h"
#include "Templates/UnrealTemplate.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseFields/VerseFieldsInternal.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseFieldAccessAnnotation, Log, All);

namespace UE::EntityEditor::VerseFields::Annotation::Private
{
	using namespace UE::Editor::DataStorage;

	// Object -> value row -> Field row (via VerseFieldValueOf).
	RowHandle ResolveFieldRow(ICoreProvider& Storage, ICompatibilityProvider& Compatibility, const UObject& ValueObject)
	{
		const RowHandle ValueRow = Compatibility.FindRowWithCompatibleObject(&ValueObject);
		return UE::EntityEditor::VerseFields::FindFieldRowForValue(Storage, ValueRow);
	}
}

FVerseFieldAccessAnnotation::FVerseFieldAccessAnnotation(const UObject& ValueObject)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::EntityEditor::VerseFields::Annotation::Private;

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

	Snapshot.ReadAccess = UE::EntityEditor::VerseFields::Private::FindAuthoredFieldAccess(
		*Storage, FieldRow, UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Read);
	Snapshot.WriteAccess = UE::EntityEditor::VerseFields::Private::FindAuthoredFieldAccess(
		*Storage, FieldRow, UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Write);
	Snapshot.ConstructAccess = UE::EntityEditor::VerseFields::Private::FindAuthoredFieldAccess(
		*Storage, FieldRow, UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Construct);
	Snapshot.bHadVarTag = UE::EntityEditor::VerseFields::IsFieldVar(*Storage, FieldRow);
	Snapshot.bHadFinalTag = UE::EntityEditor::VerseFields::IsFieldFinal(*Storage, FieldRow);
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
	SerializeEnum(Snapshot.ConstructAccess);
	Ar << Snapshot.bHadVarTag;
	Ar << Snapshot.bHadFinalTag;
	Ar << Snapshot.bValid;
}

void FVerseFieldAccessAnnotation::Restore(const UObject& ValueObject) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::EntityEditor::VerseFields::Annotation::Private;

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
	// The setters below only fail on a row that isn't a Field row, so check it once here.
	if (!UE::EntityEditor::VerseFields::IsFieldRow(*Storage, FieldRow))
	{
		UE_LOGF(LogVerseFieldAccessAnnotation, Warning, "Failed to restore Verse field state: row is not a Verse field row.");
		return;
	}

	// Reproduce the exact column present/absent shape captured at transaction open (see FSnapshot).
	UE::EntityEditor::VerseFields::Private::WriteAuthoredFieldAccess(
		*Storage, FieldRow, UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Read, Snapshot.ReadAccess);
	UE::EntityEditor::VerseFields::Private::WriteAuthoredFieldAccess(
		*Storage, FieldRow, UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Write, Snapshot.WriteAccess);
	UE::EntityEditor::VerseFields::Private::WriteAuthoredFieldAccess(
		*Storage, FieldRow, UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Construct, Snapshot.ConstructAccess);
	UE::EntityEditor::VerseFields::SetFieldVar(*Storage, FieldRow, Snapshot.bHadVarTag);
	UE::EntityEditor::VerseFields::SetFieldFinal(*Storage, FieldRow, Snapshot.bHadFinalTag);
}

namespace UE::EntityEditor::VerseFields
{
	TSharedPtr<ITransactionObjectAnnotation> MakeFieldTransactionAnnotation(const UObject* ValueObject)
	{
		if (ValueObject == nullptr)
		{
			return MakeShared<FVerseFieldAccessAnnotation>();
		}
		return MakeShared<FVerseFieldAccessAnnotation>(*ValueObject);
	}

	void RestoreFieldTransactionAnnotation(const UObject& ValueObject, const ITransactionObjectAnnotation& Annotation)
	{
		static_cast<const FVerseFieldAccessAnnotation&>(Annotation).Restore(ValueObject);
	}
}

#endif // WITH_EDITOR
