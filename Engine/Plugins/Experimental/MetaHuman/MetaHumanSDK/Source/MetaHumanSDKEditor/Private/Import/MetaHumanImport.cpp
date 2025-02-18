// Copyright Epic Games, Inc. All Rights Reserved.

#include "Import/MetaHumanImport.h"

#include "Import/MetaHumanImportUI.h"
#include "MetaHumanAssetReport.h"
#include "MetaHumanSDKEditor.h"
#include "MetaHumanSDKSettings.h"
#include "MetaHumanTypesEditor.h"
//#include "ProjectUtilities/MetaHumanArchiveManager.h"
#include "ProjectUtilities/MetaHumanProjectUtilities.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "Editor/EditorEngine.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "FileUtilities/ZipArchiveReader.h"
#include "FileUtilities/ZipArchiveWriter.h"
#include "HAL/FileManager.h"
#include "IContentBrowserSingleton.h"
#include "Internationalization/Text.h"
#include "JsonObjectConverter.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Logging/StructuredLog.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopedSlowTask.h"
#include "PackageTools.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Linker.h"
#include "UObject/MetaData.h"
#include "UObject/Object.h"
#include "UObject/SavePackage.h"

#define LOCTEXT_NAMESPACE "MetaHumanImport"

extern UNREALED_API UEditorEngine* GEditor;

namespace UE::MetaHuman
{
/*
 * Helper class to handle the import process. This is just a container to maintain a bundle of state for the duration of
 * a single import operation.
 */
class FMetaHumanImportContext
{
	void AddMessageWithMessageBox(const ELogVerbosity::Type& VerbosityLevel, const FText& Message) const
	{
		check(VerbosityLevel == ELogVerbosity::Error || VerbosityLevel == ELogVerbosity::Warning);
		const EAppMsgCategory Category = VerbosityLevel == ELogVerbosity::Error ? EAppMsgCategory::Error : EAppMsgCategory::Warning;
		FMessageDialog::Open(Category, EAppMsgType::Ok, Message);
		AddMessage(VerbosityLevel, Message);
	}

	void AddMessage(const ELogVerbosity::Type& VerbosityLevel, const FText& Message) const
	{
		// Mainly required because UE_LOGFMT is a macro...
		switch (VerbosityLevel)
		{
		case ELogVerbosity::Type::Error:
			if (ImportDescription.Report)
			{
				ImportDescription.Report->AddError({Message});
			}
			else
			{
				UE_LOGFMT(LogMetaHumanSDK, Error, "{Message}", Message.ToString());
			}
			break;
		case ELogVerbosity::Type::Warning:
			if (ImportDescription.Report)
			{
				ImportDescription.Report->AddWarning({Message});
			}
			else
			{
				UE_LOGFMT(LogMetaHumanSDK, Warning, "{Message}", Message.ToString());
			}
			break;
		case ELogVerbosity::Type::Display:
			if (ImportDescription.Report)
			{
				ImportDescription.Report->AddInfo({Message});
			}
			else
			{
				UE_LOGFMT(LogMetaHumanSDK, Display, "{Message}", Message.ToString());
			}
			break;
		default:
			if (ImportDescription.Report)
			{
				ImportDescription.Report->AddVerbose({Message});
			}
			else
			{
				UE_LOGFMT(LogMetaHumanSDK, Verbose, "{Message}", Message.ToString());
			}
			break;
		}
	}

	void CopySingleFile(const FString& SourceFilePath, const FString& DestinationFilePath) const
	{
		if (OnShouldImportAssetOrFileDelegate.IsBound() && !OnShouldImportAssetOrFileDelegate.Execute(SourceMetaHuman, SourceFilePath, true))
		{
			return;
		}
		TArray<uint8> FileContents;
		bool bFound = false;
		if (ImportDescription.Archive)
		{
			bFound = ImportDescription.Archive->TryReadFile(*SourceFilePath, FileContents);
		}
		else
		{
			bFound = IFileManager::Get().FileExists(*SourceFilePath);
		}
		if (!bFound)
		{
			AddMessage(ELogVerbosity::Warning, FText::Format(LOCTEXT("FileCopyNotFoundWarning", "Failed to find expected file {MissingFile}."), FText::FromString(SourceFilePath)));
			return;
		}

		bool bSuccess = false;
		if (ImportDescription.Archive)
		{
			bSuccess = FFileHelper::SaveArrayToFile(FileContents, *DestinationFilePath);
		}
		else
		{
			bSuccess = IFileManager::Get().Copy(*DestinationFilePath, *SourceFilePath, true, true) != 0;
		}
		if (!bSuccess)
		{
			AddMessage(ELogVerbosity::Error, FText::Format(LOCTEXT("FileCopyFailureError", "Failed to copy file {MissingFile} to {Destination}."), FText::FromString(SourceFilePath), FText::FromString(DestinationFilePath)));
		}
	}

