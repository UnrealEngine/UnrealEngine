// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

//Visual Verse
#include "VersaTilesIde.h"
#include "UnrealFileSystem.h"
#include "IMessageContext.h"
#include "IVplIde.h"
#include "IVplWidget.h"
#include "VersaTilesDocument.h"
#include "VplTile.h"
#include "VplModel.h"

//Solaris
#include "ISolarisIde.h"

//uLang
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/SourceProject/SourceFileProject.h"
#include "uLang/SourceProject/SourceProjectUtils.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Toolchain/Toolchain.h"
#include "uLang/Syntax/VstNode.h"
#include "VplViewPolicies.h"

//Framework
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Application/SlateApplication.h"

//Widgets
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "SCodeOutlinerWidget.h"
#include "SVstTreeWidget.h"
#include "ErrorListWidget.h"

//Misc
#include "Misc/App.h"
#include "Misc/MessageDialog.h"
#include "Input/Events.h"
#include "Framework/MetaData/DriverMetaData.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
// TODO: for linux we cannot use directory watcher because its not redistributable 
// and fornite server on linux is built without the editor 
#include "IDirectoryWatcher.h"
#include "DirectoryWatcherModule.h"
#endif

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
#include "SourceControlHelpers.h"
#include "ISourceControlModule.h"
#include "SourceControlOperations.h"
#endif

#if WITH_EDITOR
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Engine/Level.h"
#endif

#if !WITH_EDITOR
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#endif

#define LOCTEXT_NAMESPACE "VersaTilesIde"

// Tree view is for debugging the VST used to generate tiles, we will want this disabled in a shipping build
#define SHOW_TREEVIEW true

DEFINE_LOG_CATEGORY_STATIC(LogVersaTilesIDE, Log, All);
// The rainbow animation is a debug tool making it obvious that the widget is ticking even when it shouldn't be, we will want this disabled in a shipping build
constexpr static bool bShowRainbowTicker = true;

SVersaTilesIde::SVersaTilesIde()
	: Config()
	, SourceControlHelper(MakeShared<FVersaTileSourceControlHelpers>())
	, TreeView(nullptr)
	, ActivatedDataSource(nullptr)
	, ActivatedDocument(nullptr)
	, CodeOutliner(nullptr)
	, FileExplorer(IULangVplModule::Get().MakeCodeOutliner(ActivatedDataSource, nullptr, SourceControlHelper, FOnVerseExplorerSelected::CreateRaw(this, &SVersaTilesIde::OpenWithVSCode), FOnVstNodeRequested(), ECodeOutlinerViewType::FilesAndDirectoriesOnly))
	, ErrorWidget(nullptr)
	, DevEnv(nullptr)
	, ProgramBuilder(nullptr)
	, VPLTabManager(nullptr)
	, Layout(nullptr)
	, ProjectSource(nullptr)
	, VPLTab(nullptr)
#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
	, UpdateIntervalInSeconds(0.5f)
	, TimeElapsedSinceLastFileEvent(0.0f)
#endif // VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
	, CloseAllChoice(SVersaTilesIdeCloseAllChoice::PromptAlways)
	, _IsInitialized(false)
	, bEditorLoadingComplete(false)
	, bShouldRefresh(false)
	, bShouldRegenerateSourceFileProject(false)
{
}

SVersaTilesIde::~SVersaTilesIde()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::~SVersaTilesIde);
	UnregisterDirectoryWatcherCallbacks();
}

void FVersaTileSourceControlHelpers::Init()
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	ISourceControlModule& SCCModule = ISourceControlModule::Get();
	SCCModule.RegisterProviderChanged(FSourceControlProviderChanged::FDelegate::CreateSP(this, &FVersaTileSourceControlHelpers::OnSourceControlProviderChanged));
	SourceControlStateChangedDelegateHandle = SCCModule.GetProvider().RegisterSourceControlStateChanged_Handle(FSourceControlStateChanged::FDelegate::CreateSP(this, &FVersaTileSourceControlHelpers::OnSourceControlStateChanged));
#endif

	RefreshSourceControl();
}

void FVersaTileSourceControlHelpers::RefreshSourceControl()
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (ISourceControlModule::Get().IsEnabled())
	{
		if (VersaTilesIde == nullptr)
		{
			return;
		}

		ISourceControlProvider& SourceControlProvider = ISourceControlModule::Get().GetProvider();
		if (SourceControlProvider.UsesChangelists())
		{
			TSharedRef<FUpdatePendingChangelistsStatus, ESPMode::ThreadSafe> UpdatePendingChangelistsOperation = ISourceControlOperation::Create<FUpdatePendingChangelistsStatus>();
			UpdatePendingChangelistsOperation->SetUpdateAllChangelists(true);
			UpdatePendingChangelistsOperation->SetUpdateFilesStates(true);
			UpdatePendingChangelistsOperation->SetUpdateShelvedFilesStates(true);

			SourceControlProvider.Execute(UpdatePendingChangelistsOperation, EConcurrency::Asynchronous);
		}

		const TArray<uLang::CUTF8StringView> SelectedItems = VersaTilesIde->GetSelectedItemPaths();
		if (SelectedItems.Num() > 0)
		{
			TArray<FString> SelectedFiles;
			SelectedFiles.Reserve(SelectedItems.Num());
			for (uLang::CUTF8String CurPath : SelectedItems)
			{
				const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
				if (FileSystem->DoesFileExist(CurPath.AsCString()))
				{
					SelectedFiles.Add(FULangConversionUtils::ULangStrToFString(CurPath));
				}
				else if (FileSystem->DoesDirectoryExist(CurPath.AsCString()))
				{
					FileSystem->IterateDirectory(CurPath.AsCString(), true, [&SelectedFiles](const uLang::CUTF8StringView& FileName, const uLang::CUTF8StringView& Path, bool bIsDirectory)
						{
							if (!bIsDirectory)
							{
								const FString FilePath = FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::CombinePaths(Path, FileName));
								SelectedFiles.Add(FilePath);
							}
							return true;
						});
				}
			}
			if (SelectedFiles.Num() > 0)
			{
				SourceControlProvider.Execute(ISourceControlOperation::Create<FUpdateStatus>(), SelectedFiles, EConcurrency::Asynchronous);
			}
		}
	}
#endif
}

bool FVersaTileSourceControlHelpers::RefreshSourceControlFromCache()
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (ISourceControlModule::Get().IsEnabled())
	{
		ISourceControlProvider& SourceControlProvider = ISourceControlModule::Get().GetProvider();
		if (SourceControlProvider.UsesChangelists())
		{
			TArray<FSourceControlChangelistRef> Changelists = SourceControlProvider.GetChangelists(EStateCacheUsage::Use);
			TArray<FSourceControlChangelistStateRef> ChangelistsStates;
			SourceControlProvider.GetState(Changelists, ChangelistsStates, EStateCacheUsage::Use);

			CheckedOutFiles.Empty();
			for (FSourceControlChangelistStateRef ChangelistState : ChangelistsStates)
			{
				for (const FSourceControlStateRef& File : ChangelistState->GetFilesStates())
				{
					const FString& Path = File->GetFilename();
					CheckedOutFiles.Add(Path);
				}
			}

			return true;
		}
		
		// TODO stanley.hayes : refresh version controls that do not use changelists 
	}
#endif

	return false;
}

void FVersaTileSourceControlHelpers::MarkFilesForDeleteCallback(const TArray<FString> FilesToMarkForDelete, const bool bPromptUser)
{
	if (ensure(VersaTilesIde))
	{
		AttemptToMarkFilesForDelete(FilesToMarkForDelete);
		RefreshSourceControl();
	}
}

void FVersaTileSourceControlHelpers::MarkFilesForAddCallback(const TArray<FString> FilesToMarkForAdd)
{
#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (ensure(VersaTilesIde))
	{
		AttemptToMarkFilesForAdd(FilesToMarkForAdd);
		RefreshSourceControl();
	}
#endif
}

void FVersaTileSourceControlHelpers::Delete(const uLang::CUTF8String Path)
{
	if (ensure(VersaTilesIde))
	{
		VersaTilesIde->Delete(FULangConversionUtils::ULangStrToFString(Path));
	}
}

void FVersaTileSourceControlHelpers::MakeWriteable(const uLang::CUTF8String Path)
{
	if (ensure(VersaTilesIde))
	{
		VersaTilesIde->MakeWriteable(Path);
	}
}

void FVersaTileSourceControlHelpers::CheckOut(const uLang::CUTF8String Path)
{ 
	if (ensure(VersaTilesIde))
	{
		VersaTilesIde->CheckOut(FULangConversionUtils::ULangStrToFString(Path));
		RefreshSourceControl();
	}
}

void FVersaTileSourceControlHelpers::Revert(const uLang::CUTF8String Path)
{ 
	if (ensure(VersaTilesIde))
	{
		VersaTilesIde->Revert(FULangConversionUtils::ULangStrToFString(Path));
		RefreshSourceControl();
	} 
}

void FVersaTileSourceControlHelpers::Diff(const uLang::CUTF8String Path) 
{
	if (ensure(VersaTilesIde))
	{
		VersaTilesIde->Diff(FULangConversionUtils::ULangStrToFString(Path));
	}
};

void FVersaTileSourceControlHelpers::ConfigureSourceControl() 
{
	if (ensure(VersaTilesIde))
	{
		VersaTilesIde->ConfigureSourceControl();
		RefreshSourceControl();
	}
};

void FVersaTileSourceControlHelpers::CreateNewFile(const uLang::CUTF8String Path)
{
	if (ensure(VersaTilesIde))
	{
		uLang::CUTF8String OutFilePathCreated; 
		const bool bFileCreated = VersaTilesIde->CreateNewVerseFile(Path, OutFilePathCreated);
		if (!bFileCreated)
		{
			return;
		}
		ensure(!OutFilePathCreated.IsEmpty());
		VersaTilesIde->OnInvalidateCachedAllVersePackages().ExecuteIfBound();
		VersaTilesIde->OnVerseRebuildDelegate().ExecuteIfBound();
	}
};

void FVersaTileSourceControlHelpers::CreateNewFileAndRefreshProjectCallback(const uLang::CUTF8String Path)
{
	CreateNewFile(Path);

	if (ensure(VersaTilesIde))
	{
		// This refreshes the current project.
		VersaTilesIde->RegenerateSourceFileProject("");

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
		// Add directory to directory watcher if needed 
		FString PackageDirStr = FULangConversionUtils::ULangStrToFString(Path);
		if (!VersaTilesIde->AccessDirectoryChangedHandles().Contains(PackageDirStr))
		{
			if (VersaTilesIde->DirectoryWatcher)
			{
				VersaTilesIde->WatchProjectDirectory(Path);
			}
		}
#endif 
	}
}

void FVersaTileSourceControlHelpers::CreateNewModule(const uLang::CUTF8String InPath)
{
	if (!ensureAlways(VersaTilesIde))
	{
		return; 
	}
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();

	uLang::CUTF8StringBuilder NewModuleFileName("NewModule");
	uLang::CUTF8String NewModuleDirectory = uLang::FilePathUtils::CombinePaths(InPath, NewModuleFileName);
	const uLang::CUTF8String ModuleName = uLang::FilePathUtils::GetNameFromFileOrDir(InPath);

	// Attempt to append 1-10 to name if necessary 
	bool bFoundValidName = false; 

	int32 SuffixIndex = -2;
	while (++SuffixIndex < 26)
	{
		uLang::CUTF8StringBuilder NewModuleFileNameBuilder(NewModuleDirectory);

		if (SuffixIndex >= 0) // For the first attempt we want to append nothing
		{
			NewModuleFileNameBuilder.Append(uLang::UTF8Char('A' + SuffixIndex));
		}

		const bool bHasSameNameAsParentCheck = NewModuleFileNameBuilder == ModuleName;
		const bool bDirectoryAlreadyExists = FileSystem->DoesDirectoryExist(NewModuleFileNameBuilder.AsCString());
		if (!bHasSameNameAsParentCheck && !bDirectoryAlreadyExists)
		{
			bFoundValidName = true;
			NewModuleFileName = NewModuleFileNameBuilder.ToStringView();
			NewModuleDirectory = NewModuleFileNameBuilder.ToStringView();
			break;
		}
	}

	if (!bFoundValidName)
	{
		const FText DialogTitle = LOCTEXT("CreateModuleFailedExists", "Module already exists!");
		const FText ContentText = FText::Format(LOCTEXT("CreateModuleFailedBodyExists", "{0} already exists, please rename an existing module."), FText::FromString(FULangConversionUtils::ULangStrToFString(NewModuleFileName.AsCString())));

		FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
		return;
	}

	if (!FileSystem->CreateDirectory(NewModuleDirectory.AsCString()))
	{
		const FText DialogTitle = LOCTEXT("CreateModuleDirFailed", "Failed to create Module Directory");
		const FText ContentText = FText::Format(LOCTEXT("CreateModuleDirFailedBody", "Failed to make directory at {0}"), FText::FromString(FULangConversionUtils::ULangStrToFString(NewModuleDirectory)));

		FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
		return;
	}
};

