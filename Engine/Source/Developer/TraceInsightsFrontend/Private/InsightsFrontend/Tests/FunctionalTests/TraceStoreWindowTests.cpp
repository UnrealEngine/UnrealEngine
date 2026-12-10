// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "AutomationDriverCommon.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Logging/LogMacros.h"
#include "Logging/MessageLog.h"
#include "MessageLogModule.h"
#include "Misc/FileHelper.h"
#include "Modules/ModuleManager.h"
#include "Trace/Config.h" // UE_TRACE_MINIMAL_ENABLED
#include "Widgets/Docking/SDockTab.h"

// TraceAnalysis
#include "Trace/StoreConnection.h"

// TraceInsightsFrontend
#include "InsightsFrontend/ITraceInsightsFrontendModule.h"
#include "InsightsFrontend/Widgets/STraceStoreWindow.h"
#include "InsightsFrontend/Tests/TestUtils.h"

DECLARE_LOG_CATEGORY_EXTERN(UnrealInsightsHubTests, Log, All);

namespace UE::Insights::Automation
{

namespace TestNames
{
FString GetSessionBrowserTestName()
{
	return TestNames::GetFrontendTestBaseName() + TEXT("SessionBrowser.");
}
} // namespace TestNames

namespace LatentCommands::Hub
{

DEFINE_LATENT_AUTOMATION_COMMAND_THREE_PARAMETER(FStopSessionCommand, FTestUtils, Utils, double, Timeout, FAutomationTestBase*, Test);

bool FStopSessionCommand::Update()
{
	FTraceAuxiliary::Stop();

	if (!FTraceAuxiliary::IsConnected())
	{
		Test->AddInfo(TEXT("Tracing stopped"));
		return true;
	}

	if (FPlatformTime::Seconds() - StartTime >= Timeout)
	{
		Test->AddError(TEXT("The FStopSessionCommand timed out"));
		return true;
	}

	return false;
}

DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FResetSessionCommand, FTestUtils, Utils);

bool FResetSessionCommand::Update()
{
	Utils.ResetSession();

	return true;
}

DEFINE_LATENT_AUTOMATION_COMMAND_FOUR_PARAMETER(FDeleteTraceFileCommand, const FString, TraceDirPath, IPlatformFile&, PlatformFile, FAutomationTestBase*, Test, double, Timeout);

bool FDeleteTraceFileCommand::Update()
{
	TArray<FString> TraceFilePaths;
	const FString UnrealTraceServerName = TEXT("UnrealTraceServer");
	const FString AutomationToolPath = FPaths::RootDir() / (TEXT("Engine/Programs/AutomationTool/Saved/Logs/"));
	PlatformFile.FindFiles(TraceFilePaths, *TraceDirPath, TEXT(".utrace"));
	if (TraceFilePaths.IsEmpty())
	{
		Test->AddError(TEXT("The trace directory is empty"));
		return true;
	}

	if (FPlatformProcess::IsApplicationRunning(*UnrealTraceServerName) || FTraceAuxiliary::IsConnected())
	{
		FTraceAuxiliary::Stop();
	}

	FString FileName = FPaths::GetCleanFilename(TraceFilePaths.Last());
	IFileManager::Get().Copy(*(AutomationToolPath + FileName), *TraceFilePaths.Last());
	IFileManager::Get().Delete(*TraceFilePaths.Last(), false, true);

	if (!PlatformFile.FileExists(*TraceFilePaths.Last()))
	{
		Test->AddInfo(FString::Printf(TEXT("The file %s is deleted"), *FileName));
		return true;
	}

	if (FPlatformTime::Seconds() - StartTime >= Timeout)
	{
		Test->AddWarning(FString::Printf(TEXT("The FDeleteTraceFileCommand timed out. The trace file %s isn't deleted"), *TraceFilePaths.Last()));
		return true;
	}

	return false;
}

} // namespace LatentCommands::Hub

// GetStoreDir() is empty until the Session Browser reconnects to UTS, which takes about five seconds after losing it.
FString WaitForTraceStoreDir(UE::Insights::STraceStoreWindow& TraceStoreWindow, FAutomationTestBase* Test, double Timeout = 15.0)
{
	const double StartTime = FPlatformTime::Seconds();
	FString StoreDir = TraceStoreWindow.GetTraceStoreConnection().GetStoreDir();
	while (StoreDir.IsEmpty() && FPlatformTime::Seconds() - StartTime < Timeout)
	{
		FPlatformProcess::Sleep(0.25f);
		StoreDir = TraceStoreWindow.GetTraceStoreConnection().GetStoreDir();
	}

	if (StoreDir.IsEmpty())
	{
		Test->AddError(FString::Printf(TEXT("Unreal Insights has no trace store connection after %.0f seconds (the store directory is empty)"), Timeout));
	}

	return StoreDir;
}

