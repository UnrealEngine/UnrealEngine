// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SWindow.h"

// TraceInsightsFrontend
#include "InsightsFrontend/ITraceInsightsFrontendModule.h"
#include "InsightsFrontend/Widgets/STraceStoreWindow.h"
#include "InsightsFrontend/Tests/TestUtils.h"

namespace UE::Insights::Automation
{

// UE-TC-14131: Unreal Insights started without a trace file opens to the Session Browser.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSessionBrowserOpensOnStartupTest,
	TestNames::GetFrontendTestBaseName() + TEXT("SessionBrowser.OpensOnStartup"),
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FSessionBrowserOpensOnStartupTest::RunTest(const FString& Parameters)
{
	ITraceInsightsFrontendModule& TraceInsightsFrontendModule =
		FModuleManager::LoadModuleChecked<ITraceInsightsFrontendModule>("TraceInsightsFrontend");

	const TSharedPtr<STraceStoreWindow> TraceStoreWindow = TraceInsightsFrontendModule.GetTraceStoreWindow();
	if (!TestTrue(TEXT("The Session Browser should exist"), TraceStoreWindow.IsValid()))
	{
		return false;
	}

	const TSharedPtr<SDockTab> TraceStoreTab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FInsightsFrontendTabs::TraceStoreTabId));
	if (!TestTrue(TEXT("The Trace Store tab should be open"), TraceStoreTab.IsValid()))
	{
		return false;
	}

	TestTrue(TEXT("The Trace Store tab should show the Session Browser"), TraceStoreTab->GetContent() == TraceStoreWindow.ToSharedRef());
	TestTrue(TEXT("The Trace Store tab should be the tab in front"), TraceStoreTab->IsForeground());

	const TSharedPtr<SWindow> SessionBrowserWindow = FSlateApplication::Get().FindWidgetWindow(TraceStoreWindow.ToSharedRef());
	if (TestTrue(TEXT("The Session Browser should be laid out in a window"), SessionBrowserWindow.IsValid()))
	{
		TestTrue(TEXT("The window showing the Session Browser should be visible"), SessionBrowserWindow->IsVisible());
	}

	return true;
}

} // namespace UE::Insights::Automation

#endif // WITH_AUTOMATION_TESTS