bool FVersaTileSourceControlHelpers::RenameFile(const uLang::CUTF8StringView& OldFilePath, const uLang::CUTF8StringView& NewFilePath)
{
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	
	const uLang::CUTF8String OldFilePathString(OldFilePath);
	const uLang::CUTF8String NewFilePathString(NewFilePath);

	// Move file to new directory
	if (!FileSystem->Move(OldFilePathString.AsCString(), NewFilePathString.AsCString()))
	{
		const FText DialogTitle = LOCTEXT("RenameFileFailed", "Failed to rename file");
		const FText ContentText = FText::Format(LOCTEXT("RenameFileFailedBody", "Rename of {0} to {1} failed!"), FText::FromString(FULangConversionUtils::ULangStrToFString(OldFilePathString)), FText::FromString(FULangConversionUtils::ULangStrToFString(NewFilePathString)));
		FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
		return false;
	}

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (USourceControlHelpers::IsEnabled())
	{
		TArray<FString> FilesToDelete;
		FilesToDelete.Add(FULangConversionUtils::ULangStrToFString(OldFilePath));
		AttemptToMarkFilesForDelete(FilesToDelete);

		TArray<FString> FilesToAdd;
		FilesToAdd.Add(FULangConversionUtils::ULangStrToFString(NewFilePath));
		AttemptToMarkFilesForAdd(FilesToAdd);

		RefreshSourceControl();
	}
#endif

	return true;
}

bool FVersaTileSourceControlHelpers::RenameFolder(const uLang::CUTF8StringView& OldFolderPath, const uLang::CUTF8StringView& NewFolderPath)
{
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();

	const uLang::CUTF8String OldFolderPathString(OldFolderPath);
	const uLang::CUTF8String NewFolderPathString(NewFolderPath);

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	// Generate lists of files to move, and where to move them
	TArray<FString> FilesToMarkForDelete;
	if (USourceControlHelpers::IsEnabled())
	{
		FileSystem->IterateDirectory(OldFolderPathString.AsCString(), true,
			[&FilesToMarkForDelete](const uLang::CUTF8StringView& FileName, const uLang::CUTF8StringView& Path, bool bIsDirectory)
			{
				if (!bIsDirectory)
				{
					FilesToMarkForDelete.Add(FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::CombinePaths(Path, FileName)));
				}
				return true;
			});
	}
#endif 

	// Move contents to new directory
	if (!FileSystem->Move(OldFolderPathString.AsCString(), NewFolderPathString.AsCString()))
	{
		const FText DialogTitle = LOCTEXT("RenameDirectoryFailed", "Failed to rename directory");
		const FText ContentText = FText::Format(LOCTEXT("RenamDirectoryFailedBody", "Rename of {0} to {1} failed!"), FText::FromString(FULangConversionUtils::ULangStrToFString(OldFolderPath)), FText::FromString(FULangConversionUtils::ULangStrToFString(NewFolderPath)));
		FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
		return false;
	}

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (USourceControlHelpers::IsEnabled())
	{
		// Generate lists of files to move, and where to move them
		TArray<FString> FilesToMarkForAdd;
		FileSystem->IterateDirectory(NewFolderPathString.AsCString(), true,
			[&FilesToMarkForAdd](const uLang::CUTF8StringView& FileName, const uLang::CUTF8StringView& Path, bool bIsDirectory)
			{
				if (!bIsDirectory)
				{
					FilesToMarkForAdd.Add(FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::CombinePaths(Path, FileName)));
				}
				return true;
			});

		bool bSuccess = true; 
		bSuccess &= AttemptToMarkFilesForDelete(FilesToMarkForDelete);
		bSuccess &= AttemptToMarkFilesForAdd(FilesToMarkForAdd);

		return bSuccess;
	}
	return false;
#else
	return true;
#endif 
}

void FVersaTileSourceControlHelpers::DeleteDirectory(const uLang::CUTF8String Directory)
{
	const FText DirectoryText = FText::FromString(FULangConversionUtils::ULangStrToFString(Directory));
	const FText DialogTitle = FText::Format(LOCTEXT("DeleteDirectoryTitle", "Are you sure you want to delete this directory?"), DirectoryText);
	const FText ContentText = FText::Format(LOCTEXT("DeleteDirectoryBody", "Deleting this directory will delete remove all files within\n {0}"), DirectoryText);
	const EAppReturnType::Type RetValue = FMessageDialog::Open(EAppMsgType::YesNo, ContentText, DialogTitle);

	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();

	if (RetValue == EAppReturnType::Type::Yes)
	{
#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
		if (USourceControlHelpers::IsEnabled())
		{
			// Generate lists of files to mark for delete 
			TArray<FString> FilesToMarkForDelete;
			FileSystem->IterateDirectory(Directory.AsCString(), true,
				[&FilesToMarkForDelete](const uLang::CUTF8StringView& FileName, const uLang::CUTF8StringView& Path, bool bIsDirectory)
				{
					if (!bIsDirectory)
					{
						FilesToMarkForDelete.Add(FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::CombinePaths(Path, FileName)));
					}
					return true;
				});

			if (!USourceControlHelpers::MarkFilesForDelete(FilesToMarkForDelete))
			{
				const FText ErrorDialogTitle = LOCTEXT("MarkFilesForDeleteFailed", "Marking files for deletion failed");
				const FText ErrorContentText = LOCTEXT("MarkFilesForDeleteFailedBody", "Deleting one or more files failed, please check that you have write access and latest. See the log for more information.");
				FMessageDialog::Open(EAppMsgType::Ok, ErrorContentText, ErrorDialogTitle);
				return;
			}

		}
#endif
		
		if (!FileSystem->DeleteDirectory(Directory.AsCString()))
		{
			const FText ErrorDialogTitle = LOCTEXT("FailedToDeleteDirectory", "Could not delete this directory");
			FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("FailedToDeleteDirectoryBody", "An error occurred while trying to delete this directory, please check that you have write access"), ErrorDialogTitle);
		}
	}
}

void FVersaTileSourceControlHelpers::OpenInDefaultEditor(const uLang::CUTF8String Path) { if (ensure(VersaTilesIde)) VersaTilesIde->OpenInDefaultEditor(Path); };
void FVersaTileSourceControlHelpers::CopyPathToClipboard(const uLang::CUTF8String Path) { if (ensure(VersaTilesIde)) VersaTilesIde->CopyPathToClipboard(Path); };
void FVersaTileSourceControlHelpers::OpenFolder(const uLang::CUTF8String Path) { if (ensure(VersaTilesIde)) VersaTilesIde->OpenFolder(Path); }

void FVersaTileSourceControlHelpers::OpenWithVSCodeCallback(const uLang::CUTF8String Path)
{
	if (!this->VersaTilesIde)
	{
		return;
	}
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	if (!FileSystem->DoesFileExist(uLang::CUTF8String(Path).AsCString()))
	{
		return;
	}
	Verse::SLocus LocusToUse = {};
	const TSharedPtr<FVersaTilesDocument> ActiveDocument = this->VersaTilesIde->GetActivatedDocument();
	if (ActiveDocument.IsValid())
	{
		const TSharedPtr<IVplHost> VplHost = ActiveDocument->GetVplHost();
		if (VplHost.IsValid())
		{
			const FVplCursorLocation* CursorLocation = VplHost->GetCursorLoc();
			if (CursorLocation != nullptr)
			{
				const TSharedPtr<Verse::FTile> ActiveTile = CursorLocation->Tile;
				const Verse::Vst::TNodeRef<Verse::Vst::Node>& ActiveVstNode = ActiveTile->GetVstNode();
				const Verse::SLocus& ActiveLocus = ActiveVstNode->Whence();
				LocusToUse = ActiveLocus;
			}
		}
	}
	const bool bOpened = this->VersaTilesIde->OnOpenWithVSCodeRequested.ExecuteIfBound(FULangConversionUtils::ULangStrToFString(Path), LocusToUse.BeginRow(), LocusToUse.BeginColumn());
	if (!bOpened)
	{
		const FText DialogTitle = LOCTEXT("FailedToOpenInVSCodeDialogTitle", "Could not open the file in Visual Studio Code!");
		FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("FailedToOpenInVSCodeDialogText", "An error occurred while trying to open the file in Visual Studio Code. Please check that Visual Studio Code was installed correctly."), DialogTitle);
	}	
	return;
}

void FVersaTileSourceControlHelpers::AddCreateFileToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Directory)
{
	MenuBuilder.AddMenuEntry(LOCTEXT("CreateFileEntry", "Create New Verse File"),
		LOCTEXT("CreateFileTooltip", "Use a Verse template to create a new Verse file."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::CreateNewFile, Directory)
		));
}

void FVersaTileSourceControlHelpers::AddNewVerseFileToProjectToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Directory)
{
	MenuBuilder.AddMenuEntry(LOCTEXT("CreateVerseFile", "Add new Verse file to project"),
		LOCTEXT("AddFileTooltip", "Use a Verse template to add a new Verse file to this project's content directory."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::CreateNewFileAndRefreshProjectCallback, Directory)));
}

void FVersaTileSourceControlHelpers::AddCreateModuleToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Directory)
{
	MenuBuilder.AddMenuEntry(LOCTEXT("CreateModuleEntry", "Create Submodule"),
		LOCTEXT("CreateModuleTooltip", "Create a new module in this directory."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::CreateNewModule, Directory)
		));
}

void FVersaTileSourceControlHelpers::AddRemoveDirectoryToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Directory)
{
	MenuBuilder.AddMenuEntry(LOCTEXT("RemoveDirectoryEntry", "Delete Directory"),
		LOCTEXT("RemoveModuleTooltip", "Deletes directory and all files within it."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::DeleteDirectory, Directory)
		));
}

void FVersaTileSourceControlHelpers::AddFileOperationsToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path)
{
	// Only show Delete option if the file exists 
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	if (FileSystem->DoesFileExist(Path.AsCString()))
	{
		// TODO: Only add delete if source control is not connected 
		MenuBuilder.AddMenuEntry(LOCTEXT("Delete", "Delete"),
			LOCTEXT("Delete file", "Deletes this file."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::Delete, Path)
			));
	}

	// Only add delete if source control is not connected and file is readonly 
	// TODO Stanley.hayes - bring this back and implement make writeable 
#if 0
	if (IFileManager::Get().IsReadOnly(*FULangConversionUtils::ULangStrToFString(Path)))
	{
		MenuBuilder.AddMenuEntry(LOCTEXT("Make Writeable", "Make Writeable - unimplemented"),
			LOCTEXT("Make file writeable", "Override this files 'Read Only' status"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::MakeWriteable, Path)
			));
	}
#endif
}

bool FVersaTileSourceControlHelpers::AttemptToMarkFilesForAdd(const TArray<FString>FilesToMarkForAdd)
{
#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (FilesToMarkForAdd.Num() > 0)
	{
		// TODO: This will still cause issues if only some of the files are marked for delete, to avoid a massive stall we need to add a function to SourceControlHelpers that can query all the files. 
		const FSourceControlState& FileState = USourceControlHelpers::QueryFileState(FilesToMarkForAdd[0]);

		if (FileState.bIsDeleted)
		{
			if (!USourceControlHelpers::RevertFiles(FilesToMarkForAdd))
			{
				const FText DialogTitle = LOCTEXT("RevertFilesFailed", "Failed to revert file(s) marked for delete");
				const FText ContentText = LOCTEXT("RevertFilesFailedBody", "Reverting the file(s) failed, refer to the log for further information");
				FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
				return false;
			}
		}
		else
		{
			if (!USourceControlHelpers::MarkFilesForAdd(FilesToMarkForAdd))
			{
				const FText DialogTitle = LOCTEXT("CheckOutFilesFailed", "Failed to mark file(s) for add");
				const FText ContentText = LOCTEXT("CheckOutFilesFailedBody", "Marking file(s) for add failed, refer to the log for further information");
				FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
				return false;
			}
		}

		return true; 
	}
#endif
	return false; 
}

bool FVersaTileSourceControlHelpers::AttemptToMarkFilesForDelete(const TArray<FString>& FilesToMarkForDelete)
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (!USourceControlHelpers::MarkFilesForDelete(FilesToMarkForDelete))
	{
		const FText DialogTitle = LOCTEXT("MarkFilesForDeleteFailedTitle", "Failed to mark file(s) for deletion");
		const FText ContentText = LOCTEXT("MarkFilesForDeleteFailedContent", "Marking for deletion on file(s) failed, refer to the log for further information.");
		FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
		return false;
	}

	return true;
#else
	for (FString Path : FilesToMarkForDelete)
	{
		
		const FText DialogTitle_NoEditor = FText::Format(LOCTEXT("No Revision Control Connected", "No Revision Control Connected"), FText::FromString(Path));
		const FText ContentText_NoEditor = FText::Format(LOCTEXT("No Revision Control connected, force delete of {0}?", "No Revision Control connected, force delete of {0}?"), FText::FromString(Path));

		const EAppReturnType::Type RetValue_NoEditor = FMessageDialog::Open(EAppMsgType::YesNo, ContentText_NoEditor, DialogTitle_NoEditor);

		if (RetValue_NoEditor == EAppReturnType::Type::Yes)
		{
			const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
			if (const bool bDeleteWriteSuccess = FileSystem->DeleteFile(FULangConversionUtils::FStringToULangStr(Path).AsCString()))
			{
				// Once file is removed the directory watcher should close this tab if its open 
				// TODO: don't close, but rather show an indicator showing this file has been delete?
			}
			else
			{
				FMessageDialog::Open(
					EAppMsgType::Ok, LOCTEXT("FileDeletionTitleBody", "There was an issue deleting this file, please check if you have write access."), LOCTEXT("FileDeletionTitle", "Failed to delete file"));
			}
		}
	}

	return false; 
