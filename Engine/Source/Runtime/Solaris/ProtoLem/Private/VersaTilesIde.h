// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SVplHost.h"
#include "Framework/Docking/TabManager.h"
#include "ErrorListWidget.h"
#include "VersaTilesDocument.h"
#include "uLang/SourceProject/SourceFileProject.h"
#include "uLang/Common/Text/UTF8String.h"
#include "IVersaTilesIde.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

#define VISUAL_VERSE_ENABLE_SOURCE_CONTROL WITH_EDITOR
#define VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER WITH_EDITOR && (PLATFORM_WINDOWS || PLATFORM_MAC)

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL 
#include "ISourceControlModule.h"
#endif

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
// TODO: for linux we cannot use directory watcher becuase its not redistributable 
// and fornite server on linux is built without the editor 
#include "IDirectoryWatcher.h"
#endif

class FWorkspaceItem;
struct FFocusEvent;
class FWidgetPath;
class IVstTreeView;
class ICodeOutliner;
class ISolIdeDataSource;
class SDockTab;
class VerseAssist;
class SVersaTilesIde;
class FDirectoryWatcherModule;
struct FVisualVerseBuildDelegates;

enum class SVersaTilesIdeCloseAllChoice : uint8_t
{
	PromptAlways,
	SaveAll,
	NoSaveAll,
};

// TODO: (YiLiangSiew) Split out source control and purely filesystem-related operations, and remove this
// from being a "smart" object to just pure free functions.
class FVersaTileSourceControlHelpers final : public TSharedFromThis<FVersaTileSourceControlHelpers>
{
public:
	void Init();
	bool IsCheckedOut(const uLang::CUTF8String& Path);
	void AddSourceControlRefreshOptionToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path, bool bShowNewFile = true);
	void AddSourceControlOptionsToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path, bool bShowNewFile = true);
	void AddFileExplorerOptionsToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path);
	void AddOpenWithDefaultEditorToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path);
	void AddCreateFileToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path);
	void AddNewVerseFileToProjectToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path);
	void AddCreateModuleToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path);
	void AddRemoveDirectoryToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path);
	void AddFileOperationsToMenu(FBaseMenuBuilder& MenuBuilder, const uLang::CUTF8String& Path);
	
	bool AttemptToMarkFilesForAdd(const TArray<FString> FilesToMarkForAdd);
	bool AttemptToMarkFilesForDelete(const TArray<FString>& FilesToMarkForDelete);
	bool AttemptToCopyFiles(const TArray<FString>& OriginalFilePaths, const TArray<FString>& NewFilePaths);

	SVersaTilesIde* VersaTilesIde;
	TArray<FString> CheckedOutFiles;

	FDelegateHandle SourceControlStateChangedDelegateHandle;

#if WITH_EDITOR
	void OnSourceControlProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider);
#endif
	void OnSourceControlStateChanged() { RefreshSourceControlFromCache(); };
	void RefreshSourceControl();
	bool RefreshSourceControlFromCache();

	/**
	 * This callback is executed when the end-user chooses "Open with VS Code" from a context menu.
	 *
	 * @param Path 	The fully-qualified filename to the `.verse` snippet.
	 */
	void OpenWithVSCodeCallback(const uLang::CUTF8String Path);
	bool RenameFile(const uLang::CUTF8StringView& OldFilePath, const uLang::CUTF8StringView& NewFilePath);
	bool RenameFolder(const uLang::CUTF8StringView& OldFolderPath, const uLang::CUTF8StringView& NewFolderPath);

private:
	// TODO (stanley.hayes): CUTF8Strings here should all be CUTF8StringView
	void CreateNewFileAndRefreshProjectCallback(const uLang::CUTF8String Path);
	void CreateNewFile(const uLang::CUTF8String Path);
	void CreateNewModule(const uLang::CUTF8String Path);
	void MarkFilesForDeleteCallback(const TArray<FString> FilesToMarkForDelete, const bool bPromptUser);
	void MarkFilesForAddCallback(const TArray<FString> FilesToMarkForAdd);
	void Delete(const uLang::CUTF8String Path);
	void DeleteDirectory(const uLang::CUTF8String Path);
	void MakeWriteable(const uLang::CUTF8String Path);
	void CheckOut(const uLang::CUTF8String Path);
	void Revert( const uLang::CUTF8String Path);
	void Diff(const uLang::CUTF8String Path);
	void ConfigureSourceControl();
	void OpenInDefaultEditor(const uLang::CUTF8String Path);
	void CopyPathToClipboard(const uLang::CUTF8String Path);
	void OpenFolder(const uLang::CUTF8String Path);
};

