// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	Main implementation of FDNAImporter : import DNA data to Skeletal Mesh
=============================================================================*/

#include "DNAImporter.h"
#include "AssetToolsModule.h"
#include "AssetImportTask.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "DNAAssetImportFactory.h"
#include "EditorReimportHandler.h" 
#include "EditorFramework/AssetImportData.h"
#include "DNA.h"
#include "DNAUtils.h"
#include "UObject/UObjectGlobals.h"
#include "DNAAssetUserData.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "HAL/PlatformApplicationMisc.h"
#include "DesktopPlatformModule.h"
#include "EditorDirectories.h"

DEFINE_LOG_CATEGORY_STATIC(LogDNAImporter, Log, All);

#define LOCTEXT_NAMESPACE "DNAImport"


UDNA* UDNAImporter::ImportDNAWithPrompt(TArray<USkeletalMesh*> SkeletalMeshes)
{
	const FString Filename =  PromptForDNAImportFile();

	if(SkeletalMeshes.IsEmpty())
	{
		const FText Message = LOCTEXT("DNA_ImportSkeletalMeshMissing", "Skeletal Mesh was not provided for Import function.");
		UE_LOGFMT(LogDNAImporter, Error, "{}", *Message.ToString());
		return nullptr;
	}
	UDNA* ImportedDNA = ImportDNA(Filename, SkeletalMeshes[0]);

	if(ImportedDNA)
	{
		for (USkeletalMesh* SkelMesh : SkeletalMeshes)
		{
			// If there is a legacy DNA Asset User data, we should remove it
			if (UDNAAsset* LegacyDNA = SkelMesh->GetAssetUserData<UDNAAsset>())
			{
				SkelMesh->RemoveUserDataOfClass(UDNAAsset::StaticClass());
			}

			UDNAAssetUserData* DNAAssetUserData = NewObject<UDNAAssetUserData>(SkelMesh);
			DNAAssetUserData->DNAAsset = ImportedDNA;
			SkelMesh->AddAssetUserData(DNAAssetUserData);
			SkelMesh->MarkPackageDirty();
		}
		return ImportedDNA;
	}
	else
	{
		return nullptr;
	}
}

bool UDNAImporter::ImportDNAAutomated(const FString FileName, USkeletalMesh* SkeletalMesh)
{
	UDNA* ImportedDNA = ImportDNA(FileName, SkeletalMesh);
	if (ImportedDNA)
	{
		SkeletalMesh->RemoveUserDataOfClass(UDNAAsset::StaticClass());
		
		UDNAAssetUserData* DNAUserData = NewObject<UDNAAssetUserData>(SkeletalMesh);
		DNAUserData->DNAAsset = ImportedDNA;
		SkeletalMesh->AddAssetUserData(DNAUserData);
		SkeletalMesh->MarkPackageDirty();
		
		return true;
	}

	return false;
}

UDNA* UDNAImporter::ImportDNA(const FString Filename, USkeletalMesh* SkeletalMesh)
{
	
	UDNAAssetImportFactory* DNAFactory = NewObject<UDNAAssetImportFactory>(UDNAAssetImportFactory::StaticClass());
	// We get the package of the first of selected SkeletalMeshes
	FString ImportPackagePath = FPackageName::GetLongPackagePath(SkeletalMesh->GetOutermost()->GetName());

	FString AssetName = FPaths::GetBaseFilename(Filename);

	// Check for an existing object
	FString PathToCheck = FString::Printf(TEXT("%s/%s.%s"), *ImportPackagePath, *AssetName, *AssetName);
	FAssetData ExistingData = FAssetRegistryModule::GetRegistry().GetAssetByObjectPath(PathToCheck);
	

	// If we have an existing asset with same name (Skeletal Mesh for example) we should add DNA suffix or create unique name
	if (ExistingData.IsValid())
	{ 
		FString BasePackageName = ImportPackagePath/AssetName;
		FString PackageName;
		FAssetToolsModule& AssetToolsModule = FModuleManager::Get().LoadModuleChecked<FAssetToolsModule>("AssetTools");
		AssetToolsModule.Get().CreateUniqueAssetName(BasePackageName, TEXT("_DNA"), PackageName, AssetName);
	}

	TStrongObjectPtr<UAssetImportTask> ImportTask(NewObject<UAssetImportTask>(this));
	ImportTask->Filename = Filename;
	ImportTask->DestinationPath = ImportPackagePath;
	ImportTask->DestinationName = AssetName;
	ImportTask->bAutomated = true;
	ImportTask->bReplaceExisting = true;
	ImportTask->Factory = DNAFactory;

	FAssetToolsModule::GetModule().Get().ImportAssetTasks({ ImportTask.Get()});

	if (ImportTask->ImportedObjectPaths.Num() == 1)
	{
		UDNA* ImportedDNA = Cast<UDNA>(ImportTask->GetObjects()[0]);
		return ImportedDNA;
	}

	return nullptr;
}

