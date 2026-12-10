// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Import/MetaHumanImportLayout.h"

#include "Import/MetaHumanImport.h"
#include "MetaHumanSDKSettings.h"
#include "MetaHumanTypes.h"
#include "MetaHumanTypesEditor.h"
#include "ProjectUtilities/MetaHumanAssetManager.h"

#include "Misc/PackageName.h"
#include "Misc/Paths.h"

namespace UE::MetaHuman::ImportLayout
{
FString GetCharactersRootPath(const FString& DestinationPath, EMetaHumanQualityLevel QualityLevel)
{
	// A caller that targets a specific location, such as a UEFN project, is not redirected by the project settings.
	if (DestinationPath != FMetaHumanImportDescription::DefaultDestinationPath)
	{
		return DestinationPath;
	}
	const UMetaHumanSDKSettings* ProjectSettings = GetDefault<UMetaHumanSDKSettings>();
	const FString& Override = QualityLevel == EMetaHumanQualityLevel::Cinematic
		? ProjectSettings->CinematicImportPath.Path
		: ProjectSettings->OptimizedImportPath.Path;
	return Override.IsEmpty() ? DestinationPath : Override;
}

EMetaHumanQualityLevel GetArchiveQualityLevel(const FMetaHumanAggregateDetails& Details)
{
	return Details.PlatformsIncluded.IsEmpty() ? EMetaHumanQualityLevel::Cinematic : Details.PlatformsIncluded[0];
}

FString GetArchiveSourceRootPath(EMetaHumanAssetType AssetType, FName RootPackage)
{
	const FString RootPackagePath = FPaths::GetPath(RootPackage.ToString());
	// An assembly's root blueprint is in the character's folder, beside the Common folder that shares its root.
	return AssetType == EMetaHumanAssetType::CharacterAssembly ? FPaths::GetPath(RootPackagePath) : RootPackagePath;
}

FString ResolveSourcePackage(
	const TMap<FString, FString>& PackageRedirects,
	const FString& RelativeFilePath,
	const FString& DefaultSourcePackage)
{
	// Redirect keys are the relative file path with only its extension removed, as UMetaHumanAssetManager::CreateArchive
	// writes them.
	const FString* OriginalPackage = PackageRedirects.Find(FPaths::GetBaseFilename(RelativeFilePath, false));
	return OriginalPackage ? *OriginalPackage : DefaultSourcePackage;
}

FAssetOperationPath MakeOperationPath(
	const FImportPaths& ImportPaths,
	const TMap<FString, FString>& PackageRedirects,
	const FString& RelativeFilePath)
{
	return {
		RelativeFilePath,
		ImportPaths.GetDestinationFile(RelativeFilePath),
		ResolveSourcePackage(PackageRedirects, RelativeFilePath, ImportPaths.GetSourcePackage(RelativeFilePath)),
		ImportPaths.GetDestinationPackage(RelativeFilePath)
	};
}

FAssetOperationPath MakeAssetGroupOperationPath(
	const FString& SourceRootAssetPath,
	const FString& TargetRootAssetPath,
	const TMap<FString, FString>& PackageRedirects,
	const FString& RelativeFilePath)
{
	const FString PackageRelativePath = FPaths::GetBaseFilename(RelativeFilePath, false);
	return {
		RelativeFilePath,
		FPackageName::LongPackageNameToFilename(TargetRootAssetPath) / RelativeFilePath,
		ResolveSourcePackage(PackageRedirects, RelativeFilePath, SourceRootAssetPath / PackageRelativePath),
		TargetRootAssetPath / PackageRelativePath
	};
}
}