	// Calculate which assets to add to the project, which to replace, which to update and which to skip
	FAssetOperationPaths DetermineAssetOperations(const TMap<FString, FMetaHumanAssetVersion>& SourceVersionInfo, const FImportPaths& ImportPaths) const
	{
		FScopedSlowTask AssetScanProgress(SourceVersionInfo.Num(), FText::FromString(TEXT("Scanning existing assets")), true);
		AssetScanProgress.MakeDialog();
		static const FName MetaHumanAssetVersionKey = TEXT("MHAssetVersion");
		FAssetOperationPaths AssetOperations;

		for (const TTuple<FString, FMetaHumanAssetVersion>& SourceAssetInfo : SourceVersionInfo)
		{
			AssetScanProgress.EnterProgressFrame();
			// If there is no existing asset, we add it
			if (!IFileManager::Get().FileExists(*ImportPaths.GetDestinationFile(SourceAssetInfo.Key)))
			{
				AssetOperations.Add.Add(SourceAssetInfo.Key);
				continue;
			}

			// If we are doing a force update or the asset is unique to the MetaHuman we always replace it
			if (ImportDescription.bForceUpdate || !SourceAssetInfo.Key.StartsWith(FImportPaths::CommonFolderName + TEXT("/")))
			{
				AssetOperations.Replace.Add(SourceAssetInfo.Key);
				continue;
			}

			// If the asset is part of the common assets, we only update it if the source asset has a greater version number
			// If the file has no metadata then we assume it is old and will update it.
			FString TargetVersion = TEXT("0.0");
			if (const UObject* Asset = LoadObject<UObject>(nullptr, *ImportPaths.GetDestinationAsset(SourceAssetInfo.Key)))
			{
				if (const TMap<FName, FString>* Metadata = FMetaData::GetMapForObject(Asset))
				{
					if (const FString* VersionMetaData = Metadata->Find(MetaHumanAssetVersionKey))
					{
						TargetVersion = *VersionMetaData;
					}
				}
			}

			const FMetaHumanAssetVersion OldVersion = FMetaHumanAssetVersion::FromString(TargetVersion);
			const FMetaHumanAssetVersion NewVersion = SourceAssetInfo.Value;
			if (NewVersion > OldVersion)
			{
				AssetOperations.Update.Add(SourceAssetInfo.Key);
				AssetOperations.UpdateReasons.Add({OldVersion, NewVersion});
			}
			else
			{
				AssetOperations.Skip.Add(SourceAssetInfo.Key);
			}
		}

		return AssetOperations;
	}


	// Check if the project contains any incompatible MetaHuman characters
	TSet<FString> CheckVersionCompatibility(const TArray<FInstalledMetaHuman>& InstalledMetaHumans)
	{
		TSet<FString> IncompatibleCharacters;
		const FMetaHumanVersion& SourceVersion = SourceMetaHuman.GetVersion();
		for (const FInstalledMetaHuman& InstalledMetaHuman : InstalledMetaHumans)
		{
			if (!SourceVersion.IsCompatible(InstalledMetaHuman.GetVersion()))
			{
				IncompatibleCharacters.Emplace(InstalledMetaHuman.GetName());
			}
		}
		return IncompatibleCharacters;
	}

	TMap<FString, FMetaHumanAssetVersion> ParseVersionInfo(const FString& VersionInfoString)
	{
		TMap<FString, FMetaHumanAssetVersion> VersionInfo;
		TSharedPtr<FJsonObject> AssetsVersionInfoObject;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(VersionInfoString), AssetsVersionInfoObject);
		TArray<TSharedPtr<FJsonValue>> AssetsVersionInfoArray = AssetsVersionInfoObject->GetArrayField(TEXT("assets"));

