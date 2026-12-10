// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorTraceUtilities.h"

#include "Framework/Commands/UICommandList.h"
#include "Interfaces/IMainFrameModule.h"
#include "Logging/MessageLog.h"
#include "Logging/TokenizedMessage.h"
#include "MessageLogModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "ToolMenus.h"

// EditorTraceUtilities
#include "InsightsStatusBar/SInsightsStatusBar.h"
#include "TraceAutoActions.h"

DEFINE_LOG_CATEGORY(LogTraceUtilities)

#define LOCTEXT_NAMESPACE "FEditorTraceUtilitiesModule"

namespace UE::EditorTraceUtilities
{
/** This function will add the SInsightsStatusBarWidget to the Editor's status bar at the bottom ("LevelEditor.StatusBar.ToolBar"). */
void RegisterInsightsStatusWidgetWithToolMenu();

namespace TraceUtilitiesSettings
{
	const TCHAR* SettingsCategory = TEXT("EditorTraceUtilities");
	const TCHAR* AutoOpenMode = TEXT("AutoOpenMode");
	const TCHAR* TraceRegion = TEXT("InsightsToolbarTraceRegion");
	const TCHAR* ShowInExplorerAfterTrace = TEXT("ShowInExplorerAfterTrace");

	bool GetBool(const TCHAR* InSettingName)
	{
		bool Value = false;
		GConfig->GetBool(SettingsCategory, InSettingName, Value, FEditorTraceUtilitiesModule::GetTraceUtilitiesIni());
		return Value;
	}

	void ToggleBool(const TCHAR* InSettingName)
	{
		GConfig->SetBool(SettingsCategory, InSettingName, !GetBool(InSettingName), FEditorTraceUtilitiesModule::GetTraceUtilitiesIni());
	}

	static const TCHAR* AutoOpenModeToString(EAutoOpenMode InMode)
	{
		switch (InMode)
		{
		case EAutoOpenMode::OpenLiveSessionOnTraceStart:
			return TEXT("OpenLiveSessionOnTraceStart");
		case EAutoOpenMode::OpenInsightsAfterTrace:
			return TEXT("OpenInsightsAfterTrace");
		default:
			return TEXT("Never");
		}
	}

	EAutoOpenMode GetAutoOpenMode()
	{
		FString Value;
		GConfig->GetString(SettingsCategory, AutoOpenMode, Value, FEditorTraceUtilitiesModule::GetTraceUtilitiesIni());

		for (EAutoOpenMode Mode : { EAutoOpenMode::OpenLiveSessionOnTraceStart, EAutoOpenMode::OpenInsightsAfterTrace })
		{
			if (Value.Equals(AutoOpenModeToString(Mode), ESearchCase::IgnoreCase))
			{
				return Mode;
			}
		}

		return EAutoOpenMode::Never;
	}

	void SetAutoOpenMode(EAutoOpenMode InMode)
	{
		GConfig->SetString(SettingsCategory, AutoOpenMode, AutoOpenModeToString(InMode), FEditorTraceUtilitiesModule::GetTraceUtilitiesIni());
	}
}

namespace InsightsMessageLog
{
	static const TCHAR* ListingName = TEXT("UnrealInsights");

	void Register()
	{
		FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
		if (!MessageLogModule.IsRegisteredLogListing(ListingName))
		{
			MessageLogModule.RegisterLogListing(ListingName, LOCTEXT("UnrealInsights", "Unreal Insights"));
		}
	}

	void LogError(const FText& InMessage)
	{
		Register();

		FMessageLog ReportMessageLog(ListingName);
		ReportMessageLog.AddMessage(FTokenizedMessage::Create(EMessageSeverity::Error, InMessage));
		ReportMessageLog.Notify();
	}
}

FSharedTraceStatusBarState::FSharedTraceStatusBarState()
	: AutoActions(MakeUnique<FTraceAutoActions>())
	, CommandList(MakeTraceCommandList())
{
	// Makes the trace commands reachable from anywhere in the editor, not only from a focused status bar. The main
	// frame keeps the list weakly, so the binding lapses on its own once the last status bar releases this state.
	IMainFrameModule& MainFrame = FModuleManager::Get().LoadModuleChecked<IMainFrameModule>("MainFrame");
	MainFrame.GetMainFrameCommandBindings()->Append(CommandList.ToSharedRef());
}

FSharedTraceStatusBarState::~FSharedTraceStatusBarState() = default;

FString FEditorTraceUtilitiesModule::EditorTraceUtilitiesIni;

void FEditorTraceUtilitiesModule::StartupModule()
{
	LLM_SCOPE_BYNAME(TEXT("Insights"));

	RegisterInsightsStatusWidgetWithToolMenu();
	FConfigContext::ReadIntoGConfig().Load(TEXT("TraceUtilities"), EditorTraceUtilitiesIni);
}

void FEditorTraceUtilitiesModule::ShutdownModule()
{
	LLM_SCOPE_BYNAME(TEXT("Insights"));

	// Drops the section so no status bar built from now on holds the shared state. Bars that already exist release it
	// when Slate destroys them, taking the trace lifecycle subscriptions and the main frame command bindings with it.
	UToolMenus::UnregisterOwner(UE_MODULE_NAME);
}

TSharedRef<FSharedTraceStatusBarState> FEditorTraceUtilitiesModule::AcquireTraceStatusBarState()
{
	TSharedPtr<FSharedTraceStatusBarState> State = TraceStatusBarState.Pin();

	if (!State.IsValid())
	{
		State = MakeShared<FSharedTraceStatusBarState>();
		TraceStatusBarState = State;
	}

	return State.ToSharedRef();
}

const FStatusBarTraceSettings& FEditorTraceUtilitiesModule::GetTraceSettings() const
{
	return SInsightsStatusBarWidget::StatusBarTraceSettings;
}
} // namespace UE::EditorTraceUtilities

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::EditorTraceUtilities::FEditorTraceUtilitiesModule, EditorTraceUtilities)