BEGIN_DEFINE_SPEC(FAutomationDriverUnrealInsightsSessionBrowserTest, TestNames::GetFrontendTestBaseName() + TEXT("SessionBrowser"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
	FAutomationDriverPtr Driver;
	TSharedPtr<SWindow> AutomationWindow;
	// Cached so cleanup doesn't depend on the store connection still being up.
	FString TestStoreDir;
END_DEFINE_SPEC(FAutomationDriverUnrealInsightsSessionBrowserTest)

void FAutomationDriverUnrealInsightsSessionBrowserTest::Define()
{
	BeforeEach([this]()
		{
			AutomationWindow = FSlateApplication::Get().GetActiveTopLevelWindow();
			const FString AutomationWindowName = TEXT("Automation");
			if (AutomationWindow && AutomationWindow->GetTitle().ToString().Contains(AutomationWindowName))
			{
				AutomationWindow->Minimize();
			}

			ITraceInsightsFrontendModule& TraceInsightsFrontendModule = FModuleManager::LoadModuleChecked<ITraceInsightsFrontendModule>("TraceInsightsFrontend");

			if (IAutomationDriverModule::Get().IsEnabled())
			{
				IAutomationDriverModule::Get().Disable();
			}
			IAutomationDriverModule::Get().Enable();

			Driver = IAutomationDriverModule::Get().CreateDriver();
		});

	Describe("Trace Files", [this]()
		{
			It("should verify that user copy, rename and delete traces", EAsyncExecution::ThreadPool, [this]()
				{
					ITraceInsightsFrontendModule& TraceInsightsFrontendModule = FModuleManager::LoadModuleChecked<ITraceInsightsFrontendModule>("TraceInsightsFrontend");

					TSharedPtr<UE::Insights::STraceStoreWindow> TraceStoreWindow = TraceInsightsFrontendModule.GetTraceStoreWindow();
					TestTrue("TraceStoreWindow should not be null", TraceStoreWindow.IsValid());
					TestTrue("TraceStoreWindow should be created", TraceStoreWindow->HasValidTraceStoreConnection());

					TraceStoreWindow->SetDeleteTraceConfirmationWindowVisibility(false);

					const FString StoreDir = WaitForTraceStoreDir(*TraceStoreWindow, this);
					if (StoreDir.IsEmpty())
					{
						return;
					}
					TestStoreDir = StoreDir;
					const FString ProjectDir = FPaths::ProjectDir();

					const FString SourceTestTracePath = FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Utrace/Test.utrace");
					const FString SourceTestCachePath = FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Utrace/Test.ucache");

					FString StoreTestTracePath = StoreDir / TEXT("Test.utrace");
					FString StoreTestCachePath = StoreDir / TEXT("Test.ucache");

					IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

					TestTrue("Trace in project exists", PlatformFile.FileExists(*SourceTestTracePath));
					TestTrue("Cache in project exists", PlatformFile.FileExists(*SourceTestCachePath));

					TestFalse("Trace in store should not exist before copy", PlatformFile.FileExists(*StoreTestTracePath));
					TestFalse("Cache in store should not exist before copy", PlatformFile.FileExists(*StoreTestCachePath));

					// Copy trace
					PlatformFile.CopyFile(*StoreTestTracePath, *SourceTestTracePath);
					PlatformFile.CopyFile(*StoreTestCachePath, *SourceTestCachePath);

					TestTrue("Trace copied", PlatformFile.FileExists(*StoreTestTracePath));
					TestTrue("Cache copied", PlatformFile.FileExists(*StoreTestCachePath));

					StoreTestTracePath = StoreDir / TEXT("TestUcacheRenaming.utrace");
					StoreTestCachePath = StoreDir / TEXT("TestUcacheRenaming.ucache");

					TestFalse("Renamed trace should not exist before renaming", PlatformFile.FileExists(*StoreTestTracePath));
					TestFalse("Renamed cache should not exist before renaming", PlatformFile.FileExists(*StoreTestCachePath));

					// Rename
					FString TraceToFind = TEXT("Test");
					FDriverElementPtr TraceElement;
					auto TraceWaiter = [Driver = Driver, &TraceElement, &TraceToFind]() -> bool
						{
							TraceElement.Reset();

							const TArray<FDriverElementRef> Elements = Driver->FindElements(By::Id("TraceList"))->GetElements();
							for (const FDriverElementRef& Element : Elements)
							{
								if (Element->GetText().ToString() == TraceToFind)
								{
									TraceElement = Element;
									return true;
								}
							}

							return false;
						};

					if (!Driver->Wait(Until::Condition(TraceWaiter, FWaitTimeout::InSeconds(10))) || !TraceElement.IsValid())
					{
						AddError("Trace should exist in Session Browser");
						return;
					}

					FDriverSequenceRef Sequence = Driver->CreateSequence();
					Sequence->Actions()
						.Click(TraceElement.ToSharedRef())
						.Type(EKeys::F2)
						.Type(TEXT("UcacheRenaming"))
						.Type(EKeys::Enter);

					TestTrue("Trace renamed", Sequence->Perform());

					TestTrue("Renamed trace should exists", PlatformFile.FileExists(*StoreTestTracePath));
					TestTrue("Renamed cache should exists", PlatformFile.FileExists(*StoreTestCachePath));

					// Delete removes the selected traces, so select the renamed trace in the same sequence.
					FDriverElementRef OpenTraceButton = Driver->FindElement(By::Id("OpenTraceButton"));
					Driver->Wait(Until::ElementIsInteractable(OpenTraceButton, FWaitTimeout::InSeconds(10)));

					TraceToFind = TEXT("TestUcacheRenaming");
					if (!Driver->Wait(Until::Condition(TraceWaiter, FWaitTimeout::InSeconds(10))) || !TraceElement.IsValid())
					{
						AddError("Renamed trace should exist in Session Browser");
						return;
					}

					FDriverSequenceRef DeleteSequence = Driver->CreateSequence();
					DeleteSequence->Actions()
						.Click(TraceElement.ToSharedRef())
						.Type(EKeys::Delete);
					TestTrue("Renamed trace delete sequence performed", DeleteSequence->Perform());

					TestFalse("Renamed trace should be deleted", PlatformFile.FileExists(*StoreTestTracePath));
					TestFalse("Renamed cache should be deleted", PlatformFile.FileExists(*StoreTestCachePath));
				});

			AfterEach([this]()
				{
					if (!TestStoreDir.IsEmpty())
					{
						for (const TCHAR* FileName : { TEXT("Test.utrace"), TEXT("Test.ucache"), TEXT("TestUcacheRenaming.utrace"), TEXT("TestUcacheRenaming.ucache") })
						{
							IFileManager::Get().Delete(*(TestStoreDir / FileName), false, true);
						}
						TestStoreDir.Reset();
					}
				});
		});



	AfterEach([this]()
		{
			Driver.Reset();
			IAutomationDriverModule::Get().Disable();
			if (AutomationWindow)
			{
				AutomationWindow->Restore();
				AutomationWindow.Reset();
			}
		});
}

// TODO: Move the following 3 Hub tests to use CQTEST or Automation Spec within TraceStoreWindowTests.cpp

void RestoreInsightsTraceStoreDir(TSharedPtr<UE::Trace::FStoreClient> StoreClient, ITraceInsightsFrontendModule& InsightsFrontendModule, const FString& DefaultInsightsTraceStoreDirPath, FAutomationTestBase* Test)
{
	// UTS applies and saves whatever it is sent, including an empty path.
	if (DefaultInsightsTraceStoreDirPath.IsEmpty())
	{
		Test->AddError(TEXT("There is no default trace store directory to restore"));
		return;
	}

	StoreClient->SetStoreDirectories(*DefaultInsightsTraceStoreDirPath, {}, {});

	TSharedPtr<UE::Insights::STraceStoreWindow> TraceStoreWindow = InsightsFrontendModule.GetTraceStoreWindow();
	const FString CurrentStoreDir = (TraceStoreWindow.IsValid() && TraceStoreWindow->HasValidTraceStoreConnection())
		? TraceStoreWindow->GetTraceStoreConnection().GetStoreDir()
		: FString();

	Test->AddInfo(FString::Printf(TEXT("Trace store directory is %s"), *CurrentStoreDir));

	if (CurrentStoreDir == DefaultInsightsTraceStoreDirPath)
	{
		Test->AddInfo(TEXT("Insights trace store directory was successfully rolled back"));
		return;
	}

	Test->AddError(TEXT("Trace store directory has been changed in this test and may impact the execution of all Unreal Insights automated tests, even after a restart of editor."));
	Test->AddError(FString::Printf(TEXT("It is crucial to restore trace store directory value back to %s"), *DefaultInsightsTraceStoreDirPath));
	Test->AddError(TEXT("Failed to restore trace store directory value back"));
}

// Don't restart UTS (that drops the Session Browser's store connection); wait until it accepts connections.
bool EnsureUTSIsRunning(FAutomationTestBase* Test, double Timeout = 10.0)
{
	FTestUtils Utils(Test);
	if (!Utils.SetupUTS())
	{
		return false;
	}

	const double StartTime = FPlatformTime::Seconds();
	while (!Utils.IsUnrealTraceServerReady())
	{
		if (FPlatformTime::Seconds() - StartTime >= Timeout)
		{
			Test->AddError(FString::Printf(TEXT("UTS is running but did not accept a store connection within %.0f seconds"), Timeout));
			return false;
		}
		FPlatformProcess::Sleep(0.5f);
	}

	return true;
}

TSharedPtr<UE::Trace::FStoreClient> ConnectToStoreClientChecked(FAutomationTestBase* Test)
{
	TUniquePtr<UE::Trace::FStoreClient> StoreClient = UE::Trace::FStoreClient::Create(TEXT("localhost"));
	TSharedPtr<UE::Trace::FStoreClient> SharedStoreClient = TSharedPtr<UE::Trace::FStoreClient>(StoreClient.Release());
	if (!SharedStoreClient.IsValid())
	{
		Test->AddError(TEXT("Failed to connect to the store client."));
	}
	return SharedStoreClient;
}

// FileSaved traces Unreal Insights itself, which needs it built with -Trace.
class FSessionBrowserSelfTraceTestBase : public FAutomationTestBase
{
public:
	FSessionBrowserSelfTraceTestBase(const FString& InName, const bool bInComplexTask)
		: FAutomationTestBase(InName, bInComplexTask)
	{
	}

	virtual bool CanRunInEnvironment(const FString& TestParams, FString* OutReason, bool* OutWarn) const override
	{
#if UE_TRACE_MINIMAL_ENABLED
		return true;
#else
		if (OutReason)
		{
			*OutReason = TEXT("Unreal Insights was built without tracing. Build it with -Trace to run this test.");
		}

		if (OutWarn)
		{
			*OutWarn = false;
		}

		return false;
#endif
	}
};

// The goal of this test is to verify that a new trace is saved to a changed Trace Store Directory in Unreal Insights
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FSessionBrowserStoreDirectoryFileSavedEditorTest, FSessionBrowserSelfTraceTestBase, TestNames::GetSessionBrowserTestName() + TEXT("StoreDirectory.FileSaved"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::ProductFilter)

bool FSessionBrowserStoreDirectoryFileSavedEditorTest::RunTest(const FString& Parameters)
{
	UTEST_TRUE(TEXT("The UTS should be running"), EnsureUTSIsRunning(this));
	TSharedPtr<UE::Trace::FStoreClient> StoreClient = ConnectToStoreClientChecked(this);
	if (!StoreClient.IsValid())
	{
		return false;
	}

	FTestUtils Utils(this);
	ITraceInsightsFrontendModule& InsightsFrontendModule = FModuleManager::LoadModuleChecked<ITraceInsightsFrontendModule>("TraceInsightsFrontend");
	TSharedPtr<UE::Insights::STraceStoreWindow> TraceStoreWindow = InsightsFrontendModule.GetTraceStoreWindow();
	if (!TraceStoreWindow.IsValid() || !TraceStoreWindow->HasValidTraceStoreConnection())
	{
		AddError(TEXT("Failed to get a valid TraceStoreWindow connection."));
		return false;
	}
	const FString DefaultInsightsTraceStoreDirPath = WaitForTraceStoreDir(*TraceStoreWindow, this);
	if (DefaultInsightsTraceStoreDirPath.IsEmpty())
	{
		return false;
	}
	const FString NewInsightsTraceStoreDirPath = FPaths::GetPath(DefaultInsightsTraceStoreDirPath);
	double Timeout = 10.0;

	AddInfo(FString::Printf(TEXT("Default trace store directory is %s"), *DefaultInsightsTraceStoreDirPath));

	// test step
	StoreClient->SetStoreDirectories(*NewInsightsTraceStoreDirPath, {}, {});
	AddInfo(FString::Printf(TEXT("New trace store directory is %s"), *TraceStoreWindow->GetTraceStoreConnection().GetStoreDir()));

	AddErrorIfFalse(Utils.StartTracing(FTraceAuxiliary::EConnectionType::Network), TEXT("The trace was expected to begin."));

	TArray<FString> TraceFilePaths;
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.FindFiles(TraceFilePaths, *NewInsightsTraceStoreDirPath, TEXT(".utrace"));
	if (!TraceFilePaths.IsEmpty())
	{
		FString TraceFileName = FPaths::GetCleanFilename(TraceFilePaths.Last());
		AddErrorIfFalse(Utils.IsTraceHasLiveStatus(TraceFileName), FString::Printf(TEXT("The file %s should be in a live trace state"), *TraceFileName));
	}
	else
	{
		AddError(TEXT("The trace directory is empty"));
	}

	// postconditions
	RestoreInsightsTraceStoreDir(StoreClient, InsightsFrontendModule, DefaultInsightsTraceStoreDirPath, this);
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::Hub::FStopSessionCommand(Utils, Timeout, this));
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::Hub::FResetSessionCommand(Utils));
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::Hub::FDeleteTraceFileCommand(NewInsightsTraceStoreDirPath, PlatformFile, this, Timeout));

	return true;
}

