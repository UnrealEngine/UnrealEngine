// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Import/MetaHumanImportUI.h"
#include "UObject/NameTypes.h"

enum class EMetaHumanAssetType : uint8;
enum class EMetaHumanQualityLevel : uint8;
struct FMetaHumanAggregateDetails;

namespace UE::MetaHuman
{
struct FImportPaths;

/**
 * Where the files of an import come from and go to. The importer and the archive preflight both use these, so the
 * preflight validates exactly the paths the import writes.
 */
namespace ImportLayout
{
	/**
	 * The folder a MetaHuman's character folder is imported into. This is DestinationPath, unless DestinationPath is the
	 * default and the project settings set an import path for QualityLevel.
	 */
	FString GetCharactersRootPath(const FString& DestinationPath, EMetaHumanQualityLevel QualityLevel);

	/** The quality level of an archived MetaHuman, which selects its project-settings import path. */
	EMetaHumanQualityLevel GetArchiveQualityLevel(const FMetaHumanAggregateDetails& Details);

	/** The asset path an archive item was exported from, which the paths in its file listing are relative to. */
	FString GetArchiveSourceRootPath(EMetaHumanAssetType AssetType, FName RootPackage);

	/**
	 * The package a file was exported from: the original path the exporter recorded if the file is a remapped external
	 * dependency, otherwise DefaultSourcePackage.
	 */
	FString ResolveSourcePackage(
		const TMap<FString, FString>& PackageRedirects,
		const FString& RelativeFilePath,
		const FString& DefaultSourcePackage);

	/** The source and destination of one file of a MetaHuman, as laid out by ImportPaths. */
	FAssetOperationPath MakeOperationPath(
		const FImportPaths& ImportPaths,
		const TMap<FString, FString>& PackageRedirects,
		const FString& RelativeFilePath);

	/**
	 * The source and destination of one file of an asset group, which is imported to TargetRootAssetPath as a whole.
	 * TargetRootAssetPath must be under a mounted content root.
	 */
	FAssetOperationPath MakeAssetGroupOperationPath(
		const FString& SourceRootAssetPath,
		const FString& TargetRootAssetPath,
		const TMap<FString, FString>& PackageRedirects,
		const FString& RelativeFilePath);
}
}
