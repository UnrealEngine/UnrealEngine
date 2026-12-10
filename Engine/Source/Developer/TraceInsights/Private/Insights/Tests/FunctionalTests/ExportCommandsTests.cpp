// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

// TraceInsightsCore
#include "InsightsCore/Common/MiscUtils.h"

// TraceInsights
#include "Insights/IUnrealInsightsModule.h"
#include "Insights/Tests/InsightsTestUtils.h"

namespace UE::Insights::Automation
{

#if WITH_AUTOMATION_TESTS

namespace TestNames
{
	const FString& GetCommandsExportName()
	{
		static const FString CommandsExportName = ViewerStaticTraceTests.GetData() + FString(TEXT("CommandsExport."));
		return CommandsExportName;
	}
} //namespace UE::Insights::Automation::TestNames
	
namespace LatentCommands
{
	DEFINE_LATENT_AUTOMATION_COMMAND_FIVE_PARAMETER(FVerifyExportedLinesCommand, const FString, ExportReportPath, const FString, CmdLogPath, const FString, Elements, FAutomationTestBase*, Test, double, Timeout);

	bool FVerifyExportedLinesCommand::Update()
	{
		if (FPlatformTime::Seconds() - StartTime >= Timeout)
		{
			Test->AddError(TEXT("The FVerifyExportedLinesCommand timed out"));
			return true;
		}

		FString FileContent;
		if (FFileHelper::LoadFileToString(FileContent, *ExportReportPath))
		{
			TArray<FString> Lines;
			FString ExpectedResult;
			FInsightsTestUtils Utils(Test);
			FileContent.ParseIntoArrayLines(Lines);
			ExpectedResult = FString::Printf(TEXT("Exported %d %s to file"), Lines.Num() - 1, *Elements);
			if (Utils.FileContainsString(CmdLogPath, ExpectedResult, 1.0f))
			{
				return true;
			}
		}

		return false;
	}

	DEFINE_LATENT_AUTOMATION_COMMAND_FOUR_PARAMETER(FDeleteDirectoryCommand, IPlatformFile&, PlatformFile, const FString, DirectoryPath, FAutomationTestBase*, Test, double, Timeout);

	bool FDeleteDirectoryCommand::Update()
	{
		if (FPlatformTime::Seconds() - StartTime >= Timeout)
		{
			Test->AddError(TEXT("The FDeleteDirectoryCommand timed out"));
			return true;
		}

		IFileManager::Get().DeleteDirectory(*DirectoryPath, false, true);

		if (!PlatformFile.DirectoryExists(*DirectoryPath))
		{
			return true;
		}

		return false;
	}
} // namespace UE::Insights::Automation::LatentCommands



	// The goal of this test is to verify that threads data can be exported from a trace
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportThreadsDataTest, TestNames::GetCommandsExportName() + TEXT("ThreadsData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportThreadsDataTest::RunTest(const FString& Parameters)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString SourceTracePath = FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Utrace/CommandsExportTest_5.4.utrace");
	const FString StoreTracePath = TEXT("CommandsExportTest_5.4.utrace");
	const FString TestResultsDirPath = TEXT("TestResults");
	const FString CmdThreadLogPath = TestResultsDirPath / TEXT("Logs/cmd_treads.log");
	const FString ExportThreadsReportPath = TestResultsDirPath / TEXT("SingleCommand/Threads.csv");
	const FString ExportThreadsTask = TEXT("TimingInsights.ExportThreads ") + ExportThreadsReportPath;
	double Timeout = 30.0;

	UTEST_TRUE(TEXT("Trace in project exists"), PlatformFile.FileExists(*SourceTracePath));
	PlatformFile.CopyFile(*StoreTracePath, *SourceTracePath);
	UTEST_TRUE(TEXT("Trace in store should exists after copy"), PlatformFile.FileExists(*StoreTracePath));

	if (PlatformFile.DirectoryExists(*TestResultsDirPath))
	{
		AddInfo(TEXT("The TestResults directory already exists. Deleting to avoid undefined behavior"));
		ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));
	}

	FString InsightsParameters = FString::Printf(TEXT("-OpenTraceFile=\"%s\" -ABSLOG=\"%s\" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd=\"%s\" -log"), *StoreTracePath, *CmdThreadLogPath, *ExportThreadsTask);
	UE::Insights::FMiscUtils::OpenUnrealInsights(*InsightsParameters);
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FVerifyExportedLinesCommand(ExportThreadsReportPath, CmdThreadLogPath, TEXT("threads"), this, Timeout));
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));

	return true;
}

