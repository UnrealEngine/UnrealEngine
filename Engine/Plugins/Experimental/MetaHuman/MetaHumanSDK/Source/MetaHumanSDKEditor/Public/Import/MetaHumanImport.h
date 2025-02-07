// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

class UMetaHumanAssetReport;

namespace UE::MetaHuman
{
/**
 * Interface for classes handling automation of the metahuman import process for e.g. scripting and tests
 */
class IMetaHumanImportAutomationHandler
{
public:
	virtual ~IMetaHumanImportAutomationHandler() = default;

	/**
	 *
	 * @param IncompatibleMetaHumans Array of names of MetaHumans in project that are not compatible with the requested import
	 * @param UpdatedFiles Array of filenames of the assets that would be updated by the requested import
	 * @return Whether to continue with the import process
	 */
	virtual bool ShouldContinueWithBreakingMetaHumans(const TArray<FString>& IncompatibleMetaHumans, const TArray<FString>& UpdatedFiles) = 0;
};

/**
 * Interface for classes handling the processing of bulk import operations. The only supported implementation is for
 * Quixel Bridge to handle the "re-import all MetaHumans" operation.
 */
class IMetaHumanBulkImportHandler
{
public:
	virtual ~IMetaHumanBulkImportHandler() = default;

	/**
	 * This is an asynchronous operation. This function must return immediately and the import operation that called it
	 * will then immediately terminate.
	 * @param MetaHumanIds A list of the Quixel IDs of the MetaHumans to be imported
	 */
	virtual void DoBulkImport(const TArray<FString>& MetaHumanIds) = 0;
};

/**
 * Struct describing a MetaHuman item in QuixelBridge
 */
struct FQuixelAccountMetaHumanEntry
{
	FString Name; // MetaHuman name
	FString Id; // Quixel ID
	bool bIsLegacy; // Does this MetaHuman require an Upgrade before it can be used
	FString Version; // The version of MHC used to create this character
};

/**
 * Struct giving parameters for an import operation
 */
struct FMetaHumanImportDescription
{
	inline static const FString DefaultDestinationPath = TEXT("/Game/MetaHumans");

	FString CharacterPath; // The file path to the source unique assets for this import operation
	FString CommonPath; // The file path to the source common assets for this import operation
	FString CharacterName; // The name of the MetaHuman to import (expected to match the final part of CharacterPath)
	FString QuixelId; // The ID of the character being imported
	bool bIsBatchImport; // If this is part of a batch import
	FString SourcePath = DefaultDestinationPath; // The asset path that the exporter has written the assets out to
	FString DestinationPath = DefaultDestinationPath; // The asset path to install the MetaHuman to in the project
	TArray<FQuixelAccountMetaHumanEntry> AccountMetaHumans; // All the MetaHumans that are included in the user's account. Used to show which MetaHumans can be upgraded
	bool bForceUpdate = false; // Ignore asset version metadata and update all assets
	bool bWarnOnQualityChange = false; // Warn if the user is importing a MetaHuman at a different quality level to the existing MetaHuman in the scene.
};

/**
 * Utility class handling the import or MetaHumans into a project.
 */
class METAHUMANSDKEDITOR_API FMetaHumanImport
{
public:
	/**
	 * This method imports a MetaHuman into a project, handling asset unloading and re-loading and warning the
	 * user of any asset-version mismatches for assets shared by multiple MetaHumans in the project.
	 *
	 * @param ImportDescription the parameters for the import
	 */
	UMetaHumanAssetReport* ImportMetaHuman(const FMetaHumanImportDescription& ImportDescription);

	/**
	 *
	 * @param Handler the automation handler to be used for subsequent calls to ImportMetaHuman
	 */
	void SetAutomationHandler(IMetaHumanImportAutomationHandler* Handler);

	/**
	 *
	 * @param Handler bulk import handler to be used if a version conflict requiring the bulk import of multiple
	 * MetaHumans is required.
	 */
	void SetBulkImportHandler(IMetaHumanBulkImportHandler* Handler);

	/**
	 *
	 * @return Get the singleton instance of this class
	 */
	static TSharedPtr<FMetaHumanImport> Get();

private:
	FMetaHumanImport() = default;
	IMetaHumanImportAutomationHandler* AutomationHandler{nullptr};
	IMetaHumanBulkImportHandler* BulkImportHandler{nullptr};
	static TSharedPtr<FMetaHumanImport> MetaHumanImportInst;
};
}