		for (const TSharedPtr<FJsonValue>& AssetVersionInfoObject : AssetsVersionInfoArray)
		{
			FString AssetPath = AssetVersionInfoObject->AsObject()->GetStringField(TEXT("path"));
			// Remove leading "MetaHumans/" as this can be configured to an arbitrary value by the users
			if (const FString DefaultRoot = FImportPaths::MetaHumansFolderName + TEXT("/"); AssetPath.StartsWith(DefaultRoot))
			{
				AssetPath = AssetPath.RightChop(DefaultRoot.Len());
			}
			FMetaHumanAssetVersion AssetVersion = FMetaHumanAssetVersion::FromString(AssetVersionInfoObject->AsObject()->GetStringField(TEXT("version")));
			VersionInfo.Add(AssetPath, AssetVersion);
		}

		return VersionInfo;
	}

	void CopyFiles(const FAssetOperationPaths& AssetOperations, const FImportPaths& ImportPaths) const
	{
		TArray<UPackage*> PackagesToReload;
		TArray<UPackage*> BPsToReload;

		{
			int32 CommonFilesCount = AssetOperations.Add.Num() + AssetOperations.Replace.Num() + AssetOperations.Update.Num();
			FScopedSlowTask AssetLoadProgress(CommonFilesCount, FText::FromString(TEXT("Updating assets.")), true);
			AssetLoadProgress.MakeDialog();

			IAssetRegistry& AssetRegistry = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

			for (const FString& AssetToAdd : AssetOperations.Add)
			{
				AssetLoadProgress.EnterProgressFrame();
				CopySingleFile(ImportPaths.GetSourceFile(AssetToAdd), ImportPaths.GetDestinationFile(AssetToAdd));
			}

			TArray<FString> UpdateOperations = AssetOperations.Replace;
			UpdateOperations.Append(AssetOperations.Update);
			for (const FString& AssetToUpdate : UpdateOperations)
			{
				AssetLoadProgress.EnterProgressFrame();
				if (AssetToUpdate.EndsWith(LexToString(EPackageExtension::Asset)))
				{
					const FSoftObjectPath AssetToReplace(ImportPaths.GetDestinationAsset(AssetToUpdate));
					FAssetData GameAssetData = AssetRegistry.GetAssetByObjectPath(AssetToReplace);
					// If the asset is not loaded we can just overwrite the file and do not need to worry about unloading
					// and reloading the package.
					if (GameAssetData.IsAssetLoaded())
					{
						UObject* ItemObject = GameAssetData.GetAsset();

						if (!ItemObject->GetPackage()->IsFullyLoaded())
						{
							FlushAsyncLoading();
							ItemObject->GetPackage()->FullyLoad();
						}

						// We are about to replace this object, so ignore any pending changes
						ItemObject->GetPackage()->ClearDirtyFlag();

						if (Cast<UBlueprint>(ItemObject) != nullptr)
						{
							BPsToReload.Add(ItemObject->GetPackage());
						}

						ResetLoaders(ItemObject->GetPackage());

						PackagesToReload.Add(ItemObject->GetPackage());
					}
				}
				CopySingleFile(ImportPaths.GetSourceFile(AssetToUpdate), ImportPaths.GetDestinationFile(AssetToUpdate));
			}
		}

		FScopedSlowTask PackageReloadProgress(PackagesToReload.Num() + BPsToReload.Num(), FText::FromString(TEXT("Reloading packages.")), true);
		PackageReloadProgress.MakeDialog();

		PackageReloadProgress.EnterProgressFrame(PackagesToReload.Num());
		UPackageTools::ReloadPackages(PackagesToReload);

		for (const UPackage* Package : BPsToReload)
		{
			PackageReloadProgress.EnterProgressFrame();
			UObject* Obj = Package->FindAssetInPackage();
			if (UBlueprint* BPObject = Cast<UBlueprint>(Obj))
			{
				FKismetEditorUtilities::CompileBlueprint(BPObject, EBlueprintCompileOptions::SkipGarbageCollection);
				BPObject->PreEditChange(nullptr);
				BPObject->PostEditChange();
			}
		}
	}