bool UDNAImporter::ConvertFromLegacyAssetUserData(USkeletalMesh* SkeletalMesh)
{
	if(UDNAAsset* LegacyDNA = SkeletalMesh->GetAssetUserData<UDNAAsset>())
	{
		UPackage* SkeletalMeshPackage = SkeletalMesh->GetOutermost();
		FString SkeletalMeshPackagePath = SkeletalMeshPackage->GetName();

		const FString DNAName = FString::Printf(TEXT("%s_DNA"), *SkeletalMesh->GetName());
		FString DNAPackagePath = FPackageName::GetLongPackagePath(SkeletalMeshPackagePath);
		DNAPackagePath /= DNAName;

		UPackage* DNAPackage = CreatePackage(*DNAPackagePath);

		UDNA* NewDNAAsset = NewObject<UDNA>(DNAPackage, UDNA::StaticClass());
		NewDNAAsset->SetDNAReader(LegacyDNA->GetDNAReader());
		NewDNAAsset->AssetImportData = DuplicateObject(LegacyDNA->AssetImportData.Get(), NewDNAAsset);

		NewDNAAsset->Rename(*DNAName, DNAPackage);
		NewDNAAsset->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
		FAssetRegistryModule::AssetCreated(NewDNAAsset);
		NewDNAAsset->MarkPackageDirty();
		

		SkeletalMesh->RemoveUserDataOfClass(UDNAAsset::StaticClass());
		UDNAAssetUserData* DNAAssetUserData = NewObject<UDNAAssetUserData>(SkeletalMesh);
		DNAAssetUserData->DNAAsset = NewDNAAsset;
		SkeletalMesh->AddAssetUserData(DNAAssetUserData);
		SkeletalMesh->MarkPackageDirty();

		return true;
	}
	else
	{
		FText SkelMeshName = FText::FromString(SkeletalMesh->GetName());
		const FText Message = FText::Format(LOCTEXT("DNA_CreateErrorMessage", "{0} SkeletalMesh doesn't have Legacy DNA Asset User Data attached!"), SkelMeshName);
		FNotificationInfo Info(Message);
		Info.ExpireDuration = 3.0f;
		Info.bUseLargeFont = false;
		TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(SNotificationItem::CS_Fail);
		}

		return false;
	}
}

