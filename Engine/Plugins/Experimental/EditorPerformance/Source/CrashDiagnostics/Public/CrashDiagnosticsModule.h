// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Misc/DateTime.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"

#define UE_API CRASHDIAGNOSTICS_API

struct FPrimaryCrashProperties;
struct FSlateBrush;
struct FTedsRowHandle;
class SWidget;
namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::CrashDiagnostics
{

class FCrashKnownIssuesManager;

class FCrashDiagnosticsModule : public IModuleInterface
{
public:
	static FCrashDiagnosticsModule& GetChecked()
	{
		return FModuleManager::GetModuleChecked<FCrashDiagnosticsModule>("CrashDiagnostics");
	}
	static FCrashDiagnosticsModule* Get()
	{
		return FModuleManager::GetModulePtr<FCrashDiagnosticsModule>("CrashDiagnostics");
	}

	virtual ~FCrashDiagnosticsModule() = default;

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	/**
	 * Retrieve the crash data from the Saved directory
	 */
	static TArray<TSharedRef<FPrimaryCrashProperties>> RetrieveSavedCrashes();

	/**
	 * Add the crashes to the given DataStorage. See TedsCrashColumns.h
	 */
	void AddCrashesToDataStorage(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void AddCrashesToDataStorage(UE::Editor::DataStorage::ICoreProvider& DataStorage, const TArray<TSharedRef<FPrimaryCrashProperties>>& Crashes);

	/**
	 * Add the crashes asynchronously to the default DataStorage.
	 * This function will call RetrieveSavedCrashes on a background thread before calling AddCrashesToDataStorage on the GT.
	 */
	void AddCrashesToDataStorageAsync();

	void LoadCrashDiagnosticsSettings();
	void SaveCrashDiagnosticsSettings();

	bool HasCrashedLastSession() const;
	bool HasUnreadCrashes() const;

	/** Mark the given crash as read, and remove the last-session crash warning if no unread crash is left */
	void MarkCrashAsRead(UE::Editor::DataStorage::ICoreProvider& DataStorage, FTedsRowHandle CrashRow);

	UE_API TSharedRef<SWidget> CreateCrashLogPanel();
	/**
	 * Function used for a GetDecoratedButtonDelegate that will add a badge to the first found SLayeredImage.
	 * This badge will only show if there are unread crashes.
	 */
	static TSharedRef<SWidget> DecorateButtonWithUnreadBadge(TSharedRef<SWidget> InWidget);
	const FSlateBrush* GetUnreadBadgeIcon() const;

	/** Return the manager which queries and saves the known issues of each crash */
	FCrashKnownIssuesManager& GetKnownIssuesManager();

private:
	void OnEditorInitialized(double TimeToInitializeEditor);

	FDateTime PreviousSessionStartTime = FDateTime();
	FDelegateHandle MenuStartupCallbackHandle;
	TUniquePtr<FCrashKnownIssuesManager> KnownIssuesManager;
};

}

#undef UE_API
