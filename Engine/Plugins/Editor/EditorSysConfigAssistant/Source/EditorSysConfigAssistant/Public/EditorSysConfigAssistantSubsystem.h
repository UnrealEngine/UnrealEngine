// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "EditorSubsystem.h"
#include "EditorSysConfigFeature.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"

#include "EditorSysConfigAssistantSubsystem.generated.h"

#define UE_API EDITORSYSCONFIGASSISTANT_API

class IModularFeature;
class SNotificationItem;
class SWidget;

UCLASS(MinimalAPI)
class UEditorSysConfigAssistantSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;

	/**
	* Resolves the feature with this version GUID and applies its remediation when its current status is fixable,
	* then re-runs its check unless the fix needs a manual step or a restart.
	 */
	UE_API void ApplySysConfigChange(const FGuid& FeatureVersion);
	/** Applies every registered feature's remediation whose current status is fixable. */
	UE_API void ApplyAllSysConfigChanges();

	/**
	 * Resolves the feature with this version GUID and ignores it on this machine. The feature persists its own
	 * ignored state, so the choice survives an editor restart.
	 */
	UE_API void IgnoreFeature(const FGuid& FeatureVersion);

	/** Resolves the feature with this version GUID and clears its ignore flag. */
	UE_API void RestoreIgnoredFeature(const FGuid& FeatureVersion);

	/**
	 * Returns true when the feature with this version GUID is ignored on this machine.
	 * Resolves the feature first, so it must be called on the game thread and returns false for an unregistered version.
	 */
	UE_API bool IsFeatureIgnored(const FGuid& FeatureVersion);

	/** Resolves the feature with this version GUID and re-runs its check unless one is already in progress. */
	UE_API void StartSystemCheck(const FGuid& FeatureVersion);

	/** Re-runs every registered feature's check as one batch. */
	UE_API void StartSystemCheckForAllFeatures();

	UE_API TSharedRef<SWidget> CreateSystemConfigPanel();

	/** Dismisses the active system config notification, if any. */
	UE_API void DismissSystemConfigNotification();

private:
	/**
	 * Applies the feature's automated remediation when its current status is fixable, then re-runs its check
	 * unless the fix needs a manual step or a restart.
	 */
	void ApplySysConfigChange(IEditorSysConfigFeature* Feature);

	/**
	 * Ignores the feature on this machine. The feature persists its own ignored state, so the choice survives an
	 * editor restart.
	 */
	void IgnoreFeature(IEditorSysConfigFeature* Feature);

	/** Clears the feature's ignore flag. */
	void RestoreIgnoredFeature(IEditorSysConfigFeature* Feature);

	/** Returns true when the feature is ignored on this machine. */
	bool IsFeatureIgnored(const IEditorSysConfigFeature* Feature);

	void HandleModularFeatureRegistered_AnyThread(const FName& InFeatureName, IModularFeature* InFeature);
	void HandleModularFeatureUnregistered_AnyThread(const FName& InFeatureName, IModularFeature* InFeature);

	void HandleAssistantInitializationEvent();

	/**
	 * Back-fills every feature's row once the data storage table exists. The OnEditorDataStorageFeaturesEnabled broadcast
	 * arrives before the factory registers the table, so this defers the back-fill to the first storage update.
	 */
	void HandleDataStorageFeaturesEnabled();

	/** Re-mirrors the feature's data into its data storage row when the feature reports a change. */
	void HandleFeatureChanged(IEditorSysConfigFeature* Feature);

	/**
	 * Writes the feature's data into its data storage row. Unlike UpdateFeatureTedsData, it does not refresh the
	 * fault notification, so a batch caller can write every row and refresh once at the end.
	 */
	void UpdateFeatureRow(IEditorSysConfigFeature* Feature);

	/**
	 * Writes the feature's row and refreshes the fault notification. Runs when a feature reports a change, registers,
	 * or has its ignore toggled.
	 */
	void UpdateFeatureTedsData(IEditorSysConfigFeature* Feature);

	/** Repopulates every registered feature's row, called once the data storage features come up. */
	void UpdateAllFeatureTedsData();

	/**
	 * Rebuilds the fault notification once no check is outstanding: shows the summary, or dismisses it when nothing
	 * is faulted. Runs on every feature change.
	 */
	void RefreshFaultNotification();

	/** Shows the generic notification for multiple faults. */
	void ShowMultipleFaultsNotification();
	/** Shows a fault notification for a specific feature. */
	void ShowSingleFaultNotification(IEditorSysConfigFeature* Feature);

	/** Shows the fault notification for the given faulted set. */
	void ShowFaultNotification(const TArray<IEditorSysConfigFeature*>& Faulted);

	/**
	 * Returns the registered features that are faulted.
	 * A feature is considered faulted if its status is Warning or Fail and it is not ignored.
	 */
	TArray<IEditorSysConfigFeature*> GatherFaultedFeatures();
	/** Returns true while any registered feature's check is still Pending. */
	bool IsAnyFeaturePending();

	void NotifyRestart(bool bSystemRestart);

	void OnApplicationRestartClicked();
	void OnSystemRestartClicked();
	void OnRestartDismissClicked();

	TSharedPtr<SNotificationItem> FaultNotificationItem;
	TWeakPtr<SNotificationItem> RestartNotificationItem;

	/**
	 * The faulted features the current or last-dismissed notification stands for, keyed by version GUID and mapped to
	 * the status each was shown at. A dismissed notification stays quiet until one of these changes status or a new
	 * fault appears.
	 */
	TMap<FGuid, EEditorSysConfigStatus> NotifiedFaults;

	/** True while the user has dismissed the fault notification, until the faults clear or an unacknowledged one resurfaces it. */
	bool bFaultNotificationDismissed = false;

	/**
	 * The "restart level" the current RestartNotificationItem is showing; only meaningful while it is valid.
	 * It lets a system restart replace a weaker application-restart notification.
	 */
	bool bShownRestartIsSystem = false;
};

#undef UE_API