// The goal of this test is to verify that timers data can be exported from a trace
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportTimersDataTest, TestNames::GetCommandsExportName() + TEXT("TimersData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportTimersDataTest::RunTest(const FString& Parameters)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString SourceTracePath = FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Utrace/CommandsExportTest_5.4.utrace");
	const FString StoreTracePath = TEXT("CommandsExportTest_5.4.utrace");
	const FString TestResultsDirPath = TEXT("TestResults");
	const FString CmdTimersLogPath = TestResultsDirPath / TEXT("Logs/cmd_timers.log");
	const FString ExportTimersReportPath = TestResultsDirPath / TEXT("SingleCommand/Timers.csv");
	const FString ExportTimersTask = TEXT("TimingInsights.ExportTimers ") + ExportTimersReportPath;
	double Timeout = 30.0;

	UTEST_TRUE(TEXT("Trace in project exists"), PlatformFile.FileExists(*SourceTracePath));
	PlatformFile.CopyFile(*StoreTracePath, *SourceTracePath);
	UTEST_TRUE(TEXT("Trace in store should exists after copy"), PlatformFile.FileExists(*StoreTracePath));

	if (PlatformFile.DirectoryExists(*TestResultsDirPath))
	{
		AddInfo(TEXT("The TestResults directory already exists. Deleting to avoid undefined behavior"));
		ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));
	}

	FString InsightsParameters = FString::Printf(TEXT("-OpenTraceFile=\"%s\" -ABSLOG=\"%s\" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd=\"%s\" -log"), *StoreTracePath, *CmdTimersLogPath, *ExportTimersTask);
	UE::Insights::FMiscUtils::OpenUnrealInsights(*InsightsParameters);
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FVerifyExportedLinesCommand(ExportTimersReportPath, CmdTimersLogPath, TEXT("timers"), this, Timeout));
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));

	return true;
}

// The goal of this test is to verify that timing events data can be exported from a trace
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportTimingEventsDataTest, TestNames::GetCommandsExportName() + TEXT("TimingEventsData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportTimingEventsDataTest::RunTest(const FString& Parameters)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString SourceTracePath = FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Utrace/CommandsExportTest_5.4.utrace");
	const FString StoreTracePath = TEXT("CommandsExportTest_5.4.utrace");
	const FString TestResultsDirPath = TEXT("TestResults");
	const FString CmdTimingEventsLogPath = TestResultsDirPath / TEXT("Logs/cmd_timing_events.log");
	const FString ExportTimingEventsReportPath = TestResultsDirPath / TEXT("SingleCommand/TimingEvents.txt");
	const FString ExportTimingEventsTask = TEXT("TimingInsights.ExportTimingEvents " + ExportTimingEventsReportPath);
	double Timeout = 30.0;

	UTEST_TRUE(TEXT("Trace in project exists"), PlatformFile.FileExists(*SourceTracePath));
	PlatformFile.CopyFile(*StoreTracePath, *SourceTracePath);
	UTEST_TRUE(TEXT("Trace in store should exists after copy"), PlatformFile.FileExists(*StoreTracePath));

	if (PlatformFile.DirectoryExists(*TestResultsDirPath))
	{
		AddInfo(TEXT("The TestResults directory already exists. Deleting to avoid undefined behavior"));
		ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));
	}

	FString InsightsParameters = FString::Printf(TEXT("-OpenTraceFile=\"%s\" -ABSLOG=\"%s\" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd=\"%s\" -log"), *StoreTracePath, *CmdTimingEventsLogPath, *ExportTimingEventsTask);
	UE::Insights::FMiscUtils::OpenUnrealInsights(*InsightsParameters);
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FVerifyExportedLinesCommand(ExportTimingEventsReportPath, CmdTimingEventsLogPath, TEXT("timing events"), this, Timeout));
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));

	return true;
}