// The goal of this test is to verify that it is possible to change the non default Trace Store Directory for Unreal Insights
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSessionBrowserMultipleDirectoryEditorTest, TestNames::GetSessionBrowserTestName() + TEXT("MultipleDirectory"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::ProductFilter)

bool FSessionBrowserMultipleDirectoryEditorTest::RunTest(const FString& Parameters)
{
	UTEST_TRUE(TEXT("The UTS should be running"), EnsureUTSIsRunning(this));
	TSharedPtr<UE::Trace::FStoreClient> StoreClient = ConnectToStoreClientChecked(this);
	if (!StoreClient.IsValid())
	{
		return false;
	}

	FTestUtils Utils(this);
	ITraceInsightsFrontendModule& InsightsFrontendModule = FModuleManager::LoadModuleChecked<ITraceInsightsFrontendModule>("TraceInsightsFrontend");
	TSharedPtr<UE::Insights::STraceStoreWindow> TraceStoreWindow = InsightsFrontendModule.GetTraceStoreWindow();
	if (!TraceStoreWindow.IsValid() || !TraceStoreWindow->HasValidTraceStoreConnection())
	{
		AddError(TEXT("Failed to get a valid TraceStoreWindow connection."));
		return false;
	}
	const FString DefaultInsightsTraceStoreDirPath = WaitForTraceStoreDir(*TraceStoreWindow, this);
	if (DefaultInsightsTraceStoreDirPath.IsEmpty())
	{
		return false;
	}
	const FString NewInsightsTraceStoreDirPath = FPaths::GetPath(DefaultInsightsTraceStoreDirPath);
	double Timeout = 10.0;

	AddInfo(FString::Printf(TEXT("Default trace store directory is %s"), *DefaultInsightsTraceStoreDirPath));

	// test step
	StoreClient->SetStoreDirectories(*NewInsightsTraceStoreDirPath, {}, {});
	AddInfo(FString::Printf(TEXT("New trace store directory is %s"), *TraceStoreWindow->GetTraceStoreConnection().GetStoreDir()));

	StoreClient->SetStoreDirectories(*DefaultInsightsTraceStoreDirPath, {}, {});
	AddInfo(FString::Printf(TEXT("Changing non default trace store directory. New trace store directory is %s"), *TraceStoreWindow->GetTraceStoreConnection().GetStoreDir()));

	if (TraceStoreWindow->GetTraceStoreConnection().GetStoreDir() != DefaultInsightsTraceStoreDirPath)
	{
		AddError(FString::Printf(
			TEXT("Trace store directory is %s, but it was expected to be %s"),
			*TraceStoreWindow->GetTraceStoreConnection().GetStoreDir(),
			*DefaultInsightsTraceStoreDirPath));
	}

	// postconditions
	RestoreInsightsTraceStoreDir(StoreClient, InsightsFrontendModule, DefaultInsightsTraceStoreDirPath, this);
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::Hub::FStopSessionCommand(Utils, Timeout, this));
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::Hub::FResetSessionCommand(Utils));

	return true;
}