class SVersaTilesIde final: public IVersaTilesIde, public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SVersaTilesIde) : _ConstructUnderWindow() {}
	// TODO: (stanley.hayes) It will be much cleaner to use a Config Struct for initialization
	SLATE_ARGUMENT(TSharedPtr<SWindow>, ConstructUnderWindow)
	SLATE_END_ARGS()

	SVersaTilesIde();
	virtual ~SVersaTilesIde();
	virtual bool InitIde(const uLang::CUTF8String& ProjectFilePath, const uLang::CUTF8String& Documents, const TSharedPtr<SWindow> ConstructUnderWindow = nullptr) override;
	virtual bool CreateOrBringForwardDocument(const uLang::CUTF8String& Path) override;
	virtual bool UpdateProjectSourcePath(const uLang::CUTF8String& VerseProjectPath, TArray<uLang::CUTF8String> ProjectContentDirs) override;
	virtual bool IsInitialized() override;
	virtual bool RegenerateSourceFileProject(const uLang::CUTF8String& OptionalNewProject) override;

	virtual FOnVerseRebuildRequested& OnVerseRebuildDelegate() override;
	virtual FOnVerseRebuildOnAssetRegistryVerseFileAction& OnVerseFileActionDelegate() override;
	virtual FOnCreateNewVerseScriptTemplate& OnCreateNewVerseScriptTemplate() override;
	virtual FOnInvalidateCachedAllVersePackages& OnInvalidateCachedAllVersePackages() override;
	virtual TSharedPtr<FVersaTilesDocument> GetActivatedDocument() const override;
	virtual TArray<uLang::CUTF8StringView> GetSelectedItemPaths() const override;
	virtual TSharedPtr<IVplHost> GetActiveHost() const override;
	virtual const TSharedRef<ICodeOutliner> GetFileExplorer() const override;
	virtual TSharedPtr<SDockTab> GetVersaTilesTab() override;
	virtual void SetVersaTilesTab(TSharedRef<SDockTab> InTab) override;
	virtual TSharedPtr<SWidget> AsWidget() override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
#if WITH_EDITOR
	virtual void NotifyEditorLoadingComplete(const bool bFinished) override;
#endif // WITH_EDITOR

	void BlockDirectoryWatcher(const bool bBlockDirectoryWatcher);

	TWeakPtr<SWindow> ConstructUnderWindow;
	FVisualVerseBuildDelegates Config;

	//TODO stanley.hayes All these arguments should be within their own Config Struct 
	void Construct(const FArguments& InArgs, const uLang::CUTF8String& ProjectFilePath, const uLang::CUTF8String& Documents,
		const uLang::EVersaTilesIdeLayout InDisplayType, const TSharedRef<SDockTab>& ConstructUnderMajorTab, const FVisualVerseBuildDelegates& InConfig)
	{
		this->VPLTab = ConstructUnderMajorTab;
		this->InitialFile = Documents;
		this->IdeDisplayType = InDisplayType;
		this->Config = InConfig;
		this->_IsInitialized = InitIde(ProjectFilePath, Documents, InArgs._ConstructUnderWindow);
	};

#if WITH_EDITOR
	void OnSourceControlProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider);
#endif
	void OnSourceControlStateChanged();
	bool Refresh();

	FDelegateHandle SourceControlStateChangedDelegateHandle;
	TSharedRef<FVersaTileSourceControlHelpers> SourceControlHelper; 

protected:
	void FillWindowMenu(FMenuBuilder& MenuBuilder, const TSharedPtr<FTabManager> TabManager);
	void FillFileMenu(FMenuBuilder& MenuBuilder, const TSharedPtr<FTabManager> TabManager);

