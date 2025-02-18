// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanTypesEditor.h"

#include "ProjectUtilities/MetaHumanProjectUtilities.h"
//#include "ProjectUtilities/MetaHumanAssetManager.h"

#include "EditorAssetLibrary.h"
#include "FileUtilities/ZipArchiveReader.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/MetaData.h"

namespace UE::MetaHuman
{
FImportPaths::FImportPaths(const FString& InSourceCommonFilePath, const FString& InSourceCharacterFilePath, const FString& InDestinationCommonAssetPath, const FString& InDestinationCharacterAssetPath)
{
	// The locations we are importing files from
	if (InSourceCommonFilePath == TEXT("Common"))
	{
		SourceCommonFilePath = InSourceCommonFilePath;
		SourceCharacterFilePath = InSourceCharacterFilePath;

		// The root folder of the import
		SourceRootFilePath = TEXT("");
	}
	else
	{
		SourceCommonFilePath = FPaths::ConvertRelativePathToFull(InSourceCommonFilePath);
		SourceCharacterFilePath = FPaths::ConvertRelativePathToFull(InSourceCharacterFilePath);

		// The root folder of the import
		SourceRootFilePath = FPaths::GetPath(SourceCharacterFilePath);
	}

	// Destination asset paths in the project for the MetaHuman
	DestinationCommonAssetPath = InDestinationCommonAssetPath;
	DestinationCharacterAssetPath = InDestinationCharacterAssetPath;

	// Corresponding file paths on disk for those assets
	DestinationCommonFilePath = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(DestinationCommonAssetPath));
	DestinationCharacterFilePath = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(DestinationCharacterAssetPath));

	// The folder to search for other MetaHumans
	DestinationCharacterRootFilePath = FPaths::GetPath(DestinationCharacterFilePath);
}

FSourceMetaHuman::FSourceMetaHuman(const FString& InCharacterPath, const FString& InCommonPath, const FString& InName)
	: CharacterPath(FPaths::ConvertRelativePathToFull(InCharacterPath))
	, CommonPath(FPaths::ConvertRelativePathToFull(InCommonPath))
	, Name(InName)
{
	const FString VersionFilePath = CharacterPath / TEXT("VersionInfo.txt");
	Version = FMetaHumanVersion::ReadFromFile(VersionFilePath);
}

FSourceMetaHuman::FSourceMetaHuman(FZipArchiveReader* Reader)
{
	/* To be uncommented when the MetaHumanArchiveManager is added
	TArray<uint8> FileContents;
	Reader->TryReadFile(TEXT("Manifest.json"), FileContents);
	FString ReadData(FileContents.Num(), reinterpret_cast<ANSICHAR*>(FileContents.GetData()));

	FMetaHumanAssetDescription SourceDescription;
	FJsonObjectConverter::JsonObjectStringToUStruct(ReadData, &SourceDescription);

	// Read manifest
	Name = SourceDescription.GetName().ToString();
	CharacterPath = Name;
	CommonPath = "Common";

	const FString VersionFilePath = CharacterPath / TEXT("VersionInfo.txt");
	Version = FMetaHumanVersion::ReadFromFile(VersionFilePath, Reader);
	*/
}

FMetaHumanVersion FMetaHumanVersion::ReadFromFile(const FString& VersionFilePath)
{
	// This is the old behaviour. We can probably do better than this.
	if (!IFileManager::Get().FileExists(*VersionFilePath))
	{
		return FMetaHumanVersion(TEXT("0.5.1"));
	}
	const FString VersionTag = TEXT("MetaHumanVersion");
	FString VersionInfoString;
	if (FFileHelper::LoadFileToString(VersionInfoString, *VersionFilePath))
	{
		TSharedPtr<FJsonObject> VersionInfoObject;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(VersionInfoString), VersionInfoObject))
		{
			return FMetaHumanVersion(VersionInfoObject->GetStringField(VersionTag));
		}
	}
	// Invalid file
	return {};
}

FMetaHumanVersion FMetaHumanVersion::ReadFromArchive(const FString& VersionFilePath, FZipArchiveReader* Archive)
{
	TArray<uint8> FileContents;
	// This is the old behaviour. We can probably do better than this.
	if (!Archive->TryReadFile(VersionFilePath, FileContents))
	{
		return FMetaHumanVersion(TEXT("0.5.1"));
	}
	FString VersionInfoString(FileContents.Num(), reinterpret_cast<ANSICHAR*>(FileContents.GetData()));
	TSharedPtr<FJsonObject> VersionInfoObject;
	if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(VersionInfoString), VersionInfoObject))
	{
		return FMetaHumanVersion(VersionInfoObject->GetStringField(TEXT("MetaHumanVersion")));
	}
	// Invalid file
	return {};
}

FInstalledMetaHuman::FInstalledMetaHuman(const FString& InName, const FString& InCharacterFilePath, const FString& InCommonFilePath)
	: Name(InName)
	, CharacterFilePath(InCharacterFilePath)
	, CommonFilePath(InCommonFilePath)
	, CharacterAssetPath(FPackageName::FilenameToLongPackageName(InCharacterFilePath))
	, CommonAssetPath(FPackageName::FilenameToLongPackageName(InCommonFilePath))
{
}

FString FInstalledMetaHuman::GetRootAsset() const
{
	return CharacterAssetPath / FString::Format(TEXT("BP_{0}.BP_{0}"), {Name});
}

FName FInstalledMetaHuman::GetRootPackage() const
{
	return FName(CharacterAssetPath / FString::Format(TEXT("BP_{0}"), {Name}));
}

EMetaHumanQualityLevel FInstalledMetaHuman::GetQualityLevel() const
{
	static const FName MetaHumanAssetQualityLevelKey = TEXT("MHExportQuality");
	if (const UObject* Asset = LoadObject<UObject>(nullptr, *GetRootAsset()))
	{
		if (const TMap<FName, FString>* Metadata = UMetaData::GetMapForObject(Asset))
		{
			if (const FString* AssetQualityMetaData = Metadata->Find(MetaHumanAssetQualityLevelKey))
			{
				if (*AssetQualityMetaData == TEXT("Cinematic"))
				{
					return EMetaHumanQualityLevel::Cinematic;
				}
				if (*AssetQualityMetaData == TEXT("High"))
				{
					return EMetaHumanQualityLevel::High;
				}
				if (*AssetQualityMetaData == TEXT("Medium"))
				{
					return EMetaHumanQualityLevel::Medium;
				}
			}
		}
	}
	return EMetaHumanQualityLevel::Low;
}

TArray<FInstalledMetaHuman> FInstalledMetaHuman::GetInstalledMetaHumans(const FString& CharactersFolder, const FString& CommonAssetsFolder)
{
	TArray<FInstalledMetaHuman> FoundMetaHumans;
	const FString ProjectMetaHumanPath = CharactersFolder / TEXT("*");
	TArray<FString> DirectoryList;
	IFileManager::Get().FindFiles(DirectoryList, *ProjectMetaHumanPath, false, true);

	for (const FString& Directory : DirectoryList)
	{
		const FString CharacterName = FPaths::GetCleanFilename(Directory);
		FInstalledMetaHuman FoundMetaHuman(CharacterName, CharactersFolder / CharacterName, CommonAssetsFolder);
		if (UEditorAssetLibrary::DoesAssetExist(FPackageName::ObjectPathToPackageName(FoundMetaHuman.GetRootAsset())))
		{
			FoundMetaHumans.Emplace(std::move(FoundMetaHuman));
		}
	}
	return FoundMetaHumans;
}
}