	bool MHInLevel(const FString& CharacterBPPath)
	{
		const FString CharacterPathInLevel = CharacterBPPath + TEXT("_C");
		TArray<AActor*> FoundActors;
		UGameplayStatics::GetAllActorsOfClass(GEngine->GetWorldContexts()[0].World(), AActor::StaticClass(), FoundActors);

		for (const AActor* FoundActor : FoundActors)
		{
			FString ActorPath = FoundActor->GetClass()->GetPathName();
			if (ActorPath.Equals(CharacterPathInLevel))
			{
				return true;
			}
		}

		return false;
	}

public:
	FMetaHumanImportContext(const FMetaHumanImportDescription& ImportDescription, const FSourceMetaHuman& SourceMetaHuman) :
		ImportDescription(ImportDescription),
		SourceMetaHuman(SourceMetaHuman)
	{
	}

	bool Import();

	IMetaHumanImportAutomationHandler* AutomationHandler{nullptr};
	IMetaHumanBulkImportHandler* BulkImportHandler{nullptr};
	FMetaHumanImport::FOnImportStarted OnImportStartedDelegate;
	FMetaHumanImport::FOnShouldImportAssetOrFile OnShouldImportAssetOrFileDelegate;
	FMetaHumanImport::FOnImportEnded OnImportEndedDelegate;

private:
	const FMetaHumanImportDescription& ImportDescription;
	const FSourceMetaHuman& SourceMetaHuman;
};

// FMetaHumanImport Definition *****************************************
TSharedPtr<FMetaHumanImport> FMetaHumanImport::MetaHumanImportInst;

TSharedPtr<FMetaHumanImport> FMetaHumanImport::Get()
{
	if (!MetaHumanImportInst.IsValid())
	{
		MetaHumanImportInst = MakeShareable(new FMetaHumanImport);
	}
	return MetaHumanImportInst;
}

void FMetaHumanImport::SetAutomationHandler(IMetaHumanImportAutomationHandler* Handler)
{
	AutomationHandler = Handler;
}

void FMetaHumanImport::SetBulkImportHandler(IMetaHumanBulkImportHandler* Handler)
{
	BulkImportHandler = Handler;
}