#endif
}

bool FVersaTileSourceControlHelpers::AttemptToCopyFiles(const TArray<FString>& OriginalFilePaths, const TArray<FString>& NewFilePaths)
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (OriginalFilePaths.Num() > 0 && OriginalFilePaths.Num() == NewFilePaths.Num())
	{
		bool bCopyFileFailedAtLeastOnce = false; 
		const int32 NumFiles = OriginalFilePaths.Num();
		for (int32 i = 0; i < NumFiles; i++)		
		{
			const FText FileDescription;
			FText FailureReason;
			if (!USourceControlHelpers::CopyFileUnderSourceControl(NewFilePaths[i],OriginalFilePaths[i], FileDescription, FailureReason))
			{
				const FText DialogTitle = LOCTEXT("CopyFilesFailed", "Copy file failed");
				const FText ContentText = FText::Format(LOCTEXT("CopyFilesFailedBody", "Copying {0}\nto\n{1}\n failed. Please check that you have write access"), FailureReason, FText::FromString(OriginalFilePaths[i]), FText::FromString(NewFilePaths[i]));
				EAppReturnType::Type ReturnVal = FMessageDialog::Open(EAppMsgType::OkCancel, ContentText, DialogTitle);
				if(ReturnVal == EAppReturnType::Cancel)
				{
					break;
				}
				else
				{
					bCopyFileFailedAtLeastOnce = true;
				}
			}
		}
		return bCopyFileFailedAtLeastOnce;
	}
#endif
	return false;
}


void FVersaTileSourceControlHelpers::AddFileExplorerOptionsToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path)
{
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	const bool bIsValidFile = FileSystem->DoesFileExist(Path.AsCString());
	const bool bIsSnippetFile = uLang::CSourceFileProject::IsSnippetFile(Path.AsCString());
	const bool bIsModuleFile = uLang::CSourceFileProject::IsModuleFile(Path.AsCString());
	
	MenuBuilder.AddMenuEntry(LOCTEXT("GetFullPathEntry", "Copy Full Path"),
		LOCTEXT("Get Full Path", "Gets the full path to the file's location."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::CopyPathToClipboard, Path)
		));

	MenuBuilder.AddMenuEntry(LOCTEXT("OpenContainingFolderEntry", "Open Directory"),
		LOCTEXT("Open Containing Folder", "Open this entry's directory."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::OpenFolder, Path)
		));

	if (bIsValidFile && (bIsSnippetFile || bIsModuleFile))
	{
		// TODO: (YiLiangSiew) This functionality is currently only available when in UEFN, since the VS Code workspace
		// is generated on-demand from there. Until we have equivalent functionality in Visual Verse itself (i.e. button
		// to generate VS Code workspace for the current VST project), this should be only available in editor.
#if		VISUAL_VERSE_ENABLE_SOURCE_CONTROL
		MenuBuilder.AddMenuEntry(LOCTEXT("OpenVSCodeWorkspace", "Open in Visual Studio Code"), LOCTEXT("OpenVSCodeWorkspaceTooltip", "Opens the following file in Visual Studio Code if it is installed."), FSlateIcon(),
			FUIAction(FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::OpenWithVSCodeCallback, Path)));
#endif  // VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	}
}

void FVersaTileSourceControlHelpers::AddOpenWithDefaultEditorToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path)
{
	MenuBuilder.AddMenuEntry(LOCTEXT("OpenWithDefaultEditorEntry", "Open in Default Editor"),
		LOCTEXT("Open in Editor", "Open this file with your default text editor."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::OpenInDefaultEditor, Path)
		));
}

void FVersaTileSourceControlHelpers::AddSourceControlRefreshOptionToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path, bool bShowNewFile)
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	const bool bSourceControlConnected = USourceControlHelpers::IsEnabled();
	if (bSourceControlConnected)
	{
		MenuBuilder.AddMenuEntry(LOCTEXT("RefreshEntry", "Refresh"),
			LOCTEXT("RefreshToolTip", "Refresh Revision Control."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::RefreshSourceControl)
			));
	}
#endif 
}

void FVersaTileSourceControlHelpers::AddSourceControlOptionsToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path, bool bShowNewFile)
{
	if (bShowNewFile)
	{
		AddCreateFileToMenu(MenuBuilder, Path);
	}

#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	const bool bSourceControlConnected = USourceControlHelpers::IsEnabled();
	if (bSourceControlConnected)
	{
		FSourceControlStatePtr State = ISourceControlModule::Get().GetProvider().GetState(*Path, EStateCacheUsage::Use);

		if (State.IsValid())
		{
			if (State->CanCheckout())
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("CheckOutEntry", "Check Out"),
					LOCTEXT("CheckOutToolTip", "Checks out the file from Revision Control."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::CheckOut, Path)
					));
			}
			if (State->CanAdd())
			{
				TArray<FString> Files;
				Files.Add(FULangConversionUtils::ULangStrToFString(Path));
				MenuBuilder.AddMenuEntry(LOCTEXT("MarkforAddEntry", "Mark For Add"),
					LOCTEXT("MarkForAddToolTip", "Adds the file to Revision Control."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::MarkFilesForAddCallback, Files)
					));
			}
			if (State->CanRevert())
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("RevertEntry", "Revert"),
					LOCTEXT("RevertToolTip", "Reverts the file to its original state from Revision Control."),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::Revert, Path)
					));
			}
		}

		MenuBuilder.AddMenuEntry(LOCTEXT("RefreshEntry", "Refresh"),
			LOCTEXT("RefreshToolTip", "Refresh Revision Control."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::RefreshSourceControl)
			));
	}

	MenuBuilder.AddMenuEntry(LOCTEXT("ConfigureSourceControlEntry", "Configure Revision Control"),
		LOCTEXT("ConfigureSourceControlEntryToolTip", "Configure connection to Revision Control."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateRaw(this, &FVersaTileSourceControlHelpers::ConfigureSourceControl)
		));
#endif 

}

void SVersaTilesIde::RefreshCurrentTabDelegate()
{
	ensure(RefreshCurrentTab()); 
}

bool SVersaTilesIde::RefreshCurrentTab()
{
	if (!ActivatedDocument.IsValid() || !ActivatedDocument->GetVplHost())
	{
		return false;
	}

	// Add a star indicating tab has changed
	// TODO: we probably should track this from the TextBuffer
	// Do this in UpdateIdeViews and use VplTextBuffer::HasTextBufferBeenModified
	FString Label("*");
	Label.Append(FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::GetFileName(ActivatedDocument->GetDataSource()->GetPath())));
	ActivatedDocument->GetDocumentTab()->SetLabel(FText::FromString(Label));

	// TODO: (YiLiangSiew) The code outliner and file explorer should ideally update themselves instead of requiring a
	// callback to update them directly.
	const TSharedPtr<Verse::CVplModel> Model = ActivatedDocument->GetVplHost()->GetVplWidget()->GetModel();
	TSharedRef<Verse::CVplModel> ModelRef = Model.ToSharedRef();

	if (TreeView.IsValid())
	{
		TreeView->RefreshModelAndTreeSource(ModelRef);
	}
	if (CodeOutliner.IsValid())
	{
		CodeOutliner->RefreshCodeOutlinerModel(ModelRef);
	}

	return true;
}

bool SVersaTilesIde::RefreshCurrentTab_Deprecated()
{
		if (FVplCursorLocation* CursorLoc = ActivatedDocument->GetVplHost()->GetCursorLoc())
		{
			// Record Cursor State
			int32 SelectedLine = CursorLoc->GetLineIndex();
			Verse::Vst::TNodePtr<Verse::Vst::Node> SelectedNode;
			Verse::SPathToNode PathToAux;
			if (CursorLoc->Tile.IsValid())
			{
				SelectedNode = CursorLoc->Tile->GetVstNode();
				GeneratePathToNode(SelectedNode.AsRef(), ActivatedDataSource->GenVst(), PathToAux);
			}

			// select the following line in the case of an interline insertion
			if (PathToAux.Path.Num() > 0 && CursorLoc->InterlineSelection == FVplCursorLocation::EInterlineSelection::Interline)
			{
				if (CursorLoc->Line->GetScopesOpened().Num() > 0)
				{
					PathToAux.Path.Insert(0, 0);
				}
				else
				{
					PathToAux.Path[0]++;
				}
			}

			// Rebuild the world
			uLang::SBuildManagerParams PbmParams;
			ProgramBuilder = uLang::TSRef<uLang::CProgramBuildManager>::New(PbmParams);
			ProgramBuilder->SetSourceProject(ProjectSource.AsRef());

			uLang::SBuildContext BuildContext = {};
			BuildContext._Params._bSemanticAnalysisOnly = true;

			ProgramBuilder->BuildProject((*ProjectSource.Get()), BuildContext);
			ErrorWidget->SetDiagnostics(BuildContext._Diagnostics);

			// DevEnv->SetBuildManager(ProgramBuilder);

			const uLang::CUTF8String& Path = ActivatedDataSource->GetPath();

			// Set SDockTab OnClose lambda to not include save handling logic on refreshing
			ActivatedDocument->GetDocumentTab()->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda(
				[&DocumentDocs = DocumentDocs, &DocumentTabsWidgets = DocumentTabsWidgets](TSharedRef<SDockTab> InTab)
				{
					if (TSharedPtr<FVersaTilesDocument>* CurrentDocument = DocumentTabsWidgets.Find(InTab))
					{
						uLang::CUTF8String Path = (*CurrentDocument)->GetDataSource()->GetPath();
						DocumentDocs.Remove(Path);
					}
				}));

			// Rebuild Snippet Map
			SnippetMap.Empty();
			for (uLang::CSourceProject::SPackage Package : ProjectSource->_Packages)
			{
				Package._Package->_RootModule->VisitAll([this](const uLang::CSourceModule& Module)
					{
						for (uLang::TSRef<uLang::ISourceSnippet> Snippet : Module._SourceSnippets)
						{
							SnippetMap.Add(Snippet->GetPath(), Snippet);
						}

						return true;
					});
			}

			// Select Tab
			uLang::TSRef<uLang::ISourceSnippet>* NewSnippet = SnippetMap.Find(Path);
			CreateOrOpenTab(*NewSnippet);	 //, true);
			TSharedRef<FVersaTilesDocument> VplDocument = *DocumentDocs.Find(NewSnippet->Get()->GetPath());

			// Begin Updating
			// TODO: (YiLiangSiew) Again, should not be the responsibility of `RefreshCurrentTab`.
			ActivatedDataSource = DevEnv->AddDataSource(*NewSnippet);
			// TODO: (YiLiangSiew) Shouldn't the model update the data source the moment its data is changed?
			// Why defer this until a refresh of the current tab?
			TSharedPtr<Verse::CVplModel> Model = VplDocument->GetVplHost()->GetVplWidget()->GetModel();
			if (ActivatedDataSource.IsValid())
			{
				Model->UpdateDataSource(ActivatedDataSource.ToSharedRef());
			}

			// Rebuild View
			VplDocument->GetVplHost()->GetVplWidget()->OnSnippetsChanged();

			// Force Focus
			FSlateApplication::Get().SetKeyboardFocus(ActivatedDocument->GetVplHost()->GetVplWidget()->AsWidget());

			// Restore Cursor State
			Verse::Vst::TNodePtr<Verse::Vst::Node> OldNode = GetNodeFromPath(ActivatedDataSource->GenVst(), PathToAux);

			if (OldNode.IsValid())
			{
				ActivatedDocument->GetVplHost()->RequestNav(OldNode);
			}
			else
			{
				ActivatedDocument->GetVplHost()->RequestNav(SelectedLine);
			}

			// update code outliner
			TSharedRef<Verse::CVplModel> ModelRef = Model.ToSharedRef();
			CodeOutliner->RefreshCodeOutlinerModel(ModelRef);
			TreeView->RefreshModelAndTreeSource(ModelRef);

			return true;
		}

		return false;
}

