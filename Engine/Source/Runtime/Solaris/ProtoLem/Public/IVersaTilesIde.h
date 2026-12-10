// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/DelegateCombinations.h"
#include "IVplHost.h"

// Forward declarations
class FVersaTilesDocument;
class SWindow;
class SDockTab;
class ICodeOutliner;

enum class EVerseFileAction : uint8
{
	Added,
	Removed
};

struct FVerseFileEvent
{
	FName FileName;
	EVerseFileAction EventType;
};

DECLARE_DELEGATE(FOnVerseRebuildRequested);
DECLARE_DELEGATE_TwoParams(FOnVerseRebuildOnAssetRegistryVerseFileAction, const FString&, const EVerseFileAction);
DECLARE_DELEGATE_TwoParams(FOnCreateNewVerseScriptTemplate, FString&, FString&);
DECLARE_DELEGATE(FOnInvalidateCachedAllVersePackages);

struct FVisualVerseBuildDelegates
{
	FVisualVerseBuildDelegates() :
			VerseRebuild_Delegate(FOnVerseRebuildRequested()),
			VerseFileAction_Delegate(FOnVerseRebuildOnAssetRegistryVerseFileAction()),
			NewVerseTemplate_Delegate(FOnCreateNewVerseScriptTemplate()),
			InvalidateCachedAllVersePackages_Delegate(FOnInvalidateCachedAllVersePackages())
	{
	}

	FOnVerseRebuildRequested VerseRebuild_Delegate;
	FOnVerseRebuildOnAssetRegistryVerseFileAction VerseFileAction_Delegate;
	FOnCreateNewVerseScriptTemplate NewVerseTemplate_Delegate;
	FOnInvalidateCachedAllVersePackages InvalidateCachedAllVersePackages_Delegate;
};

namespace uLang
{
	enum class EVersaTilesIdeLayout : uint32
	{
		AllEnabled = 1 << 0,
		VerseExplorerOnly = 1 << 1,
		// TODO: implement the following:
		// EditorEnabled = 1 << 1,
		// ProjectExplorerEnabled = 1 << 2,
		// CodeOutlinerEnabled = 1 << 3,
		// VSTOutlinerEnabled = 1 << 4,
		// DebugTickerEnabled = 1 << 5,
		// Future things go here. Such as DebuggerEnabled, Prof_ilerEnabled, etc.
	};
	ENUM_CLASS_FLAGS(EVersaTilesIdeLayout);
}

class IVersaTilesIde
{
public:

	/// Identifier used for the major tab of Visual Verse in the editor. This should be a unique name.
	inline static const FName VisualVerseTabName = FName(TEXT("VisualVerseTab"));
	inline static const FName VisualVerseEditorTabName = FName(TEXT("VisualVerseEditorTab"));
	inline static const FName VisualVerseCodeOutlinerName = FName(TEXT("VisualVerseCodeOutliner"));
	inline static const FName VisualVerseIDEName = FName(TEXT("VisualVerseIDE"));
	inline static const FName VisualVerseCodeOutlinerSearchBoxName = FName(TEXT("VisualVerseCodeOutlinerSearchBox"));
	inline static const FName VerseExplorerTabName = FName(TEXT("VerseExplorerTab"));
	
	/// This delegate is provided for the Solaris module to be triggered by when
	/// the corresponding event is requested in Visual Verse.  This is because
	/// the Solaris editor contains the necessary functionality to find the
	/// correct VS code workspace only within UEFN with the Solaris plugin
	/// loaded, not in Visual Verse alone.		
	DECLARE_DELEGATE_ThreeParams(FOnOpenWithVSCodeRequested, const FString&, const int32_t, const int32_t);
	FOnOpenWithVSCodeRequested OnOpenWithVSCodeRequested;

	virtual ~IVersaTilesIde() = default;

	virtual bool InitIde(const uLang::CUTF8String& ProjectFilePath, const uLang::CUTF8String& Documents, const TSharedPtr<SWindow> ConstructUnderWindow = nullptr) = 0;
	virtual bool CreateOrBringForwardDocument(const uLang::CUTF8String& Path) = 0;

	/*
	* Provides Visual Verse with the working directories for the current project 
	* @param ProjectFilePath	Path to vProject File
	* @param ProjectContentDirs	Path to directories where user scripts are to be edited/added
	*/
	virtual bool UpdateProjectSourcePath(const uLang::CUTF8String& ProjectFilePath, TArray<uLang::CUTF8String> ProjectContentDirs) = 0;

	/// Generate a new source file project, when passed no parameters, will refresh the currently loaded project 
	virtual bool RegenerateSourceFileProject(const uLang::CUTF8String& OptionalNewProject) = 0;

	virtual void SetVersaTilesTab(TSharedRef<SDockTab> InTab) = 0;
	virtual TSharedPtr<SDockTab> GetVersaTilesTab() = 0;
	virtual TSharedPtr<FVersaTilesDocument> GetActivatedDocument() const = 0;
	virtual TArray<uLang::CUTF8StringView> GetSelectedItemPaths() const = 0;
	virtual TSharedPtr<IVplHost> GetActiveHost() const = 0;
	virtual const TSharedRef<ICodeOutliner> GetFileExplorer() const = 0;

	virtual TSharedPtr<SWidget> AsWidget() = 0;
	virtual bool IsInitialized() = 0;

	virtual FOnVerseRebuildRequested& OnVerseRebuildDelegate() = 0;
	virtual FOnVerseRebuildOnAssetRegistryVerseFileAction& OnVerseFileActionDelegate() = 0;
	virtual FOnCreateNewVerseScriptTemplate& OnCreateNewVerseScriptTemplate() = 0;
	virtual FOnInvalidateCachedAllVersePackages& OnInvalidateCachedAllVersePackages() = 0;

#if WITH_EDITOR
	virtual void NotifyEditorLoadingComplete(const bool bFinished) = 0;
#endif
};
