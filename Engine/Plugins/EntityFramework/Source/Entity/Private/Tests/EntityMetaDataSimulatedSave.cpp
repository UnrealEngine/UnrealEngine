// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The save queries of a simulated save (Tests::Hooks::MakeSaveQueries, Tests::Hooks::FSimulatedSave), for the tests that build a record
 * outside a save, and the record built with its classes (Tests::Hooks::BuildEntityRecordWithClasses). Compiled only with the automation
 * tests.
 */

#include "MetaData/Tests/EntityMetaDataSimulatedSave.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"

#if WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

#include "Entity.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Write/EntityMetaDataBuildRecord.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"

namespace UE::EntityMetaData
{

FPackageStructuredMetadataSaveQueries Tests::Hooks::MakeSaveQueries(TArray<const UObject*> InNotSaved)
{
	// Shared by every copy of the queries, which keeps it alive
	const TSharedRef<const TArray<const UObject*>> Listed = MakeShared<const TArray<const UObject*>>(MoveTemp(InNotSaved));
	FPackageStructuredMetadataSaveQueries Queries;
	Queries.IsSaved = [Listed](const UObject* Object)
	{
		return Object != nullptr && !Listed->ContainsByPredicate([Object](const UObject* NotSavedObject)
		{
			return NotSavedObject != nullptr && (Object == NotSavedObject || Object->IsIn(NotSavedObject));
		});
	};
	return Queries;
}

Tests::Hooks::FSimulatedSave::FSimulatedSave(const UObject* InObject, TArray<const UObject*> InNotSaved)
	: Queries(MakeSaveQueries(MoveTemp(InNotSaved)))
	, Context(InObject, InObject != nullptr ? InObject->GetPackage() : nullptr, Builder, Queries)
{
}

bool Tests::Hooks::BuildEntityRecordWithClasses(const FPackageStructuredMetadataContext& InSaveContext, const verse::entity& InEntity, FEntityMetaDataSavedRecord& OutRecord)
{
	const bool bHasBase = Write::BuildEntityRecord(InSaveContext, InEntity, OutRecord);
	Record::CollectLiveExportClasses(InSaveContext, InEntity, OutRecord.Decoded.ExportClasses.Emplace());
	return bHasBase;
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS
