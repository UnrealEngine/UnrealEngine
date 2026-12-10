// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/Write/EntityMetaDataRecordWriter.h"

#if WITH_EDITORONLY_DATA

#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "Component.h"
#include "Entity.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Write/EntityMetaDataBuildRecord.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

namespace UE::EntityMetaData
{

/**
 * InOutSaveContext.Add of one of InEntity's payloads. Returns whether it was added.
 *
 * The builder refuses a payload only for a second entry of the same struct for the entity, a programming error it ensures on: the entity
 * adds its record and the marker once each, and nothing else adds entries for an entity. A refused record would be missing from the package
 * while the package keeps its marker, so the entity would read as inheriting everything from its prefab; the error names the entity and
 * the struct.
 */
static bool AddEntityPayload(const verse::entity& InEntity, FConstStructView InPayload, FPackageStructuredMetadataContext& InOutSaveContext)
{
	const bool bAdded = InOutSaveContext.Add(InPayload);
	UE_CLOGF(!bAdded, LogEntity, Error, "Entity metadata: the %ls payload of '%ls' was refused by the package structured metadata (a second payload of that struct on the entity?); the entity's metadata is incomplete.", InPayload.GetScriptStruct() != nullptr ? *InPayload.GetScriptStruct()->GetName() : TEXT("<none>"), *InEntity.GetPathName());
	return bAdded;
}

/**
 * Adds InEntity's record for this inheritance level to InOutSaveContext (Write::BuildEntityRecord).
 *
 * Results, the record is added when:
 *   - the level adds, removes or overrides anything;
 *   - the entity was created at this level (bCreatedAtThisLevel), even with nothing in the record: the reader knows the entity was not
 *     inherited;
 *   - the record is not representable (bNotRepresentable): the readers must not trust the record.
 * Otherwise the level inherits everything, which the absence of a record already says.
 *
 * When: on every save, by ContributeEntityMetaData: the record is what entity metadata is. The save in progress (InOutSaveContext's save
 * queries) answers which objects the package saves (RecordLoadingRules::IsSaved) and which names it holds (the record's tables,
 * FRecordTables).
 *
 * Why one record per entity, not per component: a store keeps one metadata struct per entity and struct type, so components cannot each
 * write one of the same type.
 */
static void ContributeEntityRecord(const verse::entity& InEntity, FPackageStructuredMetadataContext& InOutSaveContext)
{
	// The save in progress decides which objects the package writes (RecordLoadingRules::IsSaved) and which names it holds
	FEntityMetaDataSavedRecord Record;
	Write::BuildEntityRecord(InOutSaveContext, InEntity, Record);

	// An empty record is still written:
	//   - for an entity created at its level, so the reader knows it was created there rather than inherited
	//     (FEntityMetaDataSavedRecord::bCreatedAtThisLevel);
	//   - for a record the readers must not trust (bNotRepresentable).
	// Otherwise a level that adds, removes and overrides nothing inherits everything, which absence already says.
	// Whether the record holds only overrides on top of a prefab is in the record itself (FEntityMetaDataSavedRecord::Base), not the
	// structured metadata entry.
	// The builder copies the struct and serializes it at package save (UE::PackageStructuredMetadata::FBuilder::Build), so the encoding
	// (object references as package indices, every property written even at its default) is the format's choice, not the writer's.
	if (!Record.IsEmpty() || Record.bCreatedAtThisLevel || Record.bNotRepresentable)
	{
		AddEntityPayload(InEntity, FConstStructView::Make(Record), InOutSaveContext);
	}
}

/**
 * Marks the package as saved with entity metadata on: adds the package marker (FEntityMetaDataPackageMarker) to InOutSaveContext.
 *
 * Results:
 *   - added only for the package's outermost entities (no entity outer in the same package);
 *   - adds nothing for any other InEntity.
 *
 * Why:
 *   - an entity that changes nothing writes no record ("inherits everything");
 *   - a package saved with metadata off has no records either;
 *   - without the marker its entities would wrongly read as inheriting everything.
 *
 * Example, with a prefab P_Truck and Truck_1, an instance of P_Truck placed in a map M that changes nothing on Truck_1:
 *   - map M saved with metadata on: Truck_1 has no record (nothing changed); map M has the marker, so Truck_1 reads as inheriting
 *     everything from P_Truck (correct);
 *   - map M saved with metadata off: no records and no marker; every entity of map M reads MetaDataUnreadable instead of a wrong
 *     "inherits everything".
 */
static void ContributePackageMarker(const verse::entity& InEntity, FPackageStructuredMetadataContext& InOutSaveContext)
{
	// The reader needs one marker per package, so only the package's outermost entities carry it:
	//   - an entity whose nearest entity outer is in the same package is inside one that does;
	//   - every package saving entities has one (its topmost entity export);
	//   - an external entity package's own entity has its entity outer in another package.
	const verse::entity* OuterEntity = InEntity.GetTypedOuter<verse::entity>();
	if (OuterEntity != nullptr && OuterEntity->GetPackage() == InEntity.GetPackage())
	{
		return;
	}
	FEntityMetaDataPackageMarker Marker;
	Marker.Version = FEntityMetaDataPackageMarker::CurrentVersion;
	AddEntityPayload(InEntity, FConstStructView::Make(Marker), InOutSaveContext);
}

void Write::ContributeEntityMetaData(const verse::entity& InEntity, FPackageStructuredMetadataContext& InOutSaveContext)
{
	// The record first, then the marker: the marker is added even when the entity adds no record
	ContributeEntityRecord(InEntity, InOutSaveContext);
	ContributePackageMarker(InEntity, InOutSaveContext);
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