// TODO: The layout of this file is slightly odd (like this method not being in the class definition) to simplify
// the review of changes to the existing code. A follow up CL should re-arrange things into a more sensible
// configuration.
bool FMetaHumanImportContext::Import()
{
	FFormatNamedArguments Args;
	Args.Add(TEXT("MetaHumanName"), FText::FromString(ImportDescription.CharacterName));

	// Determine the source and destination paths. There are two ways they can be updated from the standard /Game/MetaHumans
	// location. In UEFN we can request that instead of installing to /Game we install to the content folder of the
	// project. Also, we can use project settings to override the destination paths for both cinematic and optimized
	// MetaHumans
	FString DestinationCommonAssetPath = ImportDescription.DestinationPath / FImportPaths::CommonFolderName; // At the moment this can not be changed
	FString CharactersRootImportPath = ImportDescription.DestinationPath; // This is the location we will look for other characters in the project

	// If the ImportDescription does not target a specific location (i.e. not UEFN) then look for a project-based override
	if (ImportDescription.DestinationPath == FMetaHumanImportDescription::DefaultDestinationPath)
	{
		// Get overrides from settings
		const UMetaHumanSDKSettings* ProjectSettings = GetDefault<UMetaHumanSDKSettings>();
		if (SourceMetaHuman.GetQualityLevel() == EMetaHumanQualityLevel::Cinematic)
		{
			if (!ProjectSettings->CinematicImportPath.Path.IsEmpty())
			{
				// Use the project-configured destination path for cinematic MHs
				CharactersRootImportPath = ProjectSettings->CinematicImportPath.Path;
			}
		}
		else if (!ProjectSettings->OptimizedImportPath.Path.IsEmpty())
		{
			// Use the project-configured destination path for optimized MHs
			CharactersRootImportPath = ProjectSettings->OptimizedImportPath.Path;
		}
	}

	// If OnImportStartedDelegate is bound and returns false it means the import operation was canceled
	if (OnImportStartedDelegate.IsBound() && !OnImportStartedDelegate.Execute(SourceMetaHuman))
	{
		AddMessage(ELogVerbosity::Error, LOCTEXT("OperationCancelledOverride", "The import operation was cancelled"));
		return false;
	}

	Args.Add(TEXT("DestinationCommonAssetPath"), FText::FromString(DestinationCommonAssetPath));
	Args.Add(TEXT("CharactersRootImportPath"), FText::FromString(CharactersRootImportPath));
	// Check we are trying to import to a valid content root
	if (!(FPackageName::IsValidPath(DestinationCommonAssetPath) && FPackageName::IsValidPath(CharactersRootImportPath)))
	{
		FText ErrorMessage = FText::Format(LOCTEXT("InvalidImportRootError", "Attempting to import to an invalid root location. Please check your Import Paths in the MetaHuman SDK Project Settings.\n Common files import root: \"{DestinationCommonAssetPath}\", character files import root: \"{CharactersRootImportPath}\""), Args);
		AddMessageWithMessageBox(ELogVerbosity::Error, ErrorMessage);
		return false;
	}

	// Calculate whether we need to fixup references in the assets after importing (which we need to do if the asset
	// path has changed for any imported assets).
	const bool bRequiresReferenceFixup = CharactersRootImportPath != ImportDescription.SourcePath;

	// This is the location we are installing the character to
	FString DestinationCharacterAssetPath{CharactersRootImportPath / ImportDescription.CharacterName};
	Args.Add(TEXT("ImportCharacterPath"), FText::FromString(ImportDescription.CharacterPath));
	if (ImportDescription.Archive)
	{
		Args.Add(TEXT("ImportCharacterPath"), LOCTEXT("ArchiveFile", "Archive File"));
	}
	AddMessage(ELogVerbosity::Verbose, FText::Format(LOCTEXT("ImportOperationSummary", "Importing {MetaHumanName} from {ImportCharacterPath} to \"{DestinationCommonAssetPath}\", and \"{CharactersRootImportPath}\""), Args));

	FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));

	// Helpers for managing source data
	const FImportPaths ImportPaths(ImportDescription.CommonPath, ImportDescription.CharacterPath, DestinationCommonAssetPath, DestinationCharacterAssetPath);

	// sanitize our import destination
	const int MaxImportPathLength = FPlatformMisc::GetMaxPathLength() - 100; // longest asset path in a MetaHuman ~100 chars
	Args.Add(TEXT("DestinationCharacterFilePath"), FText::FromString(ImportPaths.DestinationCharacterFilePath));
	Args.Add(TEXT("MaxImportPathLength"), MaxImportPathLength);
	if (ImportPaths.DestinationCharacterFilePath.Len() > MaxImportPathLength)
	{
		FText ErrorMessage = FText::Format(LOCTEXT("ImportPathLengthError", "The requested import path {DestinationCharacterFilePath} is longer than {MaxImportPathLength} characters. Please set the Import Path in the MetaHuman SDK Project Settings to a shorter path, or move your project to a file location with a shorter path."), Args);
		AddMessageWithMessageBox(ELogVerbosity::Error, ErrorMessage);
		return false;
	}

	// Determine what other MetaHumans are installed and if any are incompatible
	const TArray<FInstalledMetaHuman> InstalledMetaHumans = FInstalledMetaHuman::GetInstalledMetaHumans(ImportPaths.DestinationCharacterRootFilePath, ImportPaths.DestinationCommonFilePath);
	const TSet<FString> IncompatibleCharacters = CheckVersionCompatibility(InstalledMetaHumans);

	// Get the names of all installed MetaHumans and see if the MetaHuman we are trying to install is among them
	TSet<FString> InstalledMetaHumanNames;
	Algo::Transform(InstalledMetaHumans, InstalledMetaHumanNames, &FInstalledMetaHuman::GetName);
	bool bIsNewCharacter = !InstalledMetaHumanNames.Contains(ImportDescription.CharacterName);


	// Get Manifest of files and version information included in downloaded MetaHuman
	IFileManager& FileManager = IFileManager::Get();
	TMap<FString, FMetaHumanAssetVersion> VersionInfo;
	if (ImportDescription.Archive)
	{
		TArray<uint8> FileContents;
		if (!ImportDescription.Archive->TryReadFile(TEXT("FileList.json"), FileContents))
		{
			FText ErrorMessage = LOCTEXT("CorruptedArchiveError", "The downloaded archive is corrupted and can not be imported. Please re-download the MetaHuman and try again.");
			AddMessageWithMessageBox(ELogVerbosity::Error, ErrorMessage);
			return false;
		}
		FString ReadData(FileContents.Num(), reinterpret_cast<ANSICHAR*>(FileContents.GetData()));
		/* To be uncommented when the MetaHumanArchiveManager is added
		FMetaHumanArchiveContents FilesList;
		FJsonObjectConverter::JsonObjectStringToUStruct(ReadData, &FilesList);

		for (const auto& File : FilesList.Files)
		{
			// No version information for files yet, hence a silly high value to ensure we override whatever is in the project already.
			VersionInfo.Add(File, {99, 9});
		}
		*/
	}
	else
	{
		const FString SourceAssetVersionFilePath = ImportPaths.SourceRootFilePath / TEXT("MHAssetVersions.txt");
		if (!FileManager.FileExists(*SourceAssetVersionFilePath))
		{
			FText ErrorMessage = LOCTEXT("CorruptedDownloadError", "The downloaded MetaHuman is corrupted and can not be imported. Please re-generate and re-download the MetaHuman and try again.");
			AddMessageWithMessageBox(ELogVerbosity::Error, ErrorMessage);
			return false;
		}
		FString VersionInfoString;
		FFileHelper::LoadFileToString(VersionInfoString, *SourceAssetVersionFilePath);
		VersionInfo = ParseVersionInfo(SourceAssetVersionFilePath);
	}
	const FAssetOperationPaths AssetOperations = DetermineAssetOperations(VersionInfo, ImportPaths);

	Args.Add(TEXT("NumAddOperations"), AssetOperations.Add.Num());
	Args.Add(TEXT("NumUpdateOperations"), AssetOperations.Replace.Num() + AssetOperations.Update.Num());
	Args.Add(TEXT("NumSkipOperations"), AssetOperations.Skip.Num());
	AddMessage(ELogVerbosity::Verbose, FText::Format(LOCTEXT("AssetOperationsSummary", "Importing {MetaHumanName} with {NumAddOperations} new files added, {NumUpdateOperations} existing files updated, and {NumSkipOperations} files skipped based on the version of the assets present in the project."), Args));

	// If we are updating common files, have incompatible characters and are not updating all of them, then ask the user if they want to continue.
	if (IncompatibleCharacters.Num() > 0 && !ImportDescription.bIsBatchImport && !AssetOperations.Update.IsEmpty())
	{
		if (AutomationHandler)
		{
			if (!AutomationHandler->ShouldContinueWithBreakingMetaHumans(IncompatibleCharacters.Array(), AssetOperations.Update))
			{
				return false;
			}
		}
		else
		{
			TSet<FString> AvailableMetaHumans;
			for (const FQuixelAccountMetaHumanEntry& Entry : ImportDescription.AccountMetaHumans)
			{
				if (!Entry.bIsLegacy)
				{
					AvailableMetaHumans.Add(Entry.Name);
				}
			}
			EImportOperationUserResponse Response = DisplayUpgradeWarning(SourceMetaHuman, IncompatibleCharacters, InstalledMetaHumans, AvailableMetaHumans, AssetOperations);
			if (Response == EImportOperationUserResponse::Cancel)
			{
				AddMessage(ELogVerbosity::Error, LOCTEXT("OperationCancelled", "The import operation was cancelled by the user"));
				return false;
			}

			if (Response == EImportOperationUserResponse::BulkImport && BulkImportHandler)
			{
				TArray<FString> ImportIds{ImportDescription.QuixelId};
				for (const FString& Name : IncompatibleCharacters)
				{
					for (const FQuixelAccountMetaHumanEntry& Entry : ImportDescription.AccountMetaHumans)
					{
						// TODO - this just selects the first entry that matches the MetaHuman's name. We need to handle more complex mapping between Ids and entry in the UI
						if (!Entry.bIsLegacy && Entry.Name == Name)
						{
							ImportIds.Add(Entry.Id);
							break;
						}
					}
				}
				BulkImportHandler->DoBulkImport(ImportIds);
				AddMessage(ELogVerbosity::Warning, LOCTEXT("OperationReplacedWithBulkImport", "The import operation was replaced with a bulk import to update all MetaHumans in the scene"));
				return false;
			}
		}
	}

	const FInstalledMetaHuman TargetMetaHuman(ImportDescription.CharacterName, ImportPaths.DestinationCharacterFilePath, ImportPaths.DestinationCommonFilePath);

	// If the user is changing the export quality level of the MetaHuman then warn them that they are doing do
	if (!bIsNewCharacter && ImportDescription.bWarnOnQualityChange)
	{
		const EMetaHumanQualityLevel SourceQualityLevel = SourceMetaHuman.GetQualityLevel();
		const EMetaHumanQualityLevel TargetQualityLevel = TargetMetaHuman.GetQualityLevel();
		if (SourceQualityLevel != TargetQualityLevel)
		{
			const bool bContinue = DisplayQualityLevelChangeWarning(SourceQualityLevel, TargetQualityLevel);
			if (!bContinue)
			{
				AddMessage(ELogVerbosity::Error, LOCTEXT("OperationCancelled", "The import operation was cancelled by the user"));
				return false;
			}
		}
	}

	TSet<FString> TouchedAssets;
	TouchedAssets.Reserve(AssetOperations.Update.Num() + AssetOperations.Replace.Num() + AssetOperations.Add.Num());
	TouchedAssets.Append(AssetOperations.Update);
	TouchedAssets.Append(AssetOperations.Replace);
	TouchedAssets.Append(AssetOperations.Add);

	FText CharacterCopyMsgDialogMessage = FText::FromString((bIsNewCharacter ? TEXT("Importing : ") : TEXT("Re-Importing : ")) + ImportDescription.CharacterName);
	FScopedSlowTask ImportProgress(bRequiresReferenceFixup ? 3.0f : 2.0f, CharacterCopyMsgDialogMessage, true);
	ImportProgress.MakeDialog();

	// If required, set up redirects
	TArray<FCoreRedirect> Redirects;
	if (bRequiresReferenceFixup)
	{
		AddMessage(ELogVerbosity::Verbose, LOCTEXT("ReferenceFixupMessage", "The MetaHuman import project path differs from the imported assets' original location and so references were updated to the new asset paths."));
		const FString AssetExtension = LexToString(EPackageExtension::Asset);
		for (const FString& AssetFilePath : TouchedAssets)
		{
			if (AssetFilePath.EndsWith(AssetExtension))
			{
				const FString PackageName = AssetFilePath.LeftChop(AssetExtension.Len());
				FString SourcePackage = ImportDescription.SourcePath / PackageName;
				FString DestinationPackage = ImportPaths.GetDestinationPackage(PackageName);
				if (SourcePackage != DestinationPackage)
				{
					Redirects.Emplace(ECoreRedirectFlags::Type_Package, SourcePackage, DestinationPackage);
				}
			}
		}
		FCoreRedirects::AddRedirectList(Redirects, TEXT("MetaHumanImportTool"));
	}

	// Update assets
	ImportProgress.EnterProgressFrame();
	CopyFiles(AssetOperations, ImportPaths);

	// Copy in text version files
	const FString VersionFile = TEXT("VersionInfo.txt");
	CopySingleFile(ImportPaths.SourceCharacterFilePath / VersionFile, ImportPaths.DestinationCharacterFilePath / VersionFile);
	CopySingleFile(ImportPaths.SourceCommonFilePath / VersionFile, ImportPaths.DestinationCommonFilePath / VersionFile);

	// Copy in the DNA source file if present
	const FString DnaFile = ImportDescription.CharacterName + TEXT(".dna");
	const FString SourceAssetsFolder = TEXT("SourceAssets");
	CopySingleFile(ImportPaths.SourceCharacterFilePath / SourceAssetsFolder / DnaFile, ImportPaths.DestinationCharacterFilePath / SourceAssetsFolder / DnaFile);

	// Refresh asset registry
	TArray<FString> AssetBasePaths;
	AssetBasePaths.Add(ImportPaths.DestinationCommonAssetPath);
	AssetBasePaths.Add(ImportPaths.DestinationCharacterAssetPath);
	ImportProgress.EnterProgressFrame();
	AssetRegistryModule.Get().ScanPathsSynchronous(AssetBasePaths, true);


	if (bRequiresReferenceFixup)
	{
		// Re-save assets to bake-in new reference paths
		ImportProgress.EnterProgressFrame();
		FScopedSlowTask MetaDataWriteProgress(TouchedAssets.Num(), FText::FromString(TEXT("Finalizing imported assets")));
		MetaDataWriteProgress.MakeDialog();
		for (const FString& AssetToUpdate : TouchedAssets)
		{
			MetaDataWriteProgress.EnterProgressFrame();
			const FString FullFilePath = ImportPaths.GetDestinationFile(AssetToUpdate);
			if (!FileManager.FileExists(*FullFilePath))
			{
				continue;
			}
			const FString AssetPath = ImportPaths.GetDestinationAsset(AssetToUpdate);
			if (UObject* ItemObject = LoadObject<UObject>(nullptr, *AssetPath))
			{
				if (UPackage* Package = ItemObject->GetOutermost())
				{
					Package->FullyLoad();
					FSavePackageArgs SaveArgs;
					SaveArgs.TopLevelFlags = RF_Standalone;
					UPackage::Save(Package, nullptr, *FullFilePath, SaveArgs);
				}
			}
		}

		// Remove Redirects
		FCoreRedirects::RemoveRedirectList(Redirects, TEXT("MetaHumanImportTool"));
	}

	if (SourceMetaHuman.IsUEFN())
	{
		// Remove all graphs from the actor blueprint to ensure the MetaHuman blueprint can be validated
		UEditorAssetSubsystem* EditorAssetSubsystem = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>();

		if (UBlueprint* Blueprint = Cast<UBlueprint>(EditorAssetSubsystem->LoadAsset(TargetMetaHuman.GetRootAsset())))
		{
			TArray<UEdGraph*> Graphs;
			Blueprint->GetAllGraphs(Graphs);

			FBlueprintEditorUtils::RemoveGraphs(Blueprint, Graphs);

			if (!Blueprint->bBeingCompiled)
			{
				FKismetEditorUtilities::CompileBlueprint(Blueprint, EBlueprintCompileOptions::SkipGarbageCollection);
			}

			EditorAssetSubsystem->SaveLoadedAsset(Blueprint);
		}
	}

	if (OnImportEndedDelegate.IsBound() && !OnImportEndedDelegate.Execute(SourceMetaHuman, TargetMetaHuman))
	{
		AddMessage(ELogVerbosity::Error, FText::Format(LOCTEXT("ImportEndedError", "{MetaHumanName} has not been imported successfully."), Args));
		return false;
	}

	AddMessage(ELogVerbosity::Display, FText::Format(LOCTEXT("ImportEndedSuccess", "{MetaHumanName} has been imported successfully."), Args));

	IContentBrowserSingleton::Get().SyncBrowserToFolders(TArray{ImportPaths.DestinationCharacterAssetPath});

	return true;
};

bool FMetaHumanImport::ImportMetaHuman(const FMetaHumanImportDescription& ImportDescription) const
{
	const FSourceMetaHuman SourceMetaHuman = ImportDescription.Archive ? FSourceMetaHuman(ImportDescription.Archive.Get()) : FSourceMetaHuman(ImportDescription.CharacterPath, ImportDescription.CommonPath, ImportDescription.CharacterName);
	FMetaHumanImportContext Context(ImportDescription, SourceMetaHuman);
	Context.AutomationHandler = AutomationHandler;
	Context.BulkImportHandler = BulkImportHandler;
	Context.OnImportEndedDelegate = OnImportEndedDelegate;
	Context.OnImportStartedDelegate = OnImportStartedDelegate;
	Context.OnShouldImportAssetOrFileDelegate = OnShouldImportAssetOrFileDelegate;
	return Context.Import();
}
}

#undef LOCTEXT_NAMESPACE