bool SVersaTilesIde::RefreshProjectSource(const uLang::CUTF8StringView& PathToOpen)
{
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();

	uLang::TSRef<uLang::CDiagnostics> BuildDiagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
	ProjectSource = uLang::TSRef<uLang::CSourceFileProject>::New(ProjectSource->GetFilePath(), FileSystem, BuildDiagnostics);

	if (!ProjectSource.IsValid())
	{
		return false;
	}

	FileExplorer->RefreshDirectoryTreeSource(ProjectSource->GetFilePath());
	
	// If we have an ActivatedDataSource, update IDE tabs that reference it
	// TODO: Stanley.Hayes ActivatedDataSource should be removed and we should use ActivatedDocument->GetDataSource() instead 
	if (ActivatedDataSource.IsValid())
	{
		ActivatedDataSource->GetOwningEnvironment()->SetBuildManagerRef(ProgramBuilder.AsRef());

		const TSharedRef<Verse::CVplModel> Model = IULangVplModule::Get().FindOrAddModel_ForDataSource(ActivatedDataSource.ToSharedRef());
		if (Model->GetProgramSnippet().GetVst().IsValid())
		{
			if (TreeView.IsValid())
			{
				TreeView->RefreshModelAndTreeSource(Model);
			}
			if (CodeOutliner.IsValid())
			{
				CodeOutliner->RefreshCodeOutlinerModel(Model);
			}
		}
	}
	else
	{
		return true; 
	}

	// We built, but did not open a tab
	if (!FileSystem->DoesFileExist(uLang::CUTF8String(PathToOpen).AsCString()))
	{
		return true; 
	}
	
	// Rebuild Snippet Map to find the tab 
	// TODO: (Stanley.Hayes) Break out early when the Snippet is Found 
	SnippetMap.Empty();
	for (uLang::CSourceProject::SPackage Package : ProjectSource->_Packages)
	{
		Package._Package->_RootModule->VisitAll([this](const uLang::CSourceModule& Module) 
			{
				for (uLang::TSRef<uLang::ISourceSnippet> Snippet : Module._SourceSnippets)
				{
					SnippetMap.Add(Snippet->GetPath(), Snippet);
				}

				return true;
			});
	}

	// If there is no snippet, the path provided does not exists (it was probably deleted)
	uLang::TSRef<uLang::ISourceSnippet>* NewSnippet = SnippetMap.Find(PathToOpen);
	if (NewSnippet == nullptr)
	{
		return true; 
	}
	else
	{
		CreateOrOpenTab(*NewSnippet);
	}

	return true;
}

FReply SVersaTilesIde::ReloadFile(const uLang::CUTF8String FileToRefresh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::ReloadFile);

	TSharedPtr<ISolIdeDataSource> DataSourceToRefresh = ActivatedDataSource;
	TSharedPtr<FVersaTilesDocument> DocumentToRefresh = ActivatedDocument;

	if (!FileToRefresh.IsEmpty())
	{
		const TSharedRef<FVersaTilesDocument>* FoundDocument = DocumentDocs.Find(FileToRefresh);
		if (FoundDocument != nullptr && FoundDocument)
		{
			DocumentToRefresh = *FoundDocument;
			DataSourceToRefresh = DocumentToRefresh->GetDataSource();
		}
	}
	// NOTE: (YiLiangSiew) Handling "loading only if the file contents have changed" is now being handled at the
	// `FSolIdeDataSource` level.
	if (!DataSourceToRefresh->ReloadFromDisk())
	{
		// TODO: (YiLiangSiew) This should not use `FMessageDialog` since it depends on the editor runtime; need
		// a Slate-only dependency for runtime on consoles/in-game UI etc.
		const FText DialogTitle = FText::FromString("Failed to load file!");
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString("The file could not be loaded."), DialogTitle);
		return FReply::Handled();
	}

	// Remove star ('*') from Tab Name
	if (DocumentToRefresh.IsValid() && ActivatedDocument->GetDataSource().IsValid())
	{
		DocumentToRefresh->GetDocumentTab()->SetLabel(FText::FromString(FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::GetFileName(ActivatedDataSource->GetPath()))));
	}

	return FReply::Handled();
}

FReply SVersaTilesIde::SaveFile()
{
#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER 
	FilesSaved.Add(FULangConversionUtils::ULangStrToFString(ActivatedDocument->GetDataSource()->GetPath()));
#endif
	if (!ActivatedDataSource->SaveToDisk())
	{
		// TODO: (YiLiangSiew) This should not use `FMessageDialog` since it depends on the editor runtime; need
		// a Slate-only dependency for runtime on consoles/in-game UI etc.
		const FText DialogTitle = FText::FromString("File save operation failed!");
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString("The file could not be saved."), DialogTitle);
#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
		FilesSaved.Pop();
#endif
		return FReply::Handled();
	}

	// Remove star ('*') from Tab Name
	if (ActivatedDocument.IsValid() && ActivatedDocument->GetDataSource().IsValid())
	{
		ActivatedDocument->GetDocumentTab()->SetLabel(FText::FromString(FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::GetFileName(ActivatedDocument->GetDataSource()->GetPath()))));
	}

	return FReply::Handled();
}

FReply SVersaTilesIde::BuildFile()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::BuildFile);

	if (OnVerseRebuildDelegate().IsBound())
	{
		OnVerseRebuildDelegate().ExecuteIfBound();
		return FReply::Handled();
	}
	else
	{
		uLang::SBuildContext BuildContext = {};
		BuildContext._Params._bSemanticAnalysisOnly = true;
		ProgramBuilder->BuildProject((*ProjectSource.Get()), BuildContext);
		ErrorWidget->SetDiagnostics(BuildContext._Diagnostics);

		ActivatedDataSource->OnDataUpdate().Broadcast();
		return FReply::Handled();
	}
}

FReply SVersaTilesIde::LoadAndBuildFile()
{
	ReloadFile();
	BuildFile();
	return FReply::Handled();
}

bool SVersaTilesIde::UnregisterDirectoryWatcherCallbacks()
{
#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
	if (DirectoryWatcher != nullptr)
	{
		bool bSuccess = true;
		for (const TPair<FString, FDelegateHandle>& Element : DirectoryChangedHandles)
		{
			bSuccess &= DirectoryWatcher->Get()->UnregisterDirectoryChangedCallback_Handle(Element.Key, Element.Value);
		}

		DirectoryChangedHandles.Empty(); 
		return bSuccess;
	}
#endif
	return false;
}

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
bool SVersaTilesIde::WatchProjectDirectory(const uLang::CUTF8String& DirectoryToWatch)
{
	bool bSuccess = true;
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	const FString PackageDirStr = FULangConversionUtils::ULangStrToFString(DirectoryToWatch);
	// NOTE: (yiliang.siew) We only watch directories that are canonically supposed to have user-authored Verse scripts inside of them.
	// Because we don't want to watch every single sub-directory, we manually traverse here and add directory watch callbacks for the directories we _do_ care about.
	if (DirectoryWatcher && FileSystem->DoesDirectoryExist(DirectoryToWatch.AsCString()))
	{
		FDelegateHandle DelegateHandle;
		bSuccess &= DirectoryWatcher->Get()->RegisterDirectoryChangedCallback_Handle(PackageDirStr, IDirectoryWatcher::FDirectoryChanged::CreateRaw(this, &SVersaTilesIde::OnPackageFolderChangeRead), DelegateHandle, IDirectoryWatcher::WatchOptions::IgnoreChangesInSubtree | IDirectoryWatcher::WatchOptions::IncludeDirectoryChanges);
		DirectoryChangedHandles.Add(TPair<FString, FDelegateHandle>(PackageDirStr, DelegateHandle));
		FileSystem->IterateDirectory(DirectoryToWatch.AsCString(), false, [this, &bSuccess](const uLang::CUTF8StringView& FileName, const uLang::CUTF8StringView& Path, bool bIsDirectory)
			{
				const FString FileNameStr = FULangConversionUtils::ULangStrToFString(FileName);
				if (FileNameStr == FPackagePath::GetExternalActorsFolderName()
					|| FileNameStr == FPackagePath::GetExternalObjectsFolderName()
					|| FileName == "_INT" // TODO: Grab this string from:  .\FortniteGame\Plugins\ValkyrieFortnite\Source\ValkyrieFortniteEditor\Private\ValkyrieFortniteEditor.cpp
					|| FileName == "Intermediates") 
				{
					return false;
				}

				if (!bIsDirectory)
				{
					return false;
				}

				FDelegateHandle DelegateHandle;
				const uLang::CUTF8String FilePath = uLang::FilePathUtils::CombinePaths(Path, FileName);
				const FString FilePathFString = FULangConversionUtils::ULangStrToFString(FilePath);
				UE_LOGF(LogVersaTilesIDE, Verbose, "Registering directory watcher callback for: %ls", *FilePathFString);
				if (!DirectoryWatcher->Get()->RegisterDirectoryChangedCallback_Handle(FilePathFString, IDirectoryWatcher::FDirectoryChanged::CreateRaw(this, &SVersaTilesIde::OnPackageSubfolderChangeRead), DelegateHandle, IDirectoryWatcher::WatchOptions::IncludeDirectoryChanges))
				{
					UE_LOGF(LogVersaTilesIDE, Warning, "Failed to register a directory watcher callback for the following directory: %ls. The UI may not update accurately when files are edited.", *FilePathFString);
					bSuccess = false;
					return false;
				}
				DirectoryChangedHandles.Add(FilePathFString, DelegateHandle);
				return true;
			});
	}
	return bSuccess;
}
#endif 


bool SVersaTilesIde::RegisterDirectoryWatcherCallbacks()
{
#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
	if (DirectoryWatcher != nullptr)
	{
		bool bSuccess = true;
		for (const uLang::CSourceProject::SPackage& CurrentPackage : ProjectSource->_Packages)
		{
			const uLang::CSourcePackage::SSettings& PackageSettings = CurrentPackage._Package->GetSettings();
			if (CurrentPackage._bReadonly || PackageSettings._Role != uLang::EPackageRole::Source || (PackageSettings._VerseScope != uLang::EVerseScope::PublicUser && PackageSettings._VerseScope != uLang::EVerseScope::InternalUser))
			{
				continue;
			}
			const uLang::CUTF8String& PackageDir = CurrentPackage._Package->GetDirPath();
			const FString PackageDirStr = FULangConversionUtils::ULangStrToFString(PackageDir);
			// NOTE: (yiliang.siew) We only watch directories that are canonically supposed to have user-authored Verse scripts inside of them.
			// Because we don't want to watch every single sub-directory, we manually traverse here and add directory watch callbacks for the directories we _do_ care about.
			const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
			bSuccess &= WatchProjectDirectory(PackageDir);
		}

		return bSuccess;
	}
#endif 
	return false;
}

void SVersaTilesIde::CreateNewVerseFileInCurrentDirectory()
{
	if (ActivatedDataSource.IsValid())
	{
		uLang::CUTF8String OutFilePath;
		CreateNewVerseFile(uLang::FilePathUtils::GetDirectory(ActivatedDataSource->GetPath()), OutFilePath);
	}
}

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
TMap<FString, FDelegateHandle>& SVersaTilesIde::AccessDirectoryChangedHandles()
{
	return DirectoryChangedHandles;
}
#endif

bool SVersaTilesIde::CreateNewVerseFile(const uLang::CUTF8StringView& InPath, uLang::CUTF8String& OutFilePathCreated)
{
	FString FileName, Body;
	
	const bool bFileCreated = OnCreateNewVerseScriptTemplate().ExecuteIfBound(FileName, Body);
	if (!OnCreateNewVerseScriptTemplate().IsBound())
	{
		FMessageDialog::Open(EAppMsgType::Ok, LOCTEXT("Checkout Issue", "Visual Verse was not initialized through UEFN, file create flow failed to init, hit ok to create the file anyways (NewFile.verse)"), LOCTEXT("UEFN not present!", "UEFN not present!"));
		return false; 
	}

	if (FileName.IsEmpty() || !bFileCreated)
	{
		return false; 
	}

	uLang::CUTF8StringBuilder NewFileName(FULangConversionUtils::FStringToULangStr(FileName));
	NewFileName.Append(uLang::SnippetExt);
	const uLang::CUTF8String NewFilePath = uLang::FilePathUtils::CombinePaths(InPath, NewFileName);
	
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	if (FileSystem->DoesFileExist(NewFilePath.AsCString()))
	{
		const FText DialogTitle = LOCTEXT("FileExistsErrorHeader", "File already exists!");
		const FText ContentText = FText::Format(LOCTEXT("CouldNotWriteToPathError", "Could not write to {0}"), FText::FromString(FULangConversionUtils::ULangStrToFString(NewFilePath)));
		FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
		return false; 
	}

	const uLang::CUTF8String& BodyStr = FULangConversionUtils::FStringToULangStr(Body.IsEmpty() ? "# fill this file with your verse-script" : Body);
	if (const bool bFileWriteSuccess = FileSystem->FileWrite(NewFilePath.AsCString(), BodyStr.AsCString(), BodyStr.ByteLen()))
	{		
		OutFilePathCreated = NewFilePath;
		const FString NewFilePathFString = FULangConversionUtils::ULangStrToFString(NewFilePath);
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
		// When Source Control is enabled, Mark new file for add
		if (USourceControlHelpers::IsEnabled())
		{			
			const bool bWasCheckedOut = USourceControlHelpers::MarkFileForAdd(NewFilePathFString, false);
		
			if (!bWasCheckedOut)
			{
				// Checking file's state only after a failure as this call takes a long time
				const FSourceControlState FileState = USourceControlHelpers::QueryFileState(NewFilePathFString);
				if (FileState.bIsSourceControlled)
				{
					FMessageDialog::Open(
						EAppMsgType::Ok, LOCTEXT("Mark For Add Failure", "There was an issue marking this file for add, check if revision control is properly configured"), LOCTEXT("MarkForAddFailed", "Mark For Add Failed"));
				}
			}
			else if (ActivatedDocument.IsValid())
			{
				TSharedPtr<SDockTab> DocumentTab = ActivatedDocument->GetDocumentTab();
				DocumentTab->SetTabIcon(VplStyle().CheckOutIcon);
			}
			
		}
#endif
		// We use this instead of a normal rebuild call as we need to wait until the `.verse` file is registered in the Asset Registry for it to be availible in the build. See FSolarisEditor::BuildScriptsOnAssetRegistryVerseFileAction for deeper explanation.
		OnVerseFileActionDelegate().ExecuteIfBound(NewFilePathFString, EVerseFileAction::Added);

		// Still perform a full rebuild so that the newly-created package
		// (if, for example, we are adding a new `.verse` file to the project for the first time)
		// gets compiled and updated as part of the project description, and thus will show up in the `.vproject`
		// being written out.
		Config.VerseRebuild_Delegate.ExecuteIfBound();

		// once the file is created, the directory watcher till trigger a refresh of the project
		return true;
	}
	else
	{
		const FText DialogTitle = FText::Format(LOCTEXT("FileCreationFailure", "File Creation Failure!"), FText::FromString(FileName));
		const FText ContentText = FText::Format(LOCTEXT("FileCreationFailureBody", "Could not write to {0}"), FText::FromString(FileName));

		FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);

		return false; 
	}
}