void UDNAImporter::ReimportDNAs(UDNA* ReimportDNA)
{
	if(!ReimportDNA)
	{
		const FText Message = LOCTEXT("DNA_ReimportFailedInvalidDNA", "Invalid DNA for reimport!");
		UE_LOGFMT(LogDNAImporter, Error, "{}", *Message.ToString());
		return;
	}

	if (ReimportDNA->AssetImportData && !ReimportDNA->AssetImportData->GetFirstFilename().IsEmpty())
	{
		FString Filename = ReimportDNA->AssetImportData->GetFirstFilename();
		UDNAAssetImportFactory* DNAFactory = NewObject<UDNAAssetImportFactory>(UDNAAssetImportFactory::StaticClass());
		
		bool bSuccess = FReimportManager::Instance()->Reimport(ReimportDNA, false, true, Filename, DNAFactory);
			
		if (!bSuccess)
		{
			const FText Message = LOCTEXT("DNA_ReimportFailedMessage", "Reimporting of DNA failed");
			UE_LOGFMT(LogDNAImporter, Error, "{}", *Message.ToString());
		}
	}
	else
	{
		FText DNAName = FText::FromString(ReimportDNA->GetName());
		const FText Message = FText::Format(LOCTEXT("DNA_ReimportErrorMessage", "DNA Asset or AssetImportData is missing for Reimport {0} "), DNAName);
		FNotificationInfo Info(Message);
		Info.ExpireDuration = 3.0f;
		Info.bUseLargeFont = false;
		TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(SNotificationItem::CS_Fail);
		}

		UE_LOGFMT(LogDNAImporter, Error, "{}", *Message.ToString());
	}
}

void UDNAImporter::ExportDNA(UDNA* ExportDNA)
{
	if(!ExportDNA)
	{
		const FText Message = LOCTEXT("DNA_ExportFailedInvalidDNA", "Invalid DNA for export!");
		UE_LOGFMT(LogDNAImporter, Error, "{}", *Message.ToString());
		return;
	}

	IDesktopPlatform* DesktopPlatform =
		FDesktopPlatformModule::Get();

	if (DesktopPlatform)
	{
		FString ChosenFolder;
		const bool bPicked = DesktopPlatform->OpenDirectoryDialog(
			nullptr,
			TEXT("Choose Folder"),
			TEXT(""),
			ChosenFolder
		);

		if (bPicked)
		{
			FString FileName = FPaths::MakeValidFileName(ExportDNA->GetName());
			const FString Extension = TEXT(".dna");
			const FString FullExportPath = FPaths::Combine(ChosenFolder, FileName + Extension);


			if (ExportDNA && !ChosenFolder.IsEmpty())
			{
				WriteDNAToFile(ExportDNA->GetDNAReader().Get(), EDNADataLayer::All, FullExportPath);
			}

			FText Message;
			FText DNAName = FText::FromString(ExportDNA->GetName());
			bool IsExported = IFileManager::Get().FileExists(*FullExportPath);

			if(IsExported)
			{
				Message = FText::Format(LOCTEXT("DNA_ExportMessageSuccess", "DNA Asset {0} successfuly exported!"), DNAName);
			}
			else
			{
				Message = FText::Format(LOCTEXT("DNA_ExportMessageFail", "DNA Asset {0} failed to be exported. "), DNAName);
			}

			FNotificationInfo Info(Message);
			Info.ExpireDuration = 3.0f;
			Info.bUseLargeFont = false;
			TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
			if (Notification.IsValid())
			{
				Notification->SetCompletionState(IsExported? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
			}
		}
	}
}

FString UDNAImporter::PromptForDNAImportFile()
{
	const FText PromptTitle = LOCTEXT("DNAPromptTitle", "Choose a file to import for DNA");

	FString ChosenFilename("");

	FString ExtensionStr;
	ExtensionStr += TEXT("All model files|*.dna|");
	ExtensionStr += TEXT("DNA files|*.dna|");
	ExtensionStr += TEXT("All files|*.*");

	// First, display the file open dialog for selecting the file.
	TArray<FString> OpenFilenames;
	IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
	bool bOpen = false;
	if (DesktopPlatform)
	{
		bOpen = DesktopPlatform->OpenFileDialog(
			FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
			PromptTitle.ToString(),
			*FEditorDirectories::Get().GetLastDirectory(ELastDirectory::UNR),
			TEXT(""),
			*ExtensionStr,
			EFileDialogFlags::None,
			OpenFilenames
		);
	}

	if (bOpen)
	{
		if (OpenFilenames.Num() == 1)
		{
			ChosenFilename = OpenFilenames[0];
			FEditorDirectories::Get().SetLastDirectory(ELastDirectory::UNR, FPaths::GetPath(ChosenFilename));
		}
	}

	return ChosenFilename;
}

#undef LOCTEXT_NAMESPACE
