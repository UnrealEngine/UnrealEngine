// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IEditorTraceUtilitiesModule.h"
#include "Modules/ModuleManager.h"

class FUICommandList;

DECLARE_LOG_CATEGORY_EXTERN(LogTraceUtilities, Log, All)

namespace UE::EditorTraceUtilities
{
class FTraceAutoActions;

/** The settings the trace status bar keeps in the [EditorTraceUtilities] section of TraceUtilities.ini. */
namespace TraceUtilitiesSettings
{
	extern const TCHAR* SettingsCategory;
	extern const TCHAR* AutoOpenMode;
	extern const TCHAR* TraceRegion;
	extern const TCHAR* ShowInExplorerAfterTrace;

	/** When the trace status bar opens the session in Unreal Insights. */
	enum class EAutoOpenMode : uint8
	{
		Never,
		/** File traces have no live session: they are opened after the trace instead. Snapshots are opened when saved. */
		OpenLiveSessionOnTraceStart,
		/** Also applies when a snapshot is saved. */
		OpenInsightsAfterTrace,
	};

	/** Returns the value of a boolean setting, or false when it has never been written. */
	bool GetBool(const TCHAR* InSettingName);

	/** Flips a boolean setting and writes it back to the ini. */
	void ToggleBool(const TCHAR* InSettingName);

	/** Returns the AutoOpenMode setting, or Never when it is missing or unknown. */
	EAutoOpenMode GetAutoOpenMode();

	void SetAutoOpenMode(EAutoOpenMode InMode);
}

/** The "Unreal Insights" message log listing, which everything in this module reports its failures to. */
namespace InsightsMessageLog
{
	/** Registers the listing so that it is selectable in the Message Log window. Does nothing once registered. */
	void Register();

	/** Reports an error to the listing, registering it first when nothing has yet. */
	void LogError(const FText& InMessage);
}

/**
 * The state every trace status bar shares: the reaction to the trace lifecycle events, and the command list
 * bound into the main frame bindings. Both act on global trace state, so one instance serves all status bars.
 *
 * Status bar widgets hold this and the module only tracks it weakly.
 */
struct FSharedTraceStatusBarState
{
	FSharedTraceStatusBarState();
	~FSharedTraceStatusBarState();

	FSharedTraceStatusBarState(const FSharedTraceStatusBarState&) = delete;
	FSharedTraceStatusBarState& operator=(const FSharedTraceStatusBarState&) = delete;

	TUniquePtr<FTraceAutoActions> AutoActions;
	TSharedPtr<FUICommandList> CommandList;
};

class FEditorTraceUtilitiesModule : public IEditorTraceUtilitiesModule
{
public:
	//~ Begin IEditorTraceUtilitiesModule Interface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	virtual const FStatusBarTraceSettings& GetTraceSettings() const override;
	//~ End IEditorTraceUtilitiesModule Interface

	static const FString& GetTraceUtilitiesIni() { return EditorTraceUtilitiesIni; }

	/**
	 * Returns the state shared by every trace status bar, creating it when no bar holds it. Callers keep the
	 * returned reference for as long as they need that state alive.
	 */
	TSharedRef<FSharedTraceStatusBarState> AcquireTraceStatusBarState();

private:
	TWeakPtr<FSharedTraceStatusBarState> TraceStatusBarState;

	static FString EditorTraceUtilitiesIni;
};
} // namespace UE::EditorTraceUtilities
