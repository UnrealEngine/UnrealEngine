// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FJsonObject;
class FZipArchiveReader;
class UMetaHumanAssetReport;

namespace UE::MetaHuman
{
/** The fields of an item's Manifest.json that the import uses, parsed without deserializing object properties. */
struct FImportManifest
{
	FName Name;
	EMetaHumanAssetType AssetType = EMetaHumanAssetType::None;
	TArray<FName> DependentPackages;
	TMap<FString, FString> PackageRedirects;
	FMetaHumanAggregateDetails Details;
};

/** One importable item of a validated archive. FileRoot is empty for single-item archives. */
struct FValidatedImportItem
{
	FString FileRoot;
	FImportManifest Manifest;
};

/** The rules an archive's contents must satisfy before any of it is imported. */
namespace ImportPolicy
{
	/** Opens an archive with entry and size limits that every MetaHuman archive must stay within. */
	TSharedPtr<FZipArchiveReader> OpenArchive(const FString& Filename);

	/** Reads a JSON file from an archive, rejecting oversized files and files with duplicate or malformed keys. */
	TSharedPtr<FJsonObject> ReadJson(FZipArchiveReader& Archive, const FString& File);

	/** Parses and validates the manifest's name and details. False if either is missing or invalid. */
	bool ParseManifestIdentity(const FJsonObject& Json, FImportManifest& OutManifest);

	/** Parses and validates every manifest field the import uses. False if any of them is missing or invalid. */
	bool ParseManifest(const FJsonObject& Json, FImportManifest& OutManifest);

	bool IsSafeComponent(const FString& Component);
	bool IsSafeRelativePath(const FString& Path);

	/** True if an archive may contain Path for an item called Name. Only packages and known assembly files are allowed. */
	bool IsPermittedFile(const FString& Path, const FString& Name, bool bAssembly);

	bool IsEditorExecutable(const FString& ClassPath);
	bool IsValidMetaHumanVersion(const FString& Value);

	/**
	 * True for a bRunEditorUtilityOnStartup tag value that would run the asset at editor startup, or whose value can't
	 * be classified. A missing tag (null) is not blocked, because assets that can't run at startup don't carry it.
	 */
	bool IsBlockedStartupValue(const FString* Value);

	/** Warnings for references in a package's name table to functions that can run code or change the project. */
	TArray<FText> FindCapabilityWarnings(const FString& Package, const TArray<FName>& Names);
}

/**
 * The result of validating a whole archive before anything in it is copied into the project or loaded.
 *
 * Every file must be listed by an item and permitted by ImportPolicy, every destination must stay inside its content
 * root, and every package is inspected from its header for content that can run editor code. Once a plan exists, the
 * same archive can be passed to FMetaHumanImport, which only reads the files the validated listings name.
 */
class FValidatedImportPlan
{
public:
	/**
	 * Validates an archive for import to TargetRoot.
	 *
	 * Content that can run code is reported as a warning. Unless bAcceptWarnings is set, the user is asked to accept
	 * the warnings, and the import is refused when they can't be asked.
	 *
	 * @return The plan, or null if the archive must not be imported. Report gets the reasons either way.
	 */
	[[nodiscard]] static TSharedPtr<const FValidatedImportPlan> Create(
		const TSharedPtr<FZipArchiveReader>& Archive,
		const FString& TargetRoot,
		bool bAcceptWarnings,
		UMetaHumanAssetReport* Report);

	TConstArrayView<FValidatedImportItem> GetItems() const;

private:
	FValidatedImportPlan() = default;
	bool Build(FZipArchiveReader& Archive, const FString& TargetRoot, UMetaHumanAssetReport* Report);
	/** Fails only for destinations that can't be written as planned; risky replacements become warnings. */
	bool CheckDestination(const FString& PackageName, UMetaHumanAssetReport* Report);
	void AddWarning(const FText& Warning);

	TArray<FValidatedImportItem> Items;
	TArray<FText> Warnings;
};
}
