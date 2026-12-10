// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Ticker.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "LaunchEngineLoop.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "ProxyToolModel.h"
#include "RequiredProgramMainCPPInclude.h"
#include "SProxyTool.h"
#include "StandaloneRenderer.h"
#include "Stats/StatsSystem.h"
#include "Widgets/SWindow.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#	include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

#define LOCTEXT_NAMESPACE "IaxProxyTool"

/** The tool loads no pak files, so it has no keys to register. */
#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_APPLICATION(IaxProxyTool, "IaxProxyTool");

namespace UE::IoStore::ProxyTool
{

////////////////////////////////////////////////////////////////////////////////
/**
 * Ctrl+Enter applies the pending edits from anywhere in the window. Focus is cleared
 * first so a value still being typed is committed before the apply.
 */
class FApplyShortcutProcessor : public IInputProcessor
{
public:
	explicit FApplyShortcutProcessor(TWeakPtr<SProxyTool> InWidget)
		: Widget(InWidget)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
	{
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		if (InKeyEvent.GetKey() != EKeys::Enter || !InKeyEvent.IsControlDown())
		{
			return false;
		}

		/**
		 * Preprocessors run before modal routing, so without this the edits would apply behind an open dialog.
		 * A text field with an open context menu does not commit its value when it loses focus.
		 */
		if (SlateApp.GetActiveModalWindow().IsValid() || SlateApp.AnyMenusVisible())
		{
			return false;
		}

		TSharedPtr<SProxyTool> PinnedWidget = Widget.Pin();
		if (!PinnedWidget.IsValid())
		{
			return false;
		}

		SlateApp.ClearKeyboardFocus(EFocusCause::Cleared);
		PinnedWidget->ApplyPendingEdits();
		return true;
	}

	virtual const TCHAR* GetDebugName() const override
	{
		return TEXT("IaxProxyToolApplyShortcut");
	}

private:
	TWeakPtr<SProxyTool> Widget;
};

////////////////////////////////////////////////////////////////////////////////
static void OnRequestExit()
{
	RequestEngineExit(TEXT("IaxProxyTool closed"));
}

////////////////////////////////////////////////////////////////////////////////
static void RunApplication(FSlateApplication& Slate)
{
	TSharedRef<FProxyToolModel> Model = MakeShared<FProxyToolModel>();
	Model->Initialize();

	TSharedRef<SProxyTool> ToolWidget = SNew(SProxyTool, Model);
	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("WindowTitle", "IAX Proxy Tool"))
		.ClientSize(FVector2f(1440.0f, 860.0f))
		.SizingRule(ESizingRule::UserSized)
		.SupportsMaximize(true)
		.SupportsMinimize(true)
		[
			ToolWidget
		];

	Slate.AddWindow(Window);

	TSharedRef<FApplyShortcutProcessor> ShortcutProcessor = MakeShared<FApplyShortcutProcessor>(ToolWidget);
	Slate.RegisterInputPreProcessor(ShortcutProcessor);

	const float IdealFrameTime = 1.0f / 30.0f;
	double DeltaTime = 0.0;
	double LastTime = FPlatformTime::Seconds();
	while (!IsEngineExitRequested())
	{
		BeginExitIfRequested();

		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FTSTicker::GetCoreTicker().Tick(static_cast<float>(DeltaTime));
		Slate.PumpMessages();
		Slate.Tick();

		FPlatformProcess::Sleep(FMath::Max(0.0f, IdealFrameTime - static_cast<float>(FPlatformTime::Seconds() - LastTime)));

		DeltaTime = FPlatformTime::Seconds() - LastTime;
		LastTime = FPlatformTime::Seconds();

		UE::Stats::FStats::AdvanceFrame(false);
		FCoreDelegates::OnEndFrame.Broadcast();
		GFrameCounter++;
	}

	Slate.UnregisterInputPreProcessor(ShortcutProcessor);
}

////////////////////////////////////////////////////////////////////////////////
static int32 ProxyToolMain(const TCHAR* CommandLine)
{
	ON_SCOPE_EXIT
	{
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	const FTaskTagScope Scope(ETaskTag::EGameThread);
	if (GEngineLoop.PreInit(CommandLine) != 0)
	{
		return 1;
	}

	FSlateApplication::InitHighDPI(true);
	TSharedRef<FSlateApplication> Slate = FSlateApplication::Create(MakeShareable(FPlatformApplicationMisc::CreateApplication()));
	ON_SCOPE_EXIT
	{
		FSlateApplication::Shutdown();
	};

	if (!Slate->InitializeRenderer(GetStandardStandaloneRenderer(), true))
	{
		return 1;
	}

	Slate->SetExitRequestedHandler(FSimpleDelegate::CreateStatic(&OnRequestExit));
	RunApplication(Slate.Get());
	return 0;
}

} // namespace UE::IoStore::ProxyTool

////////////////////////////////////////////////////////////////////////////////
int WINAPI WinMain(_In_ HINSTANCE hCurrInstance, _In_opt_ HINSTANCE hPrevInstance, _In_ LPSTR lpCmdLine, _In_ int nShowCmd)
{
	hInstance = hCurrInstance;
	return UE::IoStore::ProxyTool::ProxyToolMain(GetCommandLineW());
}

#undef LOCTEXT_NAMESPACE