// The goal of this test is to verify that a filtered list of timing events data can be exported from a trace
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportFilteredTimingEventsDataTest, TestNames::GetCommandsExportName() + TEXT("FilteredTimingEventsData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportFilteredTimingEventsDataTest::RunTest(const FString& Parameters)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString SourceTracePath = FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Utrace/CommandsExportTest_5.4.utrace");
	const FString StoreTracePath = TEXT("CommandsExportTest_5.4.utrace");
	const FString TestResultsDirPath = TEXT("TestResults");
	const FString CmdTimingEventsNonDefaultLogPath = TestResultsDirPath / TEXT("Logs/cmd_timing_non_default.log");
	const FString ExportTimingEventsNonDefaultReportPath = TestResultsDirPath / TEXT("SingleCommand/TimingEventsNonDefault.csv");
	const FString ExportTimingEventsBorderedTask = TEXT("TimingInsights.ExportTimingEvents " + ExportTimingEventsNonDefaultReportPath + " -columns=ThreadId,ThreadName,TimerId,TimerName,StartTime,EndTime,Duration,Depth -threads=GameThread -timers=* -startTime=10 -endTime=20");
	double Timeout = 30.0;

	UTEST_TRUE(TEXT("Trace in project exists"), PlatformFile.FileExists(*SourceTracePath));
	PlatformFile.CopyFile(*StoreTracePath, *SourceTracePath);
	UTEST_TRUE(TEXT("Trace in store should exists after copy"), PlatformFile.FileExists(*StoreTracePath));

	if (PlatformFile.DirectoryExists(*TestResultsDirPath))
	{
		AddInfo(TEXT("The TestResults directory already exists. Deleting to avoid undefined behavior"));
		ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));
	}

	FString InsightsParameters = FString::Printf(TEXT("-OpenTraceFile=\"%s\" -ABSLOG=\"%s\" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd=\"%s\" -log"), *StoreTracePath, *CmdTimingEventsNonDefaultLogPath, *ExportTimingEventsBorderedTask);
	UE::Insights::FMiscUtils::OpenUnrealInsights(*InsightsParameters);

	const TArray<FStringView> ExpectedTimingEventsBorderedElements =
	{
		TEXTVIEW("ThreadId"),
		TEXTVIEW("ThreadName"),
		TEXTVIEW("TimerId"),
		TEXTVIEW("TimerName"),
		TEXTVIEW("StartTime"),
		TEXTVIEW("EndTime"),
		TEXTVIEW("Duration"),
		TEXTVIEW("Depth"),
	};

	bool bLineFound = false;
	FInsightsTestUtils Utils(this);
	for (int i = 0; i < ExpectedTimingEventsBorderedElements.Num(); i++)
	{
		bLineFound = Utils.FileContainsString(ExportTimingEventsNonDefaultReportPath, ExpectedTimingEventsBorderedElements[i].GetData(), Timeout);
		UTEST_TRUE(FString::Printf(TEXT("Line '%s' should exists in file: '%s'"), ExpectedTimingEventsBorderedElements[i].GetData(), *ExportTimingEventsNonDefaultReportPath), bLineFound);
	}

	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FVerifyExportedLinesCommand(ExportTimingEventsNonDefaultReportPath, CmdTimingEventsNonDefaultLogPath, TEXT("timing events"), this, Timeout));
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));

	return true;
}

// The goal of this test is to verify that files with data are generated when executing multiple export commands using a response file
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportMultipleExportCommandsTest, TestNames::GetCommandsExportName() + TEXT("MultipleExportCommands"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportMultipleExportCommandsTest::RunTest(const FString& Parameters)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	const FString SourceTracePath = FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Utrace/CommandsExportTest_5.4.utrace");
	const FString SourceExportPath = FPaths::RootDir() / TEXT("EngineTest/SourceAssets/Rsp/export.rsp");
	const FString StoreTracePath = TEXT("CommandsExportTest_5.4.utrace");
	const FString LogResultExportPath = TEXT("export.rsp");
	const FString TestResultsDirPath = TEXT("TestResults");
	const FString CmdExportLogPath = TestResultsDirPath / TEXT("Logs/cmd_export.log");
	double Timeout = 30.0;

	UTEST_TRUE(TEXT("Trace in project exists"), PlatformFile.FileExists(*SourceTracePath));
	UTEST_TRUE(TEXT("Export in project exists"), PlatformFile.FileExists(*SourceExportPath));
	PlatformFile.CopyFile(*LogResultExportPath, *SourceExportPath);
	PlatformFile.CopyFile(*StoreTracePath, *SourceTracePath);
	UTEST_TRUE(TEXT("Rsp in log directory should exists after copy"), PlatformFile.FileExists(*LogResultExportPath));
	UTEST_TRUE(TEXT("Trace in store should exists after copy"), PlatformFile.FileExists(*StoreTracePath));

	if (PlatformFile.DirectoryExists(*TestResultsDirPath))
	{
		AddInfo(TEXT("The TestResults directory already exists. Deleting to avoid undefined behavior"));
		ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));
	}

	FString InsightsParameters = FString::Printf(TEXT("-OpenTraceFile=\"%s\" -ABSLOG=\"%s\" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd=\"@=%s\" -log"), *StoreTracePath, *CmdExportLogPath, *LogResultExportPath);
	UE::Insights::FMiscUtils::OpenUnrealInsights(*InsightsParameters);

	const TArray<FStringView> ExpectedThreadsElementsRsp =
	{
		TEXTVIEW("/TestResults/RSPtest/CSV/Threads_rsp.csv"),
		TEXTVIEW("/TestResults/RSPtest/TSV/Threads_rsp.tsv"),
		TEXTVIEW("/TestResults/RSPtest/TXT/Threads_rsp.txt"),
	};
	const TArray<FStringView> ExpectedTimersElementsRsp =
	{
		TEXTVIEW("/TestResults/RSPtest/CSV/Timers_rsp.csv"),
		TEXTVIEW("/TestResults/RSPtest/TSV/Timers_rsp.tsv"),
		TEXTVIEW("/TestResults/RSPtest/TXT/Timers_rsp.txt"),
	};
	const TArray<FStringView> ExpectedTimingEventsRsp =
	{
		TEXTVIEW("/TestResults/RSPtest/CSV/TimingEvents_rsp.csv"),
		TEXTVIEW("/TestResults/RSPtest/TSV/TimingEvents_rsp.tsv"),
		TEXTVIEW("/TestResults/RSPtest/TXT/TimingEvents_rsp.txt"),
	};
	const TMap<FStringView, TArray<FStringView>> ExpectedElementsRspMap =
	{
		{TEXTVIEW("threads"), ExpectedThreadsElementsRsp},
		{TEXTVIEW("timers"), ExpectedTimersElementsRsp},
		{TEXTVIEW("timing events"), ExpectedTimingEventsRsp},
	};

	bool bLineFound = false;
	FInsightsTestUtils Utils(this);
	for (const auto& [Element, ExpectedElementsRsp] : ExpectedElementsRspMap)
	{
		for (int i = 0; i < ExpectedElementsRsp.Num(); i++)
		{
			bLineFound = Utils.FileContainsString(CmdExportLogPath, ExpectedElementsRsp[i].GetData(), Timeout);
			UTEST_TRUE(FString::Printf(TEXT("Line '%s' should exists in file: '%s'"), ExpectedElementsRsp[i].GetData(), *CmdExportLogPath), bLineFound);
			ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FVerifyExportedLinesCommand(ExpectedElementsRsp[i].GetData(), CmdExportLogPath, Element.GetData(), this, Timeout));
		}
	}
	ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(PlatformFile, TestResultsDirPath, this, Timeout));

	return true;
}

namespace NetworkingExport
{
	const TCHAR* const TraceWithoutNetworkData = TEXT("EngineTest/SourceAssets/Utrace/CommandsExportTest_5.4.utrace");
	// Listen server with a single connection (id 1) that has only outgoing packets.
	const TCHAR* const TraceWithNetworkData = TEXT("EngineTest/SourceAssets/Utrace/r425_win64_game_13649855.utrace");
	const TCHAR* const TestResultsDirPath = TEXT("TestResults");
	const TCHAR* const CmdLogPath = TEXT("TestResults/Logs/cmd_networking.log");
	// Analysis of the network trace takes about 25 seconds.
	const double Timeout = 120.0;

	// Runs ExportTask in a separate Insights process and waits until its scheduled commands have finished.
	bool RunExport(FAutomationTestBase& Test, const TCHAR* TracePath, const FString& ExportTask)
	{
		const FString SourceTracePath = FPaths::ConvertRelativePathToFull(FPaths::RootDir() / TracePath);
		if (!Test.TestTrue(TEXT("Trace in project exists"), FPaths::FileExists(SourceTracePath)))
		{
			return false;
		}
		IFileManager::Get().DeleteDirectory(TestResultsDirPath, false, true);
		if (!Test.TestFalse(TEXT("Results of an earlier run are deleted"), IFileManager::Get().DirectoryExists(TestResultsDirPath)))
		{
			return false;
		}

		const FString InsightsParameters = FString::Printf(TEXT("-OpenTraceFile=\"%s\" -ABSLOG=\"%s\" -AutoQuit -NoUI -ExecOnAnalysisCompleteCmd=\"%s\" -log"), *SourceTracePath, CmdLogPath, *ExportTask);
		UE::Insights::FMiscUtils::OpenUnrealInsights(*InsightsParameters);

		FInsightsTestUtils Utils(&Test);
		return Test.TestTrue(TEXT("Exported commands finished"), Utils.FileContainsString(CmdLogPath, TEXT("Commands executed in"), Timeout));
	}

	bool LogContains(FAutomationTestBase& Test, const FString& ExpectedLogLine)
	{
		FInsightsTestUtils Utils(&Test);
		return Test.TestTrue(FString::Printf(TEXT("Line '%s' should exist in file: '%s'"), *ExpectedLogLine, CmdLogPath), Utils.FileContainsString(CmdLogPath, ExpectedLogLine, 1.0));
	}

	void DeleteTestResults(FAutomationTestBase& Test)
	{
		ADD_LATENT_AUTOMATION_COMMAND(LatentCommands::FDeleteDirectoryCommand(FPlatformFileManager::Get().GetPlatformFile(), TestResultsDirPath, &Test, Timeout));
	}

	// Checks that the export logs ExpectedLogLine and writes no file.
	bool RunExpectingError(FAutomationTestBase& Test, const TCHAR* TracePath, const FString& CommandName, const FString& ExportArgs, const FString& ReportPath, const FString& ExpectedLogLine)
	{
		if (RunExport(Test, TracePath, CommandName + TEXT(" ") + ExportArgs))
		{
			LogContains(Test, ExpectedLogLine);
			Test.TestFalse(TEXT("No export file is written"), !ReportPath.IsEmpty() && FPaths::FileExists(ReportPath));
		}
		DeleteTestResults(Test);
		return true;
	}

	// Checks that the export on the network trace writes ExpectedRowCount rows under ExpectedHeader, one of them ExpectedRow. The command log stays readable until the latent cleanup runs.
	bool RunExpectingSuccess(FAutomationTestBase& Test, const FString& CommandName, const FString& ReportPath, const FString& ExportArgs, const FString& ExpectedHeader, int32 ExpectedRowCount, const FString& ExpectedRow)
	{
		if (RunExport(Test, TraceWithNetworkData, FString::Printf(TEXT("%s %s %s"), *CommandName, *ReportPath, *ExportArgs)))
		{
			LogContains(Test, FString::Printf(TEXT("%s: wrote %d rows to \"%s\"."), *CommandName, ExpectedRowCount, *ReportPath));

			TArray<FString> Lines;
			if (Test.TestTrue(TEXT("Export file is written"), FFileHelper::LoadFileToStringArray(Lines, *ReportPath)) && Test.TestTrue(TEXT("Export file has a header"), Lines.Num() > 0))
			{
				Test.TestEqual(TEXT("CSV header"), Lines[0], ExpectedHeader);
				Test.TestEqual(TEXT("CSV row count"), Lines.Num() - 1, ExpectedRowCount);
				Test.TestTrue(FString::Printf(TEXT("CSV contains row '%s'"), *ExpectedRow), Lines.Contains(ExpectedRow));
			}
		}
		DeleteTestResults(Test);
		return true;
	}
} // namespace UE::Insights::Automation::NetworkingExport

// The goal of this test is to verify that the network waste export reports a trace without network data and writes nothing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportNetWasteWithoutNetworkDataTest, TestNames::GetCommandsExportName() + TEXT("NetWasteWithoutNetworkData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportNetWasteWithoutNetworkDataTest::RunTest(const FString& Parameters)
{
	const FString ReportPath = TEXT("TestResults/SingleCommand/NetWaste.csv");
	return NetworkingExport::RunExpectingError(*this, NetworkingExport::TraceWithoutNetworkData, TEXT("NetworkingInsights.ExportNetWaste"), ReportPath, ReportPath, TEXT("NetworkingInsights.ExportNetWaste: trace has no network data."));
}

// The goal of this test is to verify that the network waste export rejects a missing output filename
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportNetWasteMissingFilenameTest, TestNames::GetCommandsExportName() + TEXT("NetWasteMissingFilename"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportNetWasteMissingFilenameTest::RunTest(const FString& Parameters)
{
	return NetworkingExport::RunExpectingError(*this, NetworkingExport::TraceWithoutNetworkData, TEXT("NetworkingInsights.ExportNetWaste"), FString(), FString(), TEXT("NetworkingInsights.ExportNetWaste: missing output filename."));
}

// The goal of this test is to verify that the packet export rejects an option given in place of the output filename and writes nothing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportPacketsOptionWithoutFilenameTest, TestNames::GetCommandsExportName() + TEXT("PacketsOptionWithoutFilename"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportPacketsOptionWithoutFilenameTest::RunTest(const FString& Parameters)
{
	return NetworkingExport::RunExpectingError(*this, NetworkingExport::TraceWithoutNetworkData, TEXT("NetworkingInsights.ExportPackets"), TEXT("-connection=1"), TEXT("-connection=1"), TEXT("NetworkingInsights.ExportPackets: missing output filename."));
}

// The goal of this test is to verify that the packet export reports a trace without network data and writes nothing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportPacketsWithoutNetworkDataTest, TestNames::GetCommandsExportName() + TEXT("PacketsWithoutNetworkData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportPacketsWithoutNetworkDataTest::RunTest(const FString& Parameters)
{
	const FString ReportPath = TEXT("TestResults/SingleCommand/Packets.csv");
	return NetworkingExport::RunExpectingError(*this, NetworkingExport::TraceWithoutNetworkData, TEXT("NetworkingInsights.ExportPackets"), ReportPath + TEXT(" -minSizeBits=100 -droppedOnly"), ReportPath, TEXT("NetworkingInsights.ExportPackets: trace has no network data."));
}

// The goal of this test is to verify that the packet content export rejects a non-numeric sequence
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportPacketContentInvalidSequenceTest, TestNames::GetCommandsExportName() + TEXT("PacketContentInvalidSequence"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportPacketContentInvalidSequenceTest::RunTest(const FString& Parameters)
{
	const FString ReportPath = TEXT("TestResults/SingleCommand/PacketContent.csv");
	return NetworkingExport::RunExpectingError(*this, NetworkingExport::TraceWithoutNetworkData, TEXT("NetworkingInsights.ExportPacketContent"), ReportPath + TEXT(" -sequence=abc"), ReportPath,
		TEXT("NetworkingInsights.ExportPacketContent: invalid value in -sequence=abc (expected an unsigned integer no greater than 4294967295)."));
}

// The goal of this test is to verify that the packet export writes one row per packet of a trace with network data
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportPacketsDataTest, TestNames::GetCommandsExportName() + TEXT("PacketsData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportPacketsDataTest::RunTest(const FString& Parameters)
{
	return NetworkingExport::RunExpectingSuccess(*this, TEXT("NetworkingInsights.ExportPackets"), TEXT("TestResults/SingleCommand/Packets.csv"), FString(),
		TEXT("ConnectionId,ConnectionIndex,ConnectionName,ConnectionAddress,Mode,PacketIndex,SequenceNumber,TimeStamp,ContentSizeBits,DeliveryStatus,ConnectionState,EventCount"), 21867,
		TEXT("1,0,\"\",\"\",outgoing,0,289,28.157241,243,Delivered,Invalid,3"));
}

// The goal of this test is to verify that the packet export accepts -gameInstance and -gameInstanceIndex filters that match the same game instance
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportPacketsGameInstanceIndexDataTest, TestNames::GetCommandsExportName() + TEXT("PacketsGameInstanceIndexData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportPacketsGameInstanceIndexDataTest::RunTest(const FString& Parameters)
{
	return NetworkingExport::RunExpectingSuccess(*this, TEXT("NetworkingInsights.ExportPackets"), TEXT("TestResults/SingleCommand/Packets.csv"), TEXT("-gameInstance=80 -gameInstanceIndex=0"),
		TEXT("ConnectionId,ConnectionIndex,ConnectionName,ConnectionAddress,Mode,PacketIndex,SequenceNumber,TimeStamp,ContentSizeBits,DeliveryStatus,ConnectionState,EventCount"), 21867,
		TEXT("1,0,\"\",\"\",outgoing,0,289,28.157241,243,Delivered,Invalid,3"));
}

// The goal of this test is to verify that the net stats export reports a -gameInstanceIndex filter that matches no game instance and writes nothing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportNetStatsUnknownGameInstanceIndexTest, TestNames::GetCommandsExportName() + TEXT("NetStatsUnknownGameInstanceIndex"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportNetStatsUnknownGameInstanceIndexTest::RunTest(const FString& Parameters)
{
	const FString ReportPath = TEXT("TestResults/SingleCommand/NetStats.csv");
	return NetworkingExport::RunExpectingError(*this, NetworkingExport::TraceWithNetworkData, TEXT("NetworkingInsights.ExportNetStats"), ReportPath + TEXT(" -gameInstanceIndex=5"), ReportPath,
		TEXT("NetworkingInsights.ExportNetStats: no game instance matches -gameInstanceIndex=5. Available game instances: [80 (index 0, 1.625 s to 338.266)]."));
}

// The goal of this test is to verify that the net stats export reports -gameInstance and -gameInstanceIndex filters that name different game instances and writes nothing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportNetStatsMismatchedGameInstanceTest, TestNames::GetCommandsExportName() + TEXT("NetStatsMismatchedGameInstance"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportNetStatsMismatchedGameInstanceTest::RunTest(const FString& Parameters)
{
	const FString ReportPath = TEXT("TestResults/SingleCommand/NetStats.csv");
	return NetworkingExport::RunExpectingError(*this, NetworkingExport::TraceWithNetworkData, TEXT("NetworkingInsights.ExportNetStats"), ReportPath + TEXT(" -gameInstance=80 -gameInstanceIndex=1"), ReportPath,
		TEXT("NetworkingInsights.ExportNetStats: no game instance matches -gameInstance=80 -gameInstanceIndex=1. Available game instances: [80 (index 0, 1.625 s to 338.266)]."));
}

// The goal of this test is to verify that the packet content export writes the events of the packet with the requested sequence
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportPacketContentDataTest, TestNames::GetCommandsExportName() + TEXT("PacketContentData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportPacketContentDataTest::RunTest(const FString& Parameters)
{
	NetworkingExport::RunExpectingSuccess(*this, TEXT("NetworkingInsights.ExportPacketContent"), TEXT("TestResults/SingleCommand/PacketContent.csv"), TEXT("-connection=1 -mode=outgoing -sequence=293"),
		TEXT("EventIndex,Level,Name,ObjectName,NetId,StartPos,EndPos,Bits,ChannelIndex,BunchSeq,Reliable,Open,Close,Partial,PartialInitial,PartialFinal,CommitInjectDepth,IsCommitSummary"), 76,
		TEXT("6,1,\"ShooterPlayerController\",\"ShooterPlayerController\",2,1522,1689,167,,,,,,,,,0,0"));
	NetworkingExport::LogContains(*this, TEXT("NetworkingInsights.ExportPacketContent: connection 1 (index 0), outgoing packet 4 (sequence 293): 4424 content bits, Delivered."));
	return true;
}

// The goal of this test is to verify that the net stats export accepts a -connection filter that matches a connection
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportNetStatsConnectionDataTest, TestNames::GetCommandsExportName() + TEXT("NetStatsConnectionData"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportNetStatsConnectionDataTest::RunTest(const FString& Parameters)
{
	return NetworkingExport::RunExpectingSuccess(*this, TEXT("NetworkingInsights.ExportNetStats"), TEXT("TestResults/SingleCommand/NetStats.csv"), TEXT("-connection=1"),
		TEXT("EventTypeIndex,Name,Level,TotalInclusiveBits,TotalExclusiveBits,InstanceCount,ConnectionCount"), 101,
		TEXT("0,\"PacketHeaderAndInfo\",0,1661870,1661870,21867,1"));
}

// The goal of this test is to verify that the net stats export reports a -connection filter that matches no connection and writes nothing
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandsExportNetStatsUnknownConnectionTest, TestNames::GetCommandsExportName() + TEXT("NetStatsUnknownConnection"), EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
bool FCommandsExportNetStatsUnknownConnectionTest::RunTest(const FString& Parameters)
{
	const FString ReportPath = TEXT("TestResults/SingleCommand/NetStats.csv");
	return NetworkingExport::RunExpectingError(*this, NetworkingExport::TraceWithNetworkData, TEXT("NetworkingInsights.ExportNetStats"), ReportPath + TEXT(" -connection=999"), ReportPath,
		TEXT("NetworkingInsights.ExportNetStats: no connection matches -connection=999. Available connection ids: [1 (unnamed, index 0)]."));
}

#endif //WITH_AUTOMATION_TESTS

} //namespace UE::Insights::Automation