private:
	TSharedRef<SDockTab> CreateTreeViewTab(const FSpawnTabArgs& Args, FName TabIdentifier);
	TSharedRef<SDockTab> CreateErrorListTab(const FSpawnTabArgs& Args, FName TabIdentifier);
	TSharedRef<SDockTab> CreateCodeOutlinerTab(const FSpawnTabArgs& Args, FName TabIdentifier);
	TSharedRef<SDockTab> CreateFileExplorerTab(const FSpawnTabArgs& Args, FName TabIdentifier);
	TSharedRef<SDockTab> CreateSplashPage(const FSpawnTabArgs& Args, FName TabIdentifier);

	void DisplayErrors(const uLang::TSRef<uLang::CDiagnostics>& Diagnostics);
	
	void RegisterTabSpawners();
	bool RefreshCurrentTab();
	bool RefreshCurrentTab_Deprecated();
	bool RefreshProjectSource(const uLang::CUTF8StringView& PathToOpen);
	void RefreshCurrentTabDelegate();

	void OnActiveTabChanged(TSharedPtr<SDockTab> PreviouslyActive, TSharedPtr<SDockTab> NewlyActivated);
	void OnTabForegrounded(TSharedPtr<SDockTab> PreviouslyActive, TSharedPtr<SDockTab> NewlyActivated);

	// if FileToRefresh is empty, refresh the current selected tab
	FReply ReloadFile(const uLang::CUTF8String FileToRefresh);
	FReply ReloadFile() { return ReloadFile(""); }
	FReply SaveFile();
	FReply BuildFile();
	FReply LoadAndBuildFile();

	void GoToDefinition(const uLang::VerseAssist::SDefinition& Definition);
private:
	void Save() { SaveFile(); }
	void Build() { BuildFile(); }
	void LoadAndBuild() { LoadAndBuildFile(); }

	bool RegisterDirectoryWatcherCallbacks();
	bool UnregisterDirectoryWatcherCallbacks();

	TSharedPtr<SDockTab> CreateOrOpenTab(const uLang::TSRef<uLang::ISourceSnippet>& ForSnippet);
	void AddMenuItemsForFilePathCallback(FMenuBuilder& MenuBuilder, const uLang::CUTF8String Path);

public:
	void Reload() { ReloadFile(); }
	void OpenInDefaultEditor(const uLang::CUTF8String Path);
	void CopyPathToClipboard(const uLang::CUTF8String Path);
	void OpenFolder(const uLang::CUTF8String Path);
	void CheckOut(const FString& Path);
	void Delete(const FString& Path);
	void MakeWriteable(const uLang::CUTF8String& Path);
	void Revert(const FString& Path);
	void Diff(const FString& Path);
	void ConfigureSourceControl();
	bool CreateNewVerseFile(const uLang::CUTF8StringView& Path, uLang::CUTF8String& OutFilePathCreated);
	void CreateNewVerseFileInCurrentDirectory();

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
	TMap<FString, FDelegateHandle>& AccessDirectoryChangedHandles();
	bool WatchProjectDirectory(const uLang::CUTF8String& DirToWatch);
	void OnPackageSubfolderChangeRead(const TArray<FFileChangeData>& InChanges);
	void OnPackageFolderChangeRead(const TArray<FFileChangeData>& InChanges);
	FDirectoryWatcherModule* DirectoryWatcher;
#endif

	void OpenWithVSCode(const uLang::CUTF8StringView& InPath);

private:
	TSharedPtr<IVstTreeView> TreeView;
	TSharedPtr<ISolIdeDataSource> ActivatedDataSource;
	TSharedPtr<FVersaTilesDocument> ActivatedDocument;
	TSharedPtr<ICodeOutliner> CodeOutliner;
	TSharedRef<ICodeOutliner> FileExplorer;
	TSharedPtr<IErrorListWidget> ErrorWidget;

	TSharedPtr<ISolarisIde> DevEnv;
	uLang::TSPtr<uLang::CProgramBuildManager> ProgramBuilder;
	TSharedPtr<FTabManager> VPLTabManager;

	TMap<uLang::CUTF8String, TSharedRef<FVersaTilesDocument>> DocumentDocs;
	TMap<uLang::CUTF8String, uLang::TSRef<uLang::ISourceSnippet>> SnippetMap;
	TMap<TWeakPtr<SDockTab>, TSharedPtr<FVersaTilesDocument>> DocumentTabsWidgets;
	TArray<TWeakPtr<SDockTab>> Tabs;

	TSharedPtr<FTabManager::FLayout> Layout;

	uLang::TSPtr<uLang::CSourceFileProject> ProjectSource;
	TWeakPtr<SDockTab> VPLTab;

	uLang::CUTF8String InitialFile;
	uLang::EVersaTilesIdeLayout IdeDisplayType;

#if VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
	TMap<FString, FDelegateHandle> DirectoryChangedHandles;
	TArray<FString> FilesSaved;
#endif // VISUAL_VERSE_ENABLE_DIRECTORY_WATCHER
	float UpdateIntervalInSeconds;
	float TimeElapsedSinceLastFileEvent;

	SVersaTilesIdeCloseAllChoice CloseAllChoice;
	bool _IsInitialized;
	bool bEditorLoadingComplete;
	bool bShouldRefresh;
	bool bShouldRegenerateSourceFileProject;
};