// The goal of this test is to verify that it is possible to change the default Trace Store Directory for Unreal Insights
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSessionBrowserStoreDirectoryChangeDefaultDirectoryEditorTest, TestNames::GetSessionBrowserTestName() + TEXT("StoreDirectory.ChangeDefaultDirectory"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::ProductFilter)

bool FSessionBrowserStoreDirectoryChangeDefaultDirectoryEditorTest::RunTest(const FString& Parameters)
{
	UTEST_TRUE(TEXT("The UTS should be running"), EnsureUTSIsRunning(this));
	TSharedPtr<UE::Trace::FStoreClient> StoreClient = ConnectToStoreClientChecked(this);
	if (!StoreClient.IsValid())
	{
		return false;
	}

	FTestUtils Utils(this);
	ITraceInsightsFrontendModule& InsightsFrontendModule = FModuleManager::LoadModuleChecked<ITraceInsightsFrontendModule>("TraceInsightsFrontend");
	TSharedPtr<UE::Insights::STraceStoreWindow> TraceStoreWindow = InsightsFrontendModule.GetTraceStoreWindow();
	if (!TraceStoreWindow.IsValid() || !TraceStoreWindow->HasValidTraceStoreConnection())
	{
		AddError(TEXT("Failed to get a valid TraceStoreWindow connection."));
		return false;
	}
	const FString DefaultInsightsTraceStoreDirPath = WaitForTraceStoreDir(*TraceStoreWindow, this);
	if (DefaultInsightsTraceStoreDirPath.IsEmpty())
	{
		return false;
	}
	const FString NewInsightsTraceStoreDirPath = FPaths::GetPath(DefaultInsightsTraceStoreDirPath);
	double Timeout = 10.0;

	AddInfo(FString::Printf(TEXT("Default trace store directory is %s"), *DefaultInsightsTraceStoreDirPath));

	// test step
	StoreClient->SetStoreDirectories(*NewInsightsTraceStoreDirPath, {}, {});
	AddInfo(FString::Printf(TEXT("New trace store directory is %s"), *TraceStoreWindow->GetTraceStoreConnection().GetStoreDir()));

	if (TraceStoreWindow->GetTraceStoreConnection().GetStoreDir() != NewInsightsTraceStoreDirPath)
	{
		AddError(FString::Printf(
			TEXT("Trace store directory is %s, but it was expected to be %s"),
			*TraceStoreWindow->GetTraceStoreConnection().GetStoreDir(),
			*NewInsightsTraceStoreDirPath));
	}

	// postconditions
	RestoreInsightsTraceStoreDir(StoreClient, InsightsFrontendModule, DefaultInsightsTraceStoreDirPath, this);
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::Hub::FStopSessionCommand(Utils, Timeout, this));
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::Hub::FResetSessionCommand(Utils));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSessionBrowserTableErrorMessageLogTest, TestNames::GetSessionBrowserTestName() + TEXT("TableErrorMessageLog"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FSessionBrowserTableErrorMessageLogTest::RunTest(const FString& Parameters)
{
	const FName LogListingName = STraceStoreWindow::GetLogListingName();
	const FString ErrorText = TEXT("TableErrorMessageLog test error");
	AddExpectedErrorPlain(ErrorText, EAutomationExpectedErrorFlags::Contains, 0);

	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	UTEST_TRUE(TEXT("The Session Browser's message log listing is registered"), MessageLogModule.IsRegisteredLogListing(LogListingName));
	UTEST_TRUE(TEXT("The message log can be displayed"), MessageLogModule.IsMessageLogDisplayEnabled());

	FMessageLog(LogListingName).Error(FText::FromString(ErrorText));
	MessageLogModule.OpenMessageLog(LogListingName);

	TSharedPtr<SDockTab> MessageLogTab = FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(FName("MessageLog")));
	UTEST_TRUE(TEXT("The Message Log tab is open"), MessageLogTab.IsValid());
	MessageLogTab->RequestCloseTab();

	return true;
}

} //namespace UE::Insights::Automation

#endif //WITH_AUTOMATION_TESTS