void SVersaTilesIde::OpenWithVSCode(const uLang::CUTF8StringView & InPath)
{
	SourceControlHelper->OpenWithVSCodeCallback(uLang::CUTF8String(InPath));
}

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
void SVersaTilesIde::OnPackageSubfolderChangeRead(const TArray<FFileChangeData>& InChanges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::OnPackageSubfolderChangeRead);

	TArray<TSharedRef<FVersaTilesDocument>> DocumentsToClose;
	DocumentsToClose.Reserve(InChanges.Num());
	for (const FFileChangeData& CurChange : InChanges)
	{
		switch (CurChange.Action)
		{
			case FFileChangeData::EFileChangeAction::FCA_Added:
				[[fallthrough]];
			case FFileChangeData::EFileChangeAction::FCA_Modified:
				bShouldRegenerateSourceFileProject = true;
				break;
			case FFileChangeData::EFileChangeAction::FCA_Removed:
			{
				bShouldRegenerateSourceFileProject = true;
				if (EnumHasAnyFlags(IdeDisplayType, uLang::EVersaTilesIdeLayout::VerseExplorerOnly))
				{
					break;
				}

				TSharedRef<FVersaTilesDocument>* Document = DocumentDocs.Find(FULangConversionUtils::FStringToULangStr(FPaths::ConvertRelativePathToFull(CurChange.Filename)));
				if (Document)
				{
					DocumentsToClose.Add(*Document);
				}
				break;
			}
			case FFileChangeData::EFileChangeAction::FCA_Unknown:
				[[fallthrough]];
			default:
			{
				break;
			}
		}
	}

	// NOTE: (yiliang.siew) Probably should defer this to the `Tick` as well if this becomes a performance issue in the future.
	for (TSharedRef<FVersaTilesDocument>& DocumentToClose : DocumentsToClose)
	{
		DocumentToClose->GetDocumentTab()->RequestCloseTab();
	}
}

void SVersaTilesIde::OnPackageFolderChangeRead(const TArray<FFileChangeData>& InChanges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::OnPackageFolderChangeRead);

	if (!ensureMsgf(DirectoryWatcher, TEXT("Could not load the directory watcher module!")))
	{
		return;
	}
	
	for (const FFileChangeData& CurChange : InChanges)
	{
		const FString FullPath = FPaths::ConvertRelativePathToFull(CurChange.Filename);
		const uLang::CUTF8String FilePath = FULangConversionUtils::FStringToULangStr(FullPath);
		switch (CurChange.Action)
		{
			case FFileChangeData::EFileChangeAction::FCA_Added:
			{
				if (FPaths::DirectoryExists(FullPath))
				{
					if (!DirectoryChangedHandles.Contains(FullPath))
					{
						FDelegateHandle DelegateHandle;
						if (!DirectoryWatcher->Get()->RegisterDirectoryChangedCallback_Handle(FullPath, IDirectoryWatcher::FDirectoryChanged::CreateRaw(this, &SVersaTilesIde::OnPackageSubfolderChangeRead), DelegateHandle, IDirectoryWatcher::WatchOptions::IncludeDirectoryChanges))
						{
							UE_LOGF(LogVersaTilesIDE, Warning, "Failed to register a directory watcher callback for the following directory: %ls. The UI may not update accurately when files are edited.", *FullPath);
						}
						DirectoryChangedHandles.Add(FullPath, DelegateHandle);
					}
				}
				
				bShouldRegenerateSourceFileProject = true;
				break;
			}
			case FFileChangeData::EFileChangeAction::FCA_Modified:
			{
				// TODO: Don't bother raising the dialog because this could happen for potentially lots of files. We have to re-visit this with a better "Yes to all" dialog.
				break;
			}
			case FFileChangeData::EFileChangeAction::FCA_Removed:
			{
				if (FDelegateHandle* DelegateHandle = DirectoryChangedHandles.Find(FullPath))
				{
					DirectoryWatcher->Get()->UnregisterDirectoryChangedCallback_Handle(FullPath, *DelegateHandle);
					DirectoryChangedHandles.Remove(FullPath);
				}

				bShouldRegenerateSourceFileProject = true;

				if (EnumHasAnyFlags(IdeDisplayType, uLang::EVersaTilesIdeLayout::VerseExplorerOnly))
				{
					break;
				}

				TSharedRef<FVersaTilesDocument>* Document = DocumentDocs.Find(FilePath);
				if (Document)
				{
					Document->Get().GetDocumentTab()->RequestCloseTab();
				}
				break;
			}
			case FFileChangeData::EFileChangeAction::FCA_Unknown:
				[[fallthrough]];
			default:
			{
				break;
			}
		}
	}
}
#endif  // VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER

bool SVersaTilesIde::IsInitialized()
{
	return this->_IsInitialized;
};

bool SVersaTilesIde::RegenerateSourceFileProject(const uLang::CUTF8String& OptionalNewProject)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::RegenerateSourceFileProject);
	const bool bRefreshCurrentProject = OptionalNewProject.IsEmpty();

	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	uLang::TSRef<uLang::CDiagnostics> BuildDiagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
	ProjectSource = uLang::TSRef<uLang::CSourceFileProject>::New(bRefreshCurrentProject ? ProjectSource->GetFilePath() : OptionalNewProject, FileSystem, BuildDiagnostics);
	FileExplorer->RefreshDirectoryTreeSource(ProjectSource->GetFilePath());
	
	if (!bRefreshCurrentProject)
	{
		UnregisterDirectoryWatcherCallbacks();
		RegisterDirectoryWatcherCallbacks(); 
	}

	if (BuildDiagnostics->HasGlitches())
	{
#if WITH_EDITOR
		const FText ErrorText = LOCTEXT("CSourceFileProject_Error", "CSourceFileProject initialized with Warnings or Errors, check the log for more information."); 
		FNotificationInfo Info(ErrorText);
		Info.ExpireDuration = 3.0f;
		Info.bUseSuccessFailIcons = true;
		FSlateNotificationManager::Get().AddNotification(Info);
#endif

		for (const uLang::TSRef<uLang::SGlitch>& Glitch : BuildDiagnostics->GetGlitches())
		{
			if (Glitch->_Result.IsError())
			{
				UE_LOGF(LogVersaTilesIDE, Error, "%ls", *FULangConversionUtils::ULangStrToFString(Glitch->AsFormattedString()));
			}
			else
			{
				UE_LOGF(LogVersaTilesIDE, Warning, "%ls", *FULangConversionUtils::ULangStrToFString(Glitch->AsFormattedString()));
			}
		}
		
		return false;
	}
	else
	{
		// Todo: With Verse composer in the editor we do still want to build
		// This used to be the call site for RefreshProjectSource, which would trigger a build
		return true;
	}
}

bool SVersaTilesIde::UpdateProjectSourcePath(const uLang::CUTF8String& ProjectFilePath, TArray<uLang::CUTF8String> ProjectContentDirs)
{
	FileExplorer->UpdateProjectContentDirs(MoveTemp(ProjectContentDirs));
	return RegenerateSourceFileProject(ProjectFilePath);
}

bool SVersaTilesIde::CreateOrBringForwardDocument(const uLang::CUTF8String& Path)
{
	uLang::TSRef<uLang::ISourceSnippet>* Snippet = SnippetMap.Find(Path);
	if (!Snippet)
	{
		return false;
	}
	CreateOrOpenTab(*Snippet);
	return true;
}

TSharedPtr<SDockTab> SVersaTilesIde::CreateOrOpenTab(const uLang::TSRef<uLang::ISourceSnippet>& Snippet)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::CreateOrOpenTab);

	auto VplDocument = DocumentDocs.Find(Snippet->GetPath());
	if (VplDocument && (*VplDocument).Get().GetDocumentTab().IsValid())
	{
		(*VplDocument).Get().GetDocumentTab()->ActivateInParent(ETabActivationCause::SetDirectly);
		return (*VplDocument).Get().GetDocumentTab();
	}
	else
	{
		const auto& Document = MakeShared<FVersaTilesDocument>();
		TSharedRef<IVplHost> VplHost = Document->InitVplWidget(Snippet);
		VplHost->SetGoToDef(FOnGoToDef::CreateLambda([this](const uLang::VerseAssist::SDefinition& Definition)
			{
				GoToDefinition(Definition);
			}));
		VplHost->SetGetErrorWidget(FOnGetErrorWidget::CreateLambda([this]()
			{
				return ErrorWidget;
			}));
		VplHost->SetSave(FOnSave::CreateLambda([this]()
			{
				SaveFile();
			}));
		VplHost->SetLoad(FOnLoad::CreateLambda([this]()
			{
				ReloadFile();
			}));

		const uLang::CUTF8String Path = Snippet->GetPath();
		DocumentDocs.Add(Path, Document);

		const auto& DocumentTab =
			SNew(SDockTab)
				.Label(FText::FromString(FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::GetFileName(Path))))
				.ToolTipText(FText::FromString(FULangConversionUtils::ULangStrToFString(Path)))
				.TabRole(ETabRole::DocumentTab)[VplHost->AsWidget()]
				.OnTabClosed_Lambda(
					[this, &TmpDocumentDocs = DocumentDocs, &TmpDocumentTabsWidgets = DocumentTabsWidgets](TSharedRef<SDockTab> InTab)
					{
						TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::OnTabClosedLambda);

						TSharedPtr<FVersaTilesDocument>* CurrentDocument = TmpDocumentTabsWidgets.Find(InTab);
						if (CurrentDocument != nullptr && (*CurrentDocument).IsValid())
						{
							const uLang::CUTF8String& Path = (*CurrentDocument)->GetDataSource()->GetPath();
							TmpDocumentDocs.Remove(Path);

							// No one is present to answer this modal in an unattended session, so save instead of prompting.
							if (UE::IsRunningUnattendedScript() || FApp::IsUnattended())
							{
								const bool bWasSaved = (*CurrentDocument)->GetDataSource()->SaveToDisk();
								ensureMsgf(bWasSaved == true, TEXT("Failed to save to disk!"));
								return;
							}

							// TODO: (YiLiangSiew) Do this in Slate instead and also only prompt if there are unsaved changes.
							// We need to do this because there _is_ no window manager on consoles/runtime.
							// Also because FMessageDialog doesn't seem to be working for the larger enum types.
							switch (this->CloseAllChoice)
							{
								case SVersaTilesIdeCloseAllChoice::PromptAlways:
								{
									const EAppReturnType::Type ConfirmClose =
										FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No,
											FText::FromString("Closing this tab will lose any information you have not yet saved.\n"
															  "Do you want to save?"),
											FText::FromString("Save unsaved changes?"));
									switch (ConfirmClose)
									{
										case EAppReturnType::Yes:
										{
											const bool bWasSaved = (*CurrentDocument)->GetDataSource()->SaveToDisk();
											ensureMsgf(bWasSaved == true, TEXT("Failed to save to disk!"));
											break;
										}
										case EAppReturnType::YesAll:
										{
											const bool bWasSaved = (*CurrentDocument)->GetDataSource()->SaveToDisk();
											ensureMsgf(bWasSaved == true, TEXT("Failed to save to disk!"));
											this->CloseAllChoice = SVersaTilesIdeCloseAllChoice::SaveAll;
											break;
										}
										case EAppReturnType::NoAll:
											this->CloseAllChoice = SVersaTilesIdeCloseAllChoice::NoSaveAll;
											break;
										case EAppReturnType::No:	// falls through
										case EAppReturnType::Cancel:
											this->CloseAllChoice = SVersaTilesIdeCloseAllChoice::PromptAlways;
											// TODO: (YiLiangSiew) Need to block tab closing. Really this logic needs to be promoted
											// to `SVersaTilesIde` closing itself.
											return;
										default:
											break;
									}
									break;
								}
								case SVersaTilesIdeCloseAllChoice::SaveAll:
								{
									const bool bWasSaved = (*CurrentDocument)->GetDataSource()->SaveToDisk();
									ensureMsgf(bWasSaved == true, TEXT("Failed to save to disk!"));
									break;
								}
								case SVersaTilesIdeCloseAllChoice::NoSaveAll:	 // falls through
								default:
									break;
							}
						}
						else
						{
							this->CloseAllChoice = SVersaTilesIdeCloseAllChoice::PromptAlways;
						}
						return;
					});

		const bool bIsCheckedOut = SourceControlHelper->IsCheckedOut(Path);
		DocumentTab->SetTabIcon(bIsCheckedOut ? VplStyle().CheckOutIcon : nullptr);
		
		// TODO: Fix source control stomping this icon 
		if (IFileManager::Get().IsReadOnly(*FULangConversionUtils::ULangStrToFString(Path)))
		{
			DocumentTab->SetTabIcon(VplStyle().LockIcon);
		}

		Document->SetDocumentTab(DocumentTab);
		
		Document->GetVplHost()->GetVplWidget()->GetModel()->OnRequestRefresh().AddRaw(this, &SVersaTilesIde::RefreshCurrentTabDelegate);
		
		DocumentTab->SetOnExtendContextMenu(SDockTab::FExtendContextMenu::CreateRaw(this, &SVersaTilesIde::AddMenuItemsForFilePathCallback, Document->GetDataSource()->GetPath()));
		DocumentTabsWidgets.Add(DocumentTab, Document);
		ActivatedDataSource = Document->GetDataSource();

		if (EnumHasAnyFlags(IdeDisplayType, uLang::EVersaTilesIdeLayout::VerseExplorerOnly))
		{
			return DocumentTab;
		}

		if(DocumentTabsWidgets.Num() == 1)
		{
			RegisterTabSpawners();
#if WITH_EDITOR
			ChildSlot
			[
				VPLTabManager->RestoreFrom(Layout.ToSharedRef(), ConstructUnderWindow.IsValid() ? ConstructUnderWindow.Pin() : TSharedPtr<SWindow>()).ToSharedRef()
			];
#else //!WITH_EDITOR
			VPLTabManager->RestoreFrom(Layout.ToSharedRef(), ConstructUnderWindow.IsValid() ? ConstructUnderWindow.Pin() : TSharedPtr<SWindow>());
			ChildSlot[SNew(SBorder)];
#endif
		}

		VPLTabManager->InsertNewDocumentTab("Code Area", FTabManager::ESearchPreference::RequireClosedTab, DocumentTab);

		return DocumentTab;
	}
}

void SVersaTilesIde::AddMenuItemsForFilePathCallback(FMenuBuilder& MenuBuilder, const uLang::CUTF8String Path)
{
	MenuBuilder.BeginSection("OpenWith", LOCTEXT("OpenWith", "Open with..."));
	SourceControlHelper->AddFileExplorerOptionsToMenu(MenuBuilder, Path);
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("Source Control", LOCTEXT("Revision Control", "Revision Control"));
	SourceControlHelper->AddSourceControlOptionsToMenu(MenuBuilder, Path, false);
	MenuBuilder.EndSection(); 

	return;
}

void SVersaTilesIde::OpenInDefaultEditor(const uLang::CUTF8String Path)
{
	FPlatformProcess::LaunchFileInDefaultExternalApplication(*FULangConversionUtils::ULangStrToFString(Path));
}

void SVersaTilesIde::OpenFolder(const uLang::CUTF8String Path)
{
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	const bool bIsFile = FileSystem->DoesFileExist(Path.AsCString());
	const bool bIsDirectory = FileSystem->DoesDirectoryExist(Path.AsCString());

	uLang::CUTF8String FolderToOpen;
	if (bIsFile)
	{
		FolderToOpen = uLang::FilePathUtils::GetDirectory(Path);
	}
	else if (bIsDirectory)
	{
		FolderToOpen = Path;
	}
	else
	{
		ensureAlwaysMsgf(false, TEXT("Bad Input Path"));
	}

	FPlatformProcess::ExploreFolder(*FULangConversionUtils::ULangStrToFString(FolderToOpen));
}

void SVersaTilesIde::ConfigureSourceControl()
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	ELoginWindowMode::Type Mode = !FSlateApplication::Get().GetActiveModalWindow().IsValid() ? ELoginWindowMode::Modeless : ELoginWindowMode::Modal;
	EOnLoginWindowStartup::Type Startup = EOnLoginWindowStartup::PreserveProvider;
	ISourceControlModule::Get().ShowLoginDialog(FSourceControlLoginClosed(), Mode, Startup);
#endif
}

bool FVersaTileSourceControlHelpers::IsCheckedOut(const uLang::CUTF8String& Path)
{
	const bool bIsCheckedOut = CheckedOutFiles.Contains(FULangConversionUtils::ULangStrToFString(Path));
	return bIsCheckedOut;
}

void SVersaTilesIde::Diff(const FString& Path)
{
	// when py files are diffable, we should be able to use the standard diff path here, see JIRA: UE-141842
}

void SVersaTilesIde::Revert(const FString& Path)
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	const FString FileName = FPaths::GetCleanFilename(Path);

	const FText DialogTitle = FText::Format(LOCTEXT("RevertTitle", "Revert {0}?"), FText::FromString(FileName));
	const FText ContentText = FText::Format(LOCTEXT("RevertBody", "Any work done in {0} will be lost if reverted..."), FText::FromString(FileName));

	EAppReturnType::Type RetValue = FMessageDialog::Open(EAppMsgType::YesNo, ContentText, DialogTitle);
	
	if (RetValue == EAppReturnType::Yes)
	{
		const bool bWasReverted = USourceControlHelpers::RevertFile(Path, false);

		if (!bWasReverted)
		{
			FMessageDialog::Open(
				EAppMsgType::Ok, LOCTEXT("Revert Issue", "There was an issue reverting this file, check if Revision Control is properly configured"), LOCTEXT("RevertFailed", "Revert Failed"));
		}

		if (ActivatedDocument.IsValid())
		{
			TSharedPtr<SDockTab> DocumentTab = ActivatedDocument->GetDocumentTab();
			DocumentTab->SetTabIcon(VplStyle().Blank);
		}
	}
#endif
}

#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
void SVersaTilesIde::OnSourceControlProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider)
{
	OldProvider.UnregisterSourceControlStateChanged_Handle(SourceControlStateChangedDelegateHandle);
	if (!IsEngineExitRequested())
	{
		SourceControlStateChangedDelegateHandle = NewProvider.RegisterSourceControlStateChanged_Handle(
			FSourceControlStateChanged::FDelegate::CreateSP(this, &SVersaTilesIde::OnSourceControlStateChanged));
		Refresh();
	}
}

void FVersaTileSourceControlHelpers::OnSourceControlProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider)
{
	OldProvider.UnregisterSourceControlStateChanged_Handle(SourceControlStateChangedDelegateHandle);
	SourceControlStateChangedDelegateHandle = NewProvider.RegisterSourceControlStateChanged_Handle(FSourceControlStateChanged::FDelegate::CreateSP(this, &FVersaTileSourceControlHelpers::OnSourceControlStateChanged));

	RefreshSourceControlFromCache();
}
#endif

void SVersaTilesIde::OnSourceControlStateChanged()
{
	bShouldRefresh = true;
}

void SVersaTilesIde::CheckOut(const FString& Path)
{
#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	const bool bWasCheckedOut = USourceControlHelpers::CheckOutOrAddFile(Path, false);
	if (!bWasCheckedOut)
	{
		FMessageDialog::Open(
			EAppMsgType::Ok, LOCTEXT("Checkout Failure", "There was an issue checking out this file, check if Revision Control is properly configured"), LOCTEXT("CheckoutFailureTitle", "Check Out Failed"));
	}
	else
	{
		if (ActivatedDocument.IsValid())
		{
			TSharedPtr<SDockTab> DocumentTab = ActivatedDocument->GetDocumentTab();
			DocumentTab->SetTabIcon(VplStyle().CheckOutIcon);
		}
	}
#endif
}

void SVersaTilesIde::Delete(const FString& Path)
{
	const FString CleanFileName = FPaths::GetCleanFilename(Path);
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();

	const FText DialogTitle = FText::Format(LOCTEXT("DeleteTitle", "Delete {0}?"), FText::FromString(CleanFileName));
	const FText ContentText = FText::Format(LOCTEXT("DeleteBody", "Are you sure you would like delete {0}?"), FText::FromString(CleanFileName));

	const EAppReturnType::Type RetValue = FMessageDialog::Open(EAppMsgType::YesNo, ContentText, DialogTitle);
	if (RetValue == EAppReturnType::Type::Yes)
	{
#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
		if (!USourceControlHelpers::IsAvailable() || !USourceControlHelpers::MarkFileForDelete(Path))
#endif
		{
			FileSystem->DeleteFile(FULangConversionUtils::FStringToULangStr(Path).AsCString());
			// We use this instead of a normal rebuild call as we need to wait until the `.verse` file is un-registered from the Asset Registry otherwise it will still be availible in the build. See FSolarisEditor::BuildScriptsOnAssetRegistryVerseFileAction for deeper explanation.
			OnVerseFileActionDelegate().ExecuteIfBound(Path, EVerseFileAction::Removed);
		}
	}
}

void SVersaTilesIde::MakeWriteable(const uLang::CUTF8String& Path)
{
	// Unimplemented
}

void SVersaTilesIde::CopyPathToClipboard(const uLang::CUTF8String Path)
{
	FString PathStr = FULangConversionUtils::ULangStrToFString(Path);
	FPaths::MakePlatformFilename(PathStr);
	FPlatformApplicationMisc::ClipboardCopy(*PathStr);
}

TSharedRef<SDockTab> MakePlaceholderTab()
{
	return SNew(SDockTab)
		[
			SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("No files found", "Could not find any Verse files to open."))
			]
		];
}

TSharedRef<SDockTab> SVersaTilesIde::CreateFileExplorerTab(const FSpawnTabArgs& Args, FName TabIdentifier)
{
	if (ActivatedDataSource.IsValid())
	{
		FileExplorer = IULangVplModule::Get().MakeCodeOutliner(ActivatedDataSource.ToSharedRef(), ProgramBuilder->GetProjectVst(), SourceControlHelper,
			FOnVerseExplorerSelected::CreateLambda([this](const uLang::CUTF8StringView& InPath)
			{
				uLang::TSRef<uLang::ISourceSnippet>* SourceSnippet = SnippetMap.Find(InPath);
				if (SourceSnippet && SourceSnippet->IsValid())
				{
					CreateOrOpenTab(*SourceSnippet);
				}
			}),
			FOnVstNodeRequested::CreateLambda([&DocumentDocs = DocumentDocs](const uLang::CUTF8StringView& InPath)
				{				
					if (TSharedRef<FVersaTilesDocument>* DocumentPtr = DocumentDocs.Find(InPath))
					{
						TSharedRef<FVersaTilesDocument> VplDocument = *DocumentPtr;
						Verse::Vst::TNodePtr<Verse::Vst::Node> Node = VplDocument->GetDataSource()->GetVst();
						return Node;
					}
					return Verse::Vst::TNodePtr<Verse::Vst::Node>(nullptr);
				}),
			ECodeOutlinerViewType::FilesAndDirectoriesOnly
			);

		TSharedRef<SDockTab> NewDocTab =
		SNew(SDockTab)
		.Clipping(EWidgetClipping::ClipToBounds)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("Load", "Load"))
						.OnClicked_Raw(this, &SVersaTilesIde::ReloadFile)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("Save", "Save"))
						.OnClicked_Raw(this, &SVersaTilesIde::SaveFile)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("Build", "Build"))
						.OnClicked_Raw(this, &SVersaTilesIde::BuildFile)
					]
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				FileExplorer->AsWidget()
			]
		];

		return NewDocTab;
	}
	else
	{
		return MakePlaceholderTab();
	}
}

TSharedRef<SDockTab> SVersaTilesIde::CreateSplashPage(const FSpawnTabArgs& Args, FName TabIdentifier)
{
	return MakePlaceholderTab();
}

TSharedRef<SDockTab> SVersaTilesIde::CreateTreeViewTab(const FSpawnTabArgs& Args, FName TabIdentifier)
{
	if (ActivatedDataSource.IsValid())
	{
		TreeView = IULangVplModule::Get().MakeVstTree(ActivatedDataSource.ToSharedRef());

		auto NewDocTab =
			SNew(SDockTab)
			.Clipping(EWidgetClipping::ClipToBounds)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBorder)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(STextBlock).Visibility(bShowRainbowTicker ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed)
							.ColorAndOpacity_Lambda([]()
							{
								static int32 Counter = 0;
								Counter = (Counter + 1) % 255;
								return FLinearColor::MakeFromHSV8(Counter, 192, 255);
							})
							// Uncomment to hide the OnPaint animation (for demo purposes)
							//.Visibility(EVisibility::Collapsed)
							.Text_Lambda([]()
							{
								static int32 Counter = 0;
								switch (Counter = (Counter + 1) % 8)
								{
								default:
								case 0: return LOCTEXT("Spinner0", ".oO     ");
								case 1: return LOCTEXT("Spinner1", " .oO    ");
								case 2: return LOCTEXT("Spinner2", "  .oO   ");
								case 3: return LOCTEXT("Spinner3", "   .oO  ");
								case 4: return LOCTEXT("Spinner4", "    .oO ");
								case 5: return LOCTEXT("Spinner5", "     .oO");
								case 6: return LOCTEXT("Spinner6", "O     .o");
								case 7: return LOCTEXT("Spinner7", "oO     .");
								}
							})
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(LOCTEXT("Load", "Load"))
							.OnClicked_Raw(this, &SVersaTilesIde::ReloadFile)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(LOCTEXT("Save", "Save"))
							.OnClicked_Raw(this, &SVersaTilesIde::SaveFile)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(LOCTEXT("Build", "Build"))
							.OnClicked_Raw(this, &SVersaTilesIde::BuildFile)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(LOCTEXT("Compile", "Compile"))
							.OnClicked_Raw(this, &SVersaTilesIde::LoadAndBuildFile)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(LOCTEXT("Load and Build", "Load and Build"))
							.OnClicked_Raw(this, &SVersaTilesIde::LoadAndBuildFile)
						]
					]
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					TreeView->AsWidget()
				]
			];

		return NewDocTab;
	}
	else
	{
		return MakePlaceholderTab();
	}
}

