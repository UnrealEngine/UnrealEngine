// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * The simulated save a record built outside a save is written for, since only a save knows what it writes (Tests::Hooks::MakeSaveQueries,
 * Tests::Hooks::FSimulatedSave), and a record built with the classes a scan would give it (Tests::Hooks::BuildEntityRecordWithClasses).
 *
 * Compiled only with the automation tests; not part of the module's public API. Callers write Tests::Hooks::<Function>.
 */

#include "Misc/CoreMiscDefines.h"

#if WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PackageStructuredMetadataFormat.h"

class UObject;
struct FEntityMetaDataSavedRecord;
namespace verse { class entity; }

namespace UE::EntityMetaData::Tests::Hooks
{

/**
 * The save queries of a simulated save, for a test that builds a record (Write::BuildEntityRecord), captures a level
 * (Write::CaptureComponentLevel) or calls a structured metadata hook outside a save: IsSaved counts every object as saved, of any package,
 * except the objects in InNotSaved and the objects inside them.
 *
 * Why: the record writer and the capture functions take the save writing the record (FPackageStructuredMetadataContext), and only a save
 * knows what it writes, so the test supplies the answer. A test that needs the real answer saves its package.
 *
 * Example: MakeSaveQueries({ Siren }), with Siren a component of the entity a test records: Siren and its subobjects count as not saved
 * (Siren is in InNotSaved); every other object counts as saved.
 */
ENTITY_API FPackageStructuredMetadataSaveQueries MakeSaveQueries(TArray<const UObject*> InNotSaved = TArray<const UObject*>());

/**
 * A simulated save of Object's package: the queries of MakeSaveQueries(NotSaved), a structured metadata builder, and the context over both
 * for Object that the record writer and the capture functions take. Object may be null: the queries answer the same for any package.
 *
 * Example: with Entity an entity a test records, FSimulatedSave Save(Entity); then Write::BuildEntityRecord(Save.GetContext(), *Entity,
 * Record) builds Entity's record as a save of Entity's package that writes every object would.
 */
class FSimulatedSave
{
public:
	ENTITY_API explicit FSimulatedSave(const UObject* InObject = nullptr, TArray<const UObject*> InNotSaved = TArray<const UObject*>());
	UE_NONCOPYABLE(FSimulatedSave);

	FPackageStructuredMetadataContext& GetContext()
	{
		return Context;
	}

	UE::PackageStructuredMetadata::FBuilder& GetBuilder()
	{
		return Builder;
	}

private:
	FPackageStructuredMetadataSaveQueries Queries;
	UE::PackageStructuredMetadata::FBuilder Builder;
	FPackageStructuredMetadataContext Context;
};

/**
 * Write::BuildEntityRecord, then the classes of what the record lists from the live objects InSaveContext saves
 * (Record::CollectLiveExportClasses into OutRecord.Decoded.ExportClasses), as the scan gives them from the export table of the saved package.
 * Returns what BuildEntityRecord returns: whether this level has a metadata base.
 *
 * Why: BuildEntityRecord leaves the classes unset, since the save writes none, and compose refuses a record that lists components without
 * them (ComposeEntityRecordLevel). A test that composes or decodes a record it built, without saving and scanning a package, needs them.
 *
 * Example: with Entity an entity whose package saves its mesh component Body, FSimulatedSave Save(Entity); then
 * BuildEntityRecordWithClasses(Save.GetContext(), *Entity, Record) gives Record.Decoded.ExportClasses "Body" -> Body's class, and
 * Record composes.
 */
ENTITY_API bool BuildEntityRecordWithClasses(const FPackageStructuredMetadataContext& InSaveContext, const verse::entity& InEntity, FEntityMetaDataSavedRecord& OutRecord);

} // namespace UE::EntityMetaData::Tests::Hooks

#endif // WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS
