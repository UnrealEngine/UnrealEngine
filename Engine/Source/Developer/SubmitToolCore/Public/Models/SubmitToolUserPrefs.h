// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "Logging/SubmitToolLog.h"
#include "Models/SubmitToolUserPrefsRegistry.h"
#include "SubmitToolUserPrefs.generated.h"

/** A remembered yes/no choice; Unset until the user makes one, so the config default still applies. */
UENUM()
enum class ESubmitToolPrefChoice : uint8
{
	Unset,
	Off,
	On
};

/** Every UPROPERTY is listed in the Settings window; SUBMITTOOL_USERPREF_INFO sets its category and description, AdvancedDisplay hides it. */
USTRUCT()
struct FSubmitToolUserPrefs
{
	GENERATED_BODY()

	UPROPERTY(AdvancedDisplay)
	TMap<FString, FString> ValidatorOptions;
	SUBMITTOOL_USERPREF_INFO(ValidatorOptions, "Validators", "Last option chosen for each validator that offers a choice, such as the UBT platform or configuration.");
	
	UPROPERTY()
	bool bCloseOnSubmit = true;
	SUBMITTOOL_USERPREF_INFO(bCloseOnSubmit, "Submit", "Close SubmitTool after the changelist is submitted.");

	UPROPERTY()
	bool bOpenJiraOnSubmit = true;
	SUBMITTOOL_USERPREF_INFO(bOpenJiraOnSubmit, "Submit", "Open the Jira issues from the #jira tag in the browser after submitting.");

	UPROPERTY()
	bool bOpenRobomergeTrackCL = false;
	SUBMITTOOL_USERPREF_INFO(bOpenRobomergeTrackCL, "Submit", "Open the Robomerge track page for the changelist after submitting.");

	UPROPERTY()
	bool bOpenChangeRequestAfterPush = true;
	SUBMITTOOL_USERPREF_INFO(bOpenChangeRequestAfterPush, "Submit", "Lore: open the change request in the browser after a push, or after creating or updating it, when the branch has one.");
	
	UPROPERTY(AdvancedDisplay)
	bool bExpandFilesInCL = false;
	SUBMITTOOL_USERPREF_INFO(bExpandFilesInCL, "Layout", "Whether the changelist file list is expanded.");
	
	UPROPERTY(AdvancedDisplay)
	bool bWindowMaximized = false;
	SUBMITTOOL_USERPREF_INFO(bWindowMaximized, "Layout", "Whether the main window was maximized when it was last closed.");

	UPROPERTY()
	bool bAutoUpdatePreflight = false;
	SUBMITTOOL_USERPREF_INFO(bAutoUpdatePreflight, "Preflight", "Update the #preflight tag with the latest preflight for this changelist without asking.");
	
	UPROPERTY()
	bool bAutoStompShelf = false;
	SUBMITTOOL_USERPREF_INFO(bAutoStompShelf, "Submit", "Shelve without asking: re-shelve when the shelf does not match the local files, and let headless runs create the shelf. Set from the command line by -always-shelve.");

	UPROPERTY(AdvancedDisplay)
	FVector2D WindowPosition = FVector2D();
	SUBMITTOOL_USERPREF_INFO(WindowPosition, "Layout", "Position of the main window when it was last closed.");

	UPROPERTY(AdvancedDisplay)
	FVector2D WindowSize = FVector2D();
	SUBMITTOOL_USERPREF_INFO(WindowSize, "Layout", "Size of the main window when it was last closed.");
	
	UPROPERTY(AdvancedDisplay)
	float TagSectionSize = FLT_MAX;
	SUBMITTOOL_USERPREF_INFO(TagSectionSize, "Layout", "Splitter size of the tags section.");

	UPROPERTY(AdvancedDisplay)
	float P4SectionSize = 34;
	SUBMITTOOL_USERPREF_INFO(P4SectionSize, "Layout", "Splitter size of the changelist section.");
	
	UPROPERTY(AdvancedDisplay)
	float ValidatorSectionSize = 22;
	SUBMITTOOL_USERPREF_INFO(ValidatorSectionSize, "Layout", "Splitter size of the validators section.");
	
	UPROPERTY(AdvancedDisplay)
	float LogSectionSize = 46;
	SUBMITTOOL_USERPREF_INFO(LogSectionSize, "Layout", "Splitter size of the log section.");

	UPROPERTY(AdvancedDisplay)
	TMap<FName, bool> UISectionExpandState =
	{};
	SUBMITTOOL_USERPREF_INFO(UISectionExpandState, "Layout", "Expanded state of each validator group.");

	UPROPERTY()
	bool bAutoUpdate = true;
	SUBMITTOOL_USERPREF_INFO(bAutoUpdate, "Application", "Install new SubmitTool versions automatically on startup. Takes effect on the next launch.");

	UPROPERTY()
	bool bReuseOpenReview = true;
	SUBMITTOOL_USERPREF_INFO(bReuseOpenReview, "Application", "When SubmitTool is launched for a changelist that already has a SubmitTool window open, bring that window to the front instead of opening a second one. Windows only. Takes effect on the next launch.");

	UPROPERTY()
	bool bAppendAtForP4Users = true;
	SUBMITTOOL_USERPREF_INFO(bAppendAtForP4Users, "Description", "Prefix users picked from the user selector with @ so Perforce notifies them of the review.");

	UPROPERTY()
	bool bAppendAtForP4Groups = true;
	SUBMITTOOL_USERPREF_INFO(bAppendAtForP4Groups, "Description", "Prefix groups picked from the group selector with @ so Perforce notifies them of the review.");

	UPROPERTY()
	bool bUseMonospaceDescriptionFont = false;
	SUBMITTOOL_USERPREF_INFO(bUseMonospaceDescriptionFont, "Description", "Use a monospace font for the changelist description.");

	UPROPERTY()
	bool bAutoSortValidatorsByStatus = true;
	SUBMITTOOL_USERPREF_INFO(bAutoSortValidatorsByStatus, "Validators", "Sort validators by their current status.");

	UPROPERTY(AdvancedDisplay)
	ESubmitToolPrefChoice LoreCreateReviewOnSubmit = ESubmitToolPrefChoice::Unset;
	SUBMITTOOL_USERPREF_INFO(LoreCreateReviewOnSubmit, "Submit", "Lore: whether the last chosen commit option created the change request. Unset follows the configuration.");

	UPROPERTY(AdvancedDisplay)
	ESubmitToolPrefChoice LorePushOnSubmit = ESubmitToolPrefChoice::Unset;
	SUBMITTOOL_USERPREF_INFO(LorePushOnSubmit, "Submit", "Lore: whether the last chosen commit option pushed. Unset pushes.");

	virtual ~FSubmitToolUserPrefs();

	static FSubmitToolUserPrefs* Get()
	{
		if(Instance == nullptr)
		{
			UE_LOGF(LogSubmitTool, Error, "SubmitToolUserPrefs is not valid");
		}

		return Instance;
	}

	/** Get() without the error log, for code that also runs before the prefs are loaded. */
	static FSubmitToolUserPrefs* GetIfInitialized() { return Instance; }

	static TUniquePtr<FSubmitToolUserPrefs> Initialize(const FString& InFilePath);

	/** Writes the live instance to disk. */
	static void Save();

	/** Destroys InPrefs without writing it to disk, for a process that exits before the user could change anything; another instance may have saved newer prefs since InPrefs was loaded. */
	static void DiscardWithoutSaving(TUniquePtr<FSubmitToolUserPrefs> InPrefs);

	private:
	static void AddPropertyRedirects();

	static FString FilePath;
	static FSubmitToolUserPrefs* Instance;
};