TSharedRef<SDockTab> SVersaTilesIde::CreateCodeOutlinerTab(const FSpawnTabArgs& Args, FName TabIdentifier)
{
	if (ActivatedDataSource.IsValid())
	{
		CodeOutliner = IULangVplModule::Get().MakeCodeOutliner(ActivatedDataSource.ToSharedRef(), nullptr, SourceControlHelper, FOnVerseExplorerSelected(),
			FOnVstNodeRequested::CreateLambda([&DocumentDocs = DocumentDocs](uLang::CUTF8StringView InPath)
				{
					if (const TSharedRef<FVersaTilesDocument>* DocumentPtr = DocumentDocs.Find(InPath))
					{
						TSharedRef<FVersaTilesDocument> VplDocument = *DocumentPtr;
						Verse::Vst::TNodePtr<Verse::Vst::Node> Node = VplDocument->GetDataSource()->GetVst();
						return Node;
					}
					return Verse::Vst::TNodePtr<Verse::Vst::Node>(nullptr);
				}),
				ECodeOutlinerViewType::SymbolsOnly
		);

		auto NewDocTab =
			SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			.Clipping(EWidgetClipping::ClipToBounds);

		NewDocTab->SetContent(CodeOutliner->AsWidget());
		return NewDocTab;
	}
	else
	{
		return MakePlaceholderTab();
	}
}

void SVersaTilesIde::DisplayErrors(const uLang::TSRef<uLang::CDiagnostics>& Diagnostics)
{
	if (!ErrorWidget.IsValid())
	{
		return;
	}
}

TSharedRef<SDockTab> SVersaTilesIde::CreateErrorListTab(const FSpawnTabArgs& Args, FName TabIdentifier)
{
	if (ActivatedDataSource)
	{
		for (auto TabsIterator = DocumentTabsWidgets.CreateConstIterator(); TabsIterator; ++TabsIterator)
		{
			const auto& Document = TabsIterator.Value();
			if (Document.IsValid())
			{
				Document->GetVplHost()->SetOnCursorChanged(
					FOnTileCursorChanged::CreateLambda([this](const TSharedPtr<Verse::FTile>& Tile, ESelectInfo::Type SelectionInfo)
						{
							if (SelectionInfo != ESelectInfo::Direct)
							{
								ErrorWidget->SelectUsingId(Tile->GetVstNode());
							}
						}
				));
			}
		}

		return
			SNew(SDockTab)
			.Clipping(EWidgetClipping::ClipToBounds)
			[
				ErrorWidget->AsWidget()
			];
	}
	else
	{
		return MakePlaceholderTab();
	}
}

void SVersaTilesIde::OnTabForegrounded(TSharedPtr<SDockTab> PreviouslyActive, TSharedPtr<SDockTab> NewlyActivated)
{
	OnActiveTabChanged(PreviouslyActive, NewlyActivated);
}

void SVersaTilesIde::OnActiveTabChanged(TSharedPtr<SDockTab> PreviouslyActive, TSharedPtr<SDockTab> NewlyActivated)
{
	// Slate sets the active tab to `NULL` when a drag operation is initiated. Then when the drag event is finished,
	// it brings the tab to the front, invoking this callback again with now the previously active tab being invalidated.
	// (since the active tab is changed yet again). Then, when the mouse button is released, the `DroppedOntoNothing()`
	// callback yet again invokes another `OnActiveTabChanged` event since it foregrounds our tab with no backgrounded tab.
	// In summary; we cannot assume this callback is always invoked in a proper manner.

	if ((!PreviouslyActive.IsValid() || !NewlyActivated.IsValid())
		|| NewlyActivated->GetTabManagerPtr() != PreviouslyActive->GetTabManagerPtr()
		|| EnumHasAnyFlags(IdeDisplayType, uLang::EVersaTilesIdeLayout::VerseExplorerOnly)
		|| DocumentTabsWidgets.Num() < 1)
	{
		return;
	}

	if (TSharedPtr<FVersaTilesDocument>* CurrentDocument = DocumentTabsWidgets.Find(NewlyActivated))
	{
		ActivatedDocument = *CurrentDocument;
		if (!ActivatedDataSource.IsValid() || CurrentDocument->Get()->GetDataSource() != ActivatedDataSource)
		{
			ActivatedDataSource = CurrentDocument->Get()->GetDataSource();
			if (!ActivatedDataSource.IsValid())
			{
				return;
			}
			TSharedRef<Verse::CVplModel> Model = IULangVplModule::Get().FindOrAddModel_ForDataSource(ActivatedDataSource.ToSharedRef());
			if (Model->GetProgramSnippet().GetVst().IsValid())
			{
				if (TreeView.IsValid())
				{
					TreeView->RefreshModelAndTreeSource(Model);
				}
				if (CodeOutliner.IsValid())
				{
					CodeOutliner->RefreshCodeOutlinerModel(Model);
				}
			}
		}

		ActivatedDocument->GetVplHost()->SetOnCursorChanged(FOnTileCursorChanged::CreateLambda(
			[this](const TSharedPtr<Verse::FTile>& Tile, ESelectInfo::Type SelectionInfo)
			{
				if (SelectionInfo != ESelectInfo::Direct)
				{
					ErrorWidget->SelectUsingId(Tile->GetVstNode());
				}
			}));
	}

}

void SVersaTilesIde::GoToDefinition(const uLang::VerseAssist::SDefinition& Definition)
{
	if (Definition.AstNode == nullptr)
	{
		return;
	}
	const Verse::Vst::Node* VstNode = Definition.AstNode->GetMappedVstNode();
	if (VstNode == nullptr)
	{
		return;
	}
	// TODO: (yiliang.siew) Find the snippet that this VST node is defined in, and navigate to its locus.
	const uLang::CUTF8String SnippetPath = VstNode->GetSnippetPath();
	const bool bStat = this->CreateOrBringForwardDocument(SnippetPath);
	check(bStat);
	ActivatedDocument->GetVplHost()->GetVplWidget()->MoveCursor(VstNode->GetSharedSelf(), true);
	if (VstNode->IsA<Verse::Vst::Module>())
	{
		FileExplorer->DirectSelect(VstNode->GetSharedSelf());
	}
}

bool SVersaTilesIde::Refresh()
{
	for (const TPair<uLang::CUTF8String, TSharedRef<FVersaTilesDocument>>& DocPair : DocumentDocs)
	{
		const uLang::CUTF8String& Path = DocPair.Key;
		const TSharedPtr<FVersaTilesDocument> Doc = DocPair.Value; 
		if (Doc.IsValid() && Doc->GetDocumentTab().IsValid())
		{
			bool bIsCheckedOut = SourceControlHelper->IsCheckedOut(Path);
			Doc->GetDocumentTab()->SetTabIcon(bIsCheckedOut ? VplStyle().CheckOutIcon : VplStyle().Blank);
		}
	}

	FileExplorer->RebuildTree();

	return true; 
}

const TSharedRef<ICodeOutliner> SVersaTilesIde::GetFileExplorer() const
{
	return this->FileExplorer;
}

void SVersaTilesIde::Tick(const FGeometry& /*AllottedGeometry*/, const double /*InCurrentTime*/, const float InDeltaTime)
{
	TimeElapsedSinceLastFileEvent += InDeltaTime;
	if (TimeElapsedSinceLastFileEvent > UpdateIntervalInSeconds)
	{
		TimeElapsedSinceLastFileEvent = 0.0f;
#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER && WITH_EDITOR
		if (bEditorLoadingComplete)
		{
			if (ensureMsgf(DirectoryWatcher, TEXT("Could not acquire a handle to the directory watcher!")))
			{
				DirectoryWatcher->Get()->Tick(TimeElapsedSinceLastFileEvent);
			}
		}

		// NOTE: (yiliang.siew) We don't want a refresh to happen on literally every single source control operation callback,
		// so we amalgamate and defer this refresh to the main update loop.
		if (bShouldRegenerateSourceFileProject)
		{
			SourceControlHelper->RefreshSourceControl();
			RegenerateSourceFileProject("");
			bShouldRegenerateSourceFileProject = false;
		}
#endif // VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER && WITH_EDITOR
		if (bShouldRefresh)
		{
			Refresh();
			bShouldRefresh = false;
		}
	}
}

#if WITH_EDITOR
void SVersaTilesIde::NotifyEditorLoadingComplete(const bool bFinished)
{
	bEditorLoadingComplete = bFinished;
}
#endif  // WITH_EDITOR

FOnVerseRebuildRequested& SVersaTilesIde::OnVerseRebuildDelegate()
{
	return Config.VerseRebuild_Delegate;
};

FOnVerseRebuildOnAssetRegistryVerseFileAction& SVersaTilesIde::OnVerseFileActionDelegate()
{
	return Config.VerseFileAction_Delegate;
};

FOnCreateNewVerseScriptTemplate& SVersaTilesIde::OnCreateNewVerseScriptTemplate()
{
	return Config.NewVerseTemplate_Delegate;
};

FOnInvalidateCachedAllVersePackages& SVersaTilesIde::OnInvalidateCachedAllVersePackages()
{
	return Config.InvalidateCachedAllVersePackages_Delegate;
};

TSharedPtr<FVersaTilesDocument> SVersaTilesIde::GetActivatedDocument() const
{
	return this->ActivatedDocument;
};

TArray<uLang::CUTF8StringView> SVersaTilesIde::GetSelectedItemPaths() const
{
	return this->FileExplorer->GetSelectedItemPaths();
}

TSharedPtr<IVplHost> SVersaTilesIde::GetActiveHost() const
{
	return this->ActivatedDocument->GetVplHost();
}

TSharedPtr<SDockTab> SVersaTilesIde::GetVersaTilesTab()
{
	return VPLTab.Pin();
}

void SVersaTilesIde::SetVersaTilesTab(TSharedRef<SDockTab> InTab)
{
	VPLTab = InTab;
}

TSharedPtr<SWidget> SVersaTilesIde::AsWidget()
{
	return AsShared();
}

void SVersaTilesIde::BlockDirectoryWatcher(const bool bBlockDirectoryWatcher)
{
	if (bBlockDirectoryWatcher)
	{
		UnregisterDirectoryWatcherCallbacks();
	}
	else
	{
		RegisterDirectoryWatcherCallbacks();
	}
}

bool SVersaTilesIde::InitIde(const uLang::CUTF8String& ProjectFilePath, const uLang::CUTF8String& Document, const TSharedPtr<SWindow> InConstructUnderWindow)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVersaTilesIde::InitIde);

	ConstructUnderWindow = InConstructUnderWindow;
	
	SourceControlHelper->VersaTilesIde = this; 
	SourceControlHelper->Init(); 
	bShouldRefresh = true; 
	
#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	ISourceControlModule& SCCModule = ISourceControlModule::Get();
	SCCModule.RegisterProviderChanged(FSourceControlProviderChanged::FDelegate::CreateSP(this, &SVersaTilesIde::OnSourceControlProviderChanged));
	SourceControlStateChangedDelegateHandle = SCCModule.GetProvider().RegisterSourceControlStateChanged_Handle(FSourceControlStateChanged::FDelegate::CreateSP(this, &SVersaTilesIde::OnSourceControlStateChanged));
#endif

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
	DirectoryWatcher = &FModuleManager::GetModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher"));
