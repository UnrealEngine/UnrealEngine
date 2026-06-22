// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "EditorSubsystem.h"
#include "EditorSysConfigIssue.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"

#include "EditorSysConfigAssistantSubsystem.generated.h"

#define UE_API EDITORSYSCONFIGASSISTANT_API

class IModularFeature;
class SNotificationItem;

UCLASS(MinimalAPI)
class UEditorSysConfigAssistantSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;

	/** Can be called on any thread */
	UE_API void AddIssue(const FEditorSysConfigIssue& Issue);
	/** Can be called on any thread */
	UE_API TArray<TSharedPtr<FEditorSysConfigIssue>> GetIssues();

	/** Must be called on the game thread */
	UE_API void ApplySysConfigChanges(TArrayView<const TSharedPtr<FEditorSysConfigIssue>> Issues);

	/**
	 * Dismiss an issue without applying any remediation. The issue is removed from the active
	 * list for the rest of this session and is NOT immediately rechecked. Use for the
	 * session Ignore button on the issue row. Must be called on the game thread.
	 */
	UE_API void IgnoreIssueForSession(const TSharedPtr<FEditorSysConfigIssue>& Issue);

	/**
	 * Permanently dismiss an issue: removes it from the active list and persists the feature's
	 * version GUID to GEditorSettingsIni so the issue is suppressed in future editor sessions
	 * on this machine. If the feature later bumps its GetVersion(), the suppression no longer
	 * matches and the issue can return. Must be called on the game thread.
	 */
	UE_API void IgnoreIssueForever(const TSharedPtr<FEditorSysConfigIssue>& Issue);

	/** Must be called on the game thread */
	UE_API void DismissSystemConfigNotification();

private:
	UE_API void HandleModularFeatureRegistered(const FName& InFeatureName, IModularFeature* InFeature);
	UE_API void HandleModularFeatureUnregistered(const FName& InFeatureName, IModularFeature* InFeature);

	UE_API void HandleAssistantInitializationEvent();

	/** Reads the persisted "ignore forever" feature-version GUIDs from GEditorSettingsIni. */
	UE_API void LoadIgnoredFeatureVersions();

	/** Writes the current set of persisted "ignore forever" feature-version GUIDs to GEditorSettingsIni. */
	UE_API void SaveIgnoredFeatureVersions();

	/** Must be called on the game thread */
	static UE_API void NotifySystemConfigIssues();

	/** Must be called on the game thread */
	UE_API void NotifyRestart(bool bApplicationOnly);

	UE_API void OnApplicationRestartClicked();
	UE_API void OnSystemRestartClicked();
	UE_API void OnRestartDismissClicked();

	FRWLock IssuesLock;
	TArray<TSharedPtr<FEditorSysConfigIssue>> Issues;

	/** Feature-version GUIDs the user has chosen to suppress permanently on this machine. Guarded by IssuesLock. */
	TSet<FGuid> PermanentlyIgnoredVersions;

	TSharedPtr<SNotificationItem> IssueNotificationItem;
	TWeakPtr<SNotificationItem> RestartNotificationItem;
};

#undef UE_API