#endif

	if (EnumHasAnyFlags(IdeDisplayType, uLang::EVersaTilesIdeLayout::VerseExplorerOnly))
	{
		UE_LOGF(LogVersaTilesIDE, Log, "Verse Explorer is initializing with Verse Explorer Only");
		FileExplorer = IULangVplModule::Get().MakeCodeOutliner(ActivatedDataSource, nullptr, SourceControlHelper, FOnVerseExplorerSelected::CreateRaw(this, &SVersaTilesIde::OpenWithVSCode), FOnVstNodeRequested(), ECodeOutlinerViewType::FilesAndDirectoriesOnly);
		ChildSlot[
			FileExplorer->AsWidget()
		];

		// Note that we are early exiting here when initializing as just Verse Explorer, all code past this point is for initializing the Visual Verse IDE
		return true;
	}

	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	const bool bFileProvided = !Document.IsEmpty();
	uLang::CUTF8String DocumentFilePath;
	if (bFileProvided)
	{
		if (!FileSystem->DoesFileExist(Document.AsCString()))
		{
			FMessageDialog::Open(
				EAppMsgType::Ok, FText::FromString("The file specified does not exist. Please check and try again."), FText::FromString("File not found"));
			// TODO: (YiLiangSiew) In future this should open the IDE anyway but with an empty document or perhaps no tabs at all.
			// Rather than just an un-editable state.
			return false;
		}
		DocumentFilePath = uLang::FilePathUtils::NormalizePath(Document);
	}

	if (!VPLTab.IsValid())
	{
		VPLTab = SNew(SDockTab).TabRole(ETabRole::MajorTab).AddMetaData(FDriverMetaData::Id(IVersaTilesIde::VisualVerseTabName));
	}

	VPLTabManager = FGlobalTabmanager::Get()->NewTabManager(VPLTab.Pin().ToSharedRef());
	
	// init tab layout
	Layout = FTabManager::NewLayout("VisualVerseTabLayout")
		->AddArea(
#if WITH_EDITOR
			FTabManager::NewPrimaryArea()
#else
			FTabManager::NewArea(1600, 1000)
#endif
			->Split
			(
				FTabManager::NewSplitter()
				->SetOrientation(Orient_Horizontal)
				->Split
				(
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->SetSizeCoefficient(.2f)
					->Split
					(
						FTabManager::NewStack()
						->AddTab("Project Explorer", ETabState::OpenedTab)
						)
					->Split
					(
						FTabManager::NewStack()
						->AddTab("Code Outliner", ETabState::OpenedTab)
					)
				)
				->Split
				(
					FTabManager::NewSplitter()
					->SetOrientation(Orient_Vertical)
					->Split
					(
						FTabManager::NewStack()
						->AddTab("Code Area", ETabState::ClosedTab)
						->AddTab("Splash Page", ETabState::ClosedTab)
					)
					->Split
					(
						FTabManager::NewSplitter()
						->SetOrientation(Orient_Horizontal)
						->SetSizeCoefficient(.35f)
						->Split
						(
							FTabManager::NewStack()
							->AddTab("Error List", ETabState::OpenedTab)
						)
#if SHOW_TREEVIEW
						->Split
						(
							FTabManager::NewStack()
							->SetSizeCoefficient(.35f)
							->AddTab("Tree View", ETabState::OpenedTab)
						)
#endif
					)
				)
			)
		);

	// create & initialize main menu
	FMenuBarBuilder MenuBarBuilder = FMenuBarBuilder(TSharedPtr<FUICommandList>());

	MenuBarBuilder.AddPullDownMenu(
		LOCTEXT("FileLabel", "File"),
		FText::GetEmpty(),
		FNewMenuDelegate::CreateSP(this, &SVersaTilesIde::FillFileMenu, VPLTabManager),
		"File"
	);

	MenuBarBuilder.AddPullDownMenu(
		LOCTEXT("WindowMenuLabel", "Window"),
		FText::GetEmpty(),
		FNewMenuDelegate::CreateSP(this, &SVersaTilesIde::FillWindowMenu, VPLTabManager),
		"Window"
	);
	
	TSharedRef<SWidget> MenuWidget = MenuBarBuilder.MakeWidget();

	// Call backs for tab activation
	FGlobalTabmanager::Get()->OnActiveTabChanged_Subscribe(FOnActiveTabChanged::FDelegate::CreateRaw(this, &SVersaTilesIde::OnActiveTabChanged));
	FGlobalTabmanager::Get()->OnTabForegrounded_Subscribe(FOnActiveTabChanged::FDelegate::CreateRaw(this, &SVersaTilesIde::OnTabForegrounded));

	uLang::SBuildContext BuildContext = {};
	BuildContext._Params._bSemanticAnalysisOnly = true;

	const uLang::CUTF8String NormalizedProjectFilePath = uLang::FilePathUtils::NormalizePath(ProjectFilePath);
	if (!FileSystem->DoesFileExist(NormalizedProjectFilePath.AsCString()))
	{
		UE_LOGF(LogVersaTilesIDE, Warning, "SVersaTilesIde::InitIde() Failed to find project at: %ls", *FULangConversionUtils::ULangStrToFString(NormalizedProjectFilePath));
		if (OnVerseRebuildDelegate().IsBound())
		{
			OnVerseRebuildDelegate().ExecuteIfBound();
		}

		if (!FileSystem->DoesFileExist(NormalizedProjectFilePath.AsCString()))
		{
			UE_LOGF(LogVersaTilesIDE, Error, "SVersaTilesIde::InitIde() Failed to find project at: %ls, even after attempting a build", *FULangConversionUtils::ULangStrToFString(NormalizedProjectFilePath));
			return false;
		}
	}

	ProjectSource = uLang::TSRef<uLang::CSourceFileProject>::New(NormalizedProjectFilePath, FileSystem, BuildContext._Diagnostics);
	RegisterDirectoryWatcherCallbacks(); 

	VPLTabManager->SetAllowWindowMenuBar(true);
	VPLTabManager->SetMenuMultiBox(MenuBarBuilder.GetMultiBox(), MenuWidget);

	DevEnv = IULangVplModule::Get().GetDevEnv();
	checkf(DevEnv, TEXT("Expected the uLangVplModule dev environment to be initialized already "));

	ProgramBuilder = DevEnv->GetBuildManager();
	checkf(ProgramBuilder, TEXT("Expected the development environment to be initinalized already"));

	ProgramBuilder->ResetSemanticProgram();
	ProgramBuilder->BuildProject((*ProjectSource.Get()), BuildContext);

	FVplThemeManager::Get()->InitDefaultThemes();
	//(jcotton) We build the ErrorWidget here (but render it as a widget later) so it is availible for fetching errors during opening-tabs initialization 
	ErrorWidget = IErrorListWidget::CreateNew(
	BuildContext._Diagnostics,
	FOnErrorListWidgetSelected::CreateLambda([&](const uLang::CUTF8String& Path, const Verse::Vst::TNodePtr<Verse::Vst::Node> VstNodePtr)
		{
			if (Path.IsEmpty())
			{
				return;
			}
	
			uLang::TSRef<uLang::ISourceSnippet>* SourceSnippet = SnippetMap.Find(Path);
			if (SourceSnippet && SourceSnippet->IsValid())
			{
				CreateOrOpenTab(*SourceSnippet);
			}
	
			const TSharedRef<FVersaTilesDocument> *Document = DocumentDocs.Find(Path);
			if (Document && (*Document).Get().GetDocumentTab().IsValid())
			{
				(*Document).Get().GetDocumentTab()->ActivateInParent(ETabActivationCause::SetDirectly);
			}
	
			if (VstNodePtr.IsValid())
			{
				if (Document && (*Document).Get().GetVplHost().IsValid())
				{
					(*Document).Get().GetVplHost()->RequestNav(VstNodePtr);
				}
			}
		})
	,
	1.0f);

	int NumSnippetsOpened = 0;
	for (uLang::CSourceProject::SPackage Package : ProjectSource->_Packages)
	{
		Package._Package->_RootModule->VisitAll([this, &FileSystem](const uLang::CSourceModule& Module)
			{
				for (uLang::TSRef<uLang::ISourceSnippet> Snippet : Module._SourceSnippets)
				{
					FString SnippetPath = FULangConversionUtils::ULangStrToFString(Snippet->GetPath());
					if (!FileSystem->DoesFileExist(Snippet->GetPath().AsCString()))
					{
						continue;
					}
					SnippetMap.Add(Snippet->GetPath(), Snippet);
				}

				return true;
			});
	}

	if (bFileProvided)
	{
		const uLang::TSRef<uLang::ISourceSnippet>& SnippetFound = SnippetMap[DocumentFilePath];
		if (SnippetFound.IsValid())
		{
			CreateOrOpenTab(SnippetFound);
			++NumSnippetsOpened;
		}
	}
	else
	{
		// TODO: (YiLiangSiew) This should be user-configurable and/or determined by the actual title bar width.
		if (!EnumHasAnyFlags(IdeDisplayType, uLang::EVersaTilesIdeLayout::VerseExplorerOnly))
		{
			constexpr int32_t MaxTabsToOpenInitially = 5;
			for (auto SnippetMapIterator = SnippetMap.CreateConstIterator();
				 SnippetMapIterator && NumSnippetsOpened < MaxTabsToOpenInitially; ++SnippetMapIterator)
			{
				const uLang::CUTF8String SnippetFilePath = uLang::FilePathUtils::NormalizePath(SnippetMapIterator.Key());
				TSharedPtr<SDockTab> NewTab = CreateOrOpenTab(SnippetMapIterator.Value());
				if (NewTab.IsValid())
				{
					++NumSnippetsOpened;
				}
			}			
		}
	}
	
	if (SnippetMap.Num() == 0 || NumSnippetsOpened == 0)
	{
		UE_LOGF(LogVersaTilesIDE, Log, "Verse Explorer is initializing with Visual Verse Enabled");
		RegisterTabSpawners();

#if WITH_EDITOR
		ChildSlot
		[
			VPLTabManager->RestoreFrom(Layout.ToSharedRef(), ConstructUnderWindow.IsValid() ? ConstructUnderWindow.Pin() : TSharedPtr<SWindow>()).ToSharedRef()
		];
#endif // WITH_EDITOR
		VPLTabManager->TryInvokeTab(FName("Splash Page"));		
	}

	return true;
}

void SVersaTilesIde::FillWindowMenu(FMenuBuilder& MenuBuilder, const TSharedPtr<FTabManager> TabManager)
{
	if (!TabManager.IsValid())
	{
		return;
	}

#if !WITH_EDITOR
	FGlobalTabmanager::Get()->PopulateTabSpawnerMenu(MenuBuilder, WorkspaceMenu::GetMenuStructure().GetStructureRoot());
#endif //!WITH_EDITOR

	TabManager->PopulateLocalTabSpawnerMenu(MenuBuilder);
}

void SVersaTilesIde::FillFileMenu(FMenuBuilder& MenuBuilder, const TSharedPtr<FTabManager> TabManager)
{
	const uLang::CUTF8String CleanFileName = uLang::FilePathUtils::GetFileName(ActivatedDataSource->GetPath());
	const FText ErrorText = FText::Format(NSLOCTEXT("FileName", "FileName", "{0}"), FText::FromString(FULangConversionUtils::ULangStrToFString(CleanFileName)));
	MenuBuilder.BeginSection("File", ErrorText);
	MenuBuilder.AddMenuEntry(
		LOCTEXT("VisualVerseCreateFile", "Create Verse File at Location"),
		FText::GetEmpty(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateSP(this, &SVersaTilesIde::CreateNewVerseFileInCurrentDirectory)
		));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("VisualVerseSaveFile", "Save File"),
		FText::GetEmpty(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateSP(this, &SVersaTilesIde::Save)
		));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("VisualVerseLoadFile", "Load File"),
		FText::GetEmpty(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateSP(this, &SVersaTilesIde::Reload)
		));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("VisualVerseSaveAll", "Save All - unimplemented"),
		FText::GetEmpty(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateSP(this, &SVersaTilesIde::Reload)
		));

	const uLang::CUTF8String& Path = ActivatedDataSource->GetPath();
	AddMenuItemsForFilePathCallback(MenuBuilder, Path);
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("VisualVerseFileSourceControl", LOCTEXT("Revision Control", "Revision Control"));

	SourceControlHelper->AddSourceControlOptionsToMenu(MenuBuilder, Path);

	MenuBuilder.EndSection();

	return;
}

void SVersaTilesIde::RegisterTabSpawners()
{
	TSharedRef<FWorkspaceItem> AppMenuGroup = VPLTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("VisualVerseComposerMenuGroupName", "Visual Verse"));

	VPLTabManager->SetAllowWindowMenuBar(true);

	VPLTabManager->RegisterTabSpawner("Tree View", FOnSpawnTab::CreateRaw(this, &SVersaTilesIde::CreateTreeViewTab, FName("Tree View")))
		.SetDisplayName(NSLOCTEXT("Tree View", "Tree View", "Tree View"))
		.SetGroup(AppMenuGroup);

	VPLTabManager->RegisterTabSpawner("Error List", FOnSpawnTab::CreateRaw(this, &SVersaTilesIde::CreateErrorListTab, FName("Error List")))
		.SetDisplayName(NSLOCTEXT("Errors", "Errors", "Errors"))
		.SetGroup(AppMenuGroup);

	VPLTabManager->RegisterTabSpawner("Code Outliner", FOnSpawnTab::CreateRaw(this, &SVersaTilesIde::CreateCodeOutlinerTab, FName("Code Outliner")))
		.SetDisplayName(NSLOCTEXT("Code Outliner", "Code Outliner", "Code Outliner"))
		.SetGroup(AppMenuGroup);

	VPLTabManager->RegisterTabSpawner("Project Explorer", FOnSpawnTab::CreateRaw(this, &SVersaTilesIde::CreateFileExplorerTab, FName("Project Explorer")))
		.SetDisplayName(NSLOCTEXT("Project Explorer", "Project Explorer", "Project Explorer"))
		.SetGroup(AppMenuGroup);

	VPLTabManager->RegisterTabSpawner("Splash Page", FOnSpawnTab::CreateRaw(this, &SVersaTilesIde::CreateSplashPage, FName("Welcome!")))
		.SetDisplayName(NSLOCTEXT("Splash Page", "Splash PageSplash Page", "Splash Page"))
		.SetGroup(AppMenuGroup);
}

#undef LOCTEXT_NAMESPACE
