// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutomationPassJournal.h"
#include "AutomationReport.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutomationPassJournalFoldTest,
	"TestFramework.Automation.Controller.PassJournal.FoldMatchesRender",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAutomationPassJournalFoldTest::RunTest(const FString& Parameters)
{
	const FString ReportPath = FPaths::AutomationTransientDir() / TEXT("PassJournalTest") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*ReportPath, false, true); };

	// Renders the document with the stamp and record number zeroed, for a case-sensitive text comparison (TestEqual folds case).
	auto RenderWithoutStamp = [](FAutomatedTestPassResults& Results)
	{
		FString Json;
		Results.ToJson(Json);
		Results.ReportCreatedOn = FDateTime(0);
		Results.JournalSeq = 0;
		Json.Reset();
		FJsonObjectConverter::UStructToJsonObjectString(Results, Json);
		return Json;
	};

	TArray<IAutomationReportPtr> Reports;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAutomationTestInfo Info(FString::Printf(TEXT("Test %d"), Index),
			FString::Printf(TEXT("TestFramework.Automation.Controller.PassJournal.Fake.Test%d"), Index), TEXT("Fake"), EAutomationTestFlags::EditorContext, 1);
		Reports.Add(MakeShared<FAutomationReport>(Info));
	}

	// The pass as the controller holds it, mutated through the struct's own API.
	FAutomatedTestPassResults Expected;
	Expected.IsRequired = true;
	for (const IAutomationReportPtr& Report : Reports)
	{
		Expected.AddTestResult(Report);
	}
	FAutomationDeviceInfo Device;
	Device.DeviceName = TEXT("Device");
	Device.Instance = FGuid::NewGuid();
	Device.Platform = TEXT("Platform");
	Expected.Devices.Add(Device);
	Expected.JournalPassId = TEXT("pass-a");

	FAutomationPassJournal Journal;
	TestTrue(TEXT("journal opens"), Journal.Open(ReportPath, false));
	TestTrue(TEXT("header written"), Journal.WriteHeader(FAutomationPassJournal::MakeHeader(Expected, ReportPath)));
	TestTrue(TEXT("device written"), Journal.WriteDevice(Device));

	// Test 0 runs to a warning success with one comparison artifact.
	Expected.UpdateTestResultStatus(Reports[0], EAutomationState::InProcess);
	{
		FAutomatedTestResult& Started = Expected.GetTestResult(Reports[0]);
		Started.DeviceInstance = { Device.Instance.ToString() };
		FAutomationPassJournalTestStarted Record;
		Record.FullTestPath = Started.FullTestPath;
		Record.DeviceInstance = Started.DeviceInstance;
		Record.DateTime = Started.DateTime;
		TestTrue(TEXT("testStarted written"), Journal.WriteTestStarted(Record));
	}
	Expected.UpdateTestResultStatus(Reports[0], EAutomationState::Success, true);
	{
		FAutomatedTestResult& Completed = Expected.GetTestResult(Reports[0]);
		Completed.AddEvent(EAutomationEventType::Warning, TEXT("warning"));
		Completed.Duration = 1.5f;
		TMap<FString, FString> Files;
		Files.Add(ComparisonFileTypes::Unapproved, TEXT("imageCompare/1/Shot/Incoming.png"));
		Files.Add(ComparisonFileTypes::Difference, TEXT("imageCompare/1/Shot/Delta.png"));
		FAutomationArtifact Artifact(FGuid::NewGuid(), TEXT("Shot"), EAutomationArtifactType::Comparison, TMap<FString, FString>());
		Artifact.Files = Files;
		Completed.SetArtifacts({ Artifact });
		Expected.TotalDuration += Completed.Duration;
		Expected.ComparisonExported = true;
		Expected.ComparisonExportDirectory = ReportPath / TEXT("imageCompare/1");
		// A standalone export record with a decoy directory, then the result carrying the real one: the fold must take the latter.
		TestTrue(TEXT("comparisonExport written on its own, as the seeding does"), Journal.WriteComparisonExport(ReportPath / TEXT("imageCompare/seeded")));
		TestTrue(TEXT("testResult written with the export it completed"), Journal.WriteTestResult(Completed, Expected.TotalDuration, &Expected.ComparisonExportDirectory));
	}

	// Test 1 is in flight when the pass is cut; test 2 never starts.
	Expected.UpdateTestResultStatus(Reports[1], EAutomationState::InProcess);
	{
		FAutomatedTestResult& Started = Expected.GetTestResult(Reports[1]);
		Started.DeviceInstance = { Device.Instance.ToString() };
		FAutomationPassJournalTestStarted Record;
		Record.FullTestPath = Started.FullTestPath;
		Record.DeviceInstance = Started.DeviceInstance;
		Record.DateTime = Started.DateTime;
		TestTrue(TEXT("second testStarted written"), Journal.WriteTestStarted(Record));
	}
	TestTrue(TEXT("snapshot marker written"), Journal.WriteSnapshot(TEXT("index.json")));
	const int32 WrittenSeq = Journal.GetLastSeq();
	Journal.Close();

	FAutomatedTestPassResults Folded;
	Folded.IsRequired = true;
	int32 LastSeq = 0;
	int32 Dropped = 0;
	TestTrue(TEXT("journal folds"), FAutomationPassJournal::Load(ReportPath, Folded, LastSeq, &Dropped));
	TestEqual(TEXT("no dropped lines"), Dropped, 0);
	TestEqual(TEXT("last seq"), LastSeq, WrittenSeq);
	TestEqual(TEXT("three tests"), Folded.Tests.Num(), 3);
	TestEqual(TEXT("one device"), Folded.Devices.Num(), 1);
	TestEqual(TEXT("counters: succeeded with warnings"), Folded.SucceededWithWarnings, 1);
	TestEqual(TEXT("counters: in process"), Folded.InProcess, 1);
	TestEqual(TEXT("counters: not run"), Folded.NotRun, 1);
	TestEqualSensitive(TEXT("fold renders the same document"), RenderWithoutStamp(Folded), RenderWithoutStamp(Expected));
	{
		int32 Missing0 = 0;
		// The journal alone, looked up by path: the finished test, the in-flight test, and no unknown path.
		TestTrue(TEXT("the journal alone folds"), FAutomationPassJournal::Load(ReportPath, Folded, LastSeq, &Dropped, &Missing0));
		const FAutomatedTestResult* Finished = Folded.FindTestResult(Reports[0]->GetFullTestPath());
		const FAutomatedTestResult* InFlight = Folded.FindTestResult(Reports[1]->GetFullTestPath());
		TestTrue(TEXT("the finished test is found with its state"), Finished && Finished->State == EAutomationState::Success);
		TestTrue(TEXT("the in-flight test is found in flight"), InFlight && InFlight->State == EAutomationState::InProcess);
		TestTrue(TEXT("an unknown path is not found"), Folded.FindTestResult(TEXT("TestFramework.Automation.Controller.PassJournal.Fake.None")) == nullptr);
		TestTrue(TEXT("the export is folded"), Folded.ComparisonExported);
		// A snapshot that names no record is replayed from the beginning; it keeps what only it knows and takes the journal's identity.
		FAutomatedTestPassResults Legacy = Expected;
		Legacy.JournalSeq = 0;
		Legacy.JournalPassId.Reset();
		FAutomationTestInfo ExtraInfo(TEXT("Test 9"), TEXT("TestFramework.Automation.Controller.PassJournal.Fake.Test9"), TEXT("Fake"), EAutomationTestFlags::EditorContext, 1);
		IAutomationReportPtr ExtraReport = MakeShared<FAutomationReport>(ExtraInfo);
		Legacy.AddTestResult(ExtraReport);
		Legacy.UpdateTestResultStatus(ExtraReport, EAutomationState::Success);
		TestTrue(TEXT("a snapshot that names no record is replayed from the beginning"), FAutomationPassJournal::Replay(ReportPath, Legacy, 0, LastSeq, &Dropped, &Missing0));
		TestEqual(TEXT("replay from the beginning holds the journal's tests and the snapshot's own"), Legacy.Tests.Num(), Expected.Tests.Num() + 1);
		const FAutomatedTestResult* Survivor = Legacy.FindTestResult(ExtraReport->GetFullTestPath());
		TestTrue(TEXT("the finished test only the snapshot knew survives"), Survivor && Survivor->State == EAutomationState::Success);
		TestEqualSensitive(TEXT("the snapshot takes the journal's identity"), Legacy.JournalPassId, FString(TEXT("pass-a")));
		const FAutomatedTestResult* Refolded = Legacy.FindTestResult(Reports[0]->GetFullTestPath());
		if (TestNotNull(TEXT("the journal's first test is folded"), Refolded))
		{
			TestEqual(TEXT("the journal's own tests fold as before"), Refolded->Duration, Expected.GetTestResult(Reports[0]).Duration);
		}
	}
	FString PassId;
	TestTrue(TEXT("the pass id is read from the header"), FAutomationPassJournal::ReadPassId(ReportPath, PassId));
	TestEqualSensitive(TEXT("the pass id is the one the header carried"), PassId, FString(TEXT("pass-a")));
	TestEqualSensitive(TEXT("the fold carries the pass id"), Folded.JournalPassId, FString(TEXT("pass-a")));

	// An unknown type from a newer writer and a torn last line: the unknown type counts in the sequence, the torn line is dropped.
	const FString JournalPath = FAutomationPassJournal::GetPath(ReportPath);
	FString Contents;
	FFileHelper::LoadFileToString(Contents, *JournalPath);
	Contents += TEXT("{\"type\":\"benchmark\",\"seq\":8,\"benchmark\":{\"fps\":60}}\n");
	Contents += TEXT("{\"type\":\"testResult\",\"seq\":9,\"testResult\":{\"fullTestPath\":\"TestFramework.Automation.Controller.PassJournal.Fake.Test2\",\"state\":\"Succ");
	FFileHelper::SaveStringToFile(Contents, *JournalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

	FAutomatedTestPassResults Refolded;
	Refolded.IsRequired = true;
	TestTrue(TEXT("journal with a torn line folds"), FAutomationPassJournal::Load(ReportPath, Refolded, LastSeq, &Dropped));
	TestEqual(TEXT("the torn line is dropped"), Dropped, 1);
	TestEqual(TEXT("the unknown type is skipped but counted in seq"), LastSeq, 8);
	TestEqualSensitive(TEXT("the torn line changed nothing"), RenderWithoutStamp(Refolded), RenderWithoutStamp(Expected));

	// A relaunch appends after a torn line; the fragment is terminated so the next record stays whole.
	{
		FAutomationPassJournal Resumed;
		TestTrue(TEXT("journal reopens for append"), Resumed.Open(ReportPath, true, LastSeq));
		Expected.UpdateTestResultStatus(Reports[2], EAutomationState::Success);
		FAutomatedTestResult& Finished = Expected.GetTestResult(Reports[2]);
		Finished.Duration = 2.0f;
		Expected.TotalDuration += Finished.Duration;
		TestTrue(TEXT("testResult appended after the torn line"), Resumed.WriteTestResult(Finished, Expected.TotalDuration));
		TestEqual(TEXT("sequence continues after the last record read"), Resumed.GetLastSeq(), LastSeq + 1);
		Resumed.Close();
	}
	FAutomatedTestPassResults Continued;
	Continued.IsRequired = true;
	TestTrue(TEXT("journal folds after the resumed append"), FAutomationPassJournal::Load(ReportPath, Continued, LastSeq, &Dropped));
	TestEqual(TEXT("only the torn line is dropped"), Dropped, 1);
	TestEqual(TEXT("last seq is the resumed record"), LastSeq, 9);
	TestEqualSensitive(TEXT("the resumed record folds in"), RenderWithoutStamp(Continued), RenderWithoutStamp(Expected));

	// A record in the shape Gauntlet writes after a crash folds like the controller's own.
	{
		const FString GauntletLine = FString::Printf(TEXT("{\"type\":\"testResult\",\"seq\":10,\"testResult\":{\"testDisplayName\":\"Test 1\",\"fullTestPath\":\"%s\",\"tags\":[],")
			TEXT("\"state\":\"Fail\",\"deviceInstance\":[\"%s\"],\"duration\":0,\"dateTime\":\"2026.10.28-19.33.36\",\"warnings\":0,\"errors\":1,\"artifacts\":[],")
			TEXT("\"entries\":[{\"event\":{\"type\":\"Error\",\"message\":\"Engine crashed. No callstack could be found in the log.\"},\"lineNumber\":0,\"timestamp\":\"2026.10.28-19.33.39\"}]}}\n"),
			*Reports[1]->GetFullTestPath(), *Device.Instance.ToString());
		FFileHelper::LoadFileToString(Contents, *JournalPath);
		Contents += GauntletLine;
		FFileHelper::SaveStringToFile(Contents, *JournalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

		FAutomatedTestPassResults Corrected;
		Corrected.IsRequired = true;
		if (!TestTrue(TEXT("journal with a Gauntlet record folds"), FAutomationPassJournal::Load(ReportPath, Corrected, LastSeq, &Dropped)) || Corrected.FindTestResult(Reports[1]->GetFullTestPath()) == nullptr)
		{
			AddError(TEXT("the journal with a Gauntlet record did not fold; the assertions that follow cannot run"));
			return false;
		}
		TestEqual(TEXT("the Gauntlet record is the last seq"), LastSeq, 10);
		const FAutomatedTestResult& Crashed = Corrected.GetTestResult(Reports[1]);
		TestTrue(TEXT("Gauntlet's state is folded"), Crashed.State == EAutomationState::Fail);
		TestEqual(TEXT("Gauntlet's error count is folded"), Crashed.GetErrorTotal(), 1);
		TestTrue(TEXT("Gauntlet's error entry is folded"), Crashed.GetEntries().ContainsByPredicate([](const FAutomationExecutionEntry& Entry) { return Entry.Event.Message.Contains(TEXT("Engine crashed")); }));
		TestEqual(TEXT("counters follow the folded states: failed"), Corrected.Failed, 1);
		TestEqual(TEXT("counters follow the folded states: in process"), Corrected.InProcess, 0);
	}

	// A record that was never written leaves a gap; the fold reports the missing numbers.
	{
		FAutomatedTestPassResults WithGap;
		WithGap.IsRequired = true;
		int32 Missing = -1;
		TestTrue(TEXT("complete journal folds"), FAutomationPassJournal::Load(ReportPath, WithGap, LastSeq, &Dropped, &Missing));
		TestEqual(TEXT("no record missing from a complete sequence"), Missing, 0);
		FFileHelper::LoadFileToString(Contents, *JournalPath);
		Contents += TEXT("{\"type\":\"snapshot\",\"seq\":13,\"snapshot\":{\"seq\":12,\"file\":\"index.json\"}}\n");
		FFileHelper::SaveStringToFile(Contents, *JournalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		TestTrue(TEXT("journal with a gap folds"), FAutomationPassJournal::Load(ReportPath, WithGap, LastSeq, &Dropped, &Missing));
		TestEqual(TEXT("last seq includes the record after the gap"), LastSeq, 13);
		TestEqual(TEXT("two numbers are missing"), Missing, 2);
		TestEqual(TEXT("the pass total comes from the last record that carried one"), WithGap.TotalDuration, Expected.TotalDuration);

		// A payload that does not import counts as a dropped line; its total is not taken and its number stays missing.
		TestTrue(TEXT("the journal is read back before the record with the dropped payload is appended"), FFileHelper::LoadFileToString(Contents, *JournalPath));
		Contents += TEXT("{\"type\":\"testResult\",\"seq\":11,\"passDuration\":999,\"testResult\":{\"fullTestPath\":\"\"}}\n");
		TestTrue(TEXT("the record with the dropped payload is written"), FFileHelper::SaveStringToFile(Contents, *JournalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		TestTrue(TEXT("journal with a dropped payload folds"), FAutomationPassJournal::Load(ReportPath, WithGap, LastSeq, &Dropped, &Missing));
		TestEqual(TEXT("the dropped payload counts as an unreadable line, after the torn line"), Dropped, 2);
		TestEqual(TEXT("the dropped record's total is not the pass total"), WithGap.TotalDuration, Expected.TotalDuration);
		TestEqual(TEXT("the dropped record leaves its number missing"), Missing, 2);

		// A snapshot rendered at record 9 replays 10 and 13 only; the result equals the full fold.
		FAutomatedTestPassResults Snapshot = Continued;
		Snapshot.JournalSeq = 9;
		TestTrue(TEXT("replay onto the snapshot"), FAutomationPassJournal::Replay(ReportPath, Snapshot, 9, LastSeq, &Dropped, &Missing));
		TestEqual(TEXT("replay reads to the last record"), LastSeq, 13);
		TestEqual(TEXT("replay counts the gap above the snapshot only"), Missing, 2);
		TestEqual(TEXT("replay tracks the last record"), Snapshot.JournalSeq, 13);
		TestEqualSensitive(TEXT("snapshot plus replay equals the full fold"), RenderWithoutStamp(Snapshot), RenderWithoutStamp(WithGap));

		// A snapshot rendered after the journal's last record is complete on its own: nothing is replayed over it.
		FAutomatedTestPassResults Newer = WithGap;
		Newer.JournalSeq = 20;
		if (TestNotNull(TEXT("the gap fold holds the second test"), Newer.FindTestResult(Reports[1]->GetFullTestPath())))
		{
			Newer.GetTestResult(Reports[1]).Duration = 42.0f;
			TestTrue(TEXT("replay onto a newer snapshot"), FAutomationPassJournal::Replay(ReportPath, Newer, 20, LastSeq, &Dropped, &Missing));
			TestEqual(TEXT("nothing is missing above a newer snapshot"), Missing, 0);
			TestEqual(TEXT("the newer snapshot's state stands"), Newer.GetTestResult(Reports[1]).Duration, 42.0f);
			TestEqual(TEXT("the newer snapshot keeps its record number"), Newer.JournalSeq, 20);
		}

		// Replay without a journal fails and leaves the snapshot alone.
		FAutomatedTestPassResults Alone = WithGap;
		TestFalse(TEXT("replay without a journal fails"), FAutomationPassJournal::Replay(ReportPath / TEXT("nowhere"), Alone, 1, LastSeq, &Dropped, &Missing));
		TestEqualSensitive(TEXT("replay without a journal changes nothing"), RenderWithoutStamp(Alone), RenderWithoutStamp(WithGap));

		// A relaunch writes a header after the snapshot; replay merges the tests it plans that the snapshot does not know.
		FFileHelper::LoadFileToString(Contents, *JournalPath);
		Contents += TEXT("{\"type\":\"header\",\"seq\":14,\"header\":{\"formatVersion\":1,\"startedOn\":\"2026.10.29-19.00.00\",\"reportExportPath\":\"Report\",\"devices\":[],")
			TEXT("\"plannedTests\":[{\"testDisplayName\":\"Test 3\",\"fullTestPath\":\"TestFramework.Automation.Controller.PassJournal.Fake.Test3\",\"tags\":[]}]}}\n");
		FFileHelper::SaveStringToFile(Contents, *JournalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		FAutomatedTestPassResults Grown = WithGap;
		Grown.JournalSeq = 13;
		TestTrue(TEXT("replay over a relaunch header"), FAutomationPassJournal::Replay(ReportPath, Grown, 13, LastSeq, &Dropped, &Missing));
		TestEqual(TEXT("the relaunch header's new test is planned"), Grown.Tests.Num(), WithGap.Tests.Num() + 1);
		TestEqual(TEXT("the new test is not run"), Grown.NotRun, WithGap.NotRun + 1);
	}

	// A journal without a header is refused and leaves the caller's state as it was.
	TestTrue(TEXT("a headerless journal is written"), FFileHelper::SaveStringToFile(TEXT("{\"type\":\"snapshot\",\"seq\":1,\"snapshot\":{\"seq\":1,\"file\":\"index.json\"}}\n"), *JournalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	FAutomatedTestPassResults Untouched = Expected;
	TestFalse(TEXT("headerless journal is refused"), FAutomationPassJournal::Load(ReportPath, Untouched, LastSeq, &Dropped));
	TestEqual(TEXT("caller state untouched: every test is still there"), Untouched.Tests.Num(), Expected.Tests.Num());
	TestEqualSensitive(TEXT("caller state untouched: the document is the same"), RenderWithoutStamp(Untouched), RenderWithoutStamp(Expected));
	TestFalse(TEXT("a headerless journal yields no pass id"), FAutomationPassJournal::ReadPassId(ReportPath, PassId));

	// A torn first line followed by a relaunch's header still yields the pass id.
	FFileHelper::SaveStringToFile(TEXT("{\"type\":\"header\",\"seq\":1,\"header\":{\"formatVersion\":1,\"pas\n")
		TEXT("{\"type\":\"header\",\"seq\":2,\"header\":{\"formatVersion\":1,\"passId\":\"pass-b\",\"startedOn\":\"2026.10.30-17.00.00\",\"reportExportPath\":\"Report\",\"devices\":[],\"plannedTests\":[]}}\n"),
		*JournalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	TestTrue(TEXT("the header after a torn first line is read"), FAutomationPassJournal::ReadPassId(ReportPath, PassId));
	TestEqualSensitive(TEXT("its pass id is returned"), PassId, FString(TEXT("pass-b")));

	// An edited journal with a byte order mark and CRLF line ends still reads.
	TestTrue(TEXT("a journal with a BOM and CRLF line ends is written"), FFileHelper::SaveStringToFile(TEXT("{\"type\":\"header\",\"seq\":1,\"header\":{\"formatVersion\":1,\"passId\":\"pass-c\",\"plannedTests\":[]}}\r\n"), *JournalPath, FFileHelper::EEncodingOptions::ForceUTF8));
	TestTrue(TEXT("its header is read"), FAutomationPassJournal::ReadPassId(ReportPath, PassId));
	TestEqualSensitive(TEXT("its pass id is returned through the byte order mark"), PassId, FString(TEXT("pass-c")));

	// Abandon closes the journal and sets its file aside; a later record is refused but still takes a number.
	{
		const FString FaultPath = ReportPath / TEXT("Faulted");
		FAutomationPassJournal Faulted;
		TestTrue(TEXT("a journal opens for the faulted pass"), Faulted.Open(FaultPath, false));
		TestTrue(TEXT("its header is written"), Faulted.WriteHeader(FAutomationPassJournal::MakeHeader(Expected, FaultPath)));
		const int32 SeqBeforeAbandon = Faulted.GetLastSeq();
		// Two journals are set aside in this test: this one and the held one below.
		AddExpectedError(TEXT("was set aside; index.json carries the pass from here"), EAutomationExpectedErrorFlags::Contains, 2);
		Faulted.Abandon();
		TestFalse(TEXT("the abandoned journal is closed"), Faulted.IsOpen());
		TestFalse(TEXT("the abandoned journal left its path"), FPaths::FileExists(FAutomationPassJournal::GetPath(FaultPath)));
		TestTrue(TEXT("the abandoned journal was set aside"), FPaths::FileExists(FAutomationPassJournal::GetPath(FaultPath) + TEXT(".stale")));
		TestFalse(TEXT("a record after abandonment is refused"), Faulted.WriteSnapshot(TEXT("index.json")));
		TestEqual(TEXT("the refused record still took a number"), Faulted.GetLastSeq(), SeqBeforeAbandon + 1);
		FString NoPassId;
		TestFalse(TEXT("no reader pairs with the abandoned journal"), FAutomationPassJournal::ReadPassId(FaultPath, NoPassId));
	}

	// NoteUnopenable numbers past the file's records; Abandon can set the file aside later.
	{
		const FString HeldPath = ReportPath / TEXT("Held");
		TestTrue(TEXT("a journal stands at the path"), FFileHelper::SaveStringToFile(TEXT("{\"type\":\"header\",\"seq\":7,\"header\":{\"passId\":\"left\"}}\n"), *FAutomationPassJournal::GetPath(HeldPath), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		FAutomationPassJournal Noted;
		Noted.NoteUnopenable(HeldPath, 3);
		TestFalse(TEXT("a noted journal is not open"), Noted.IsOpen());
		TestEqual(TEXT("its numbers start past the file's last record"), Noted.GetLastSeq(), 7);
		Noted.Abandon();
		TestTrue(TEXT("the file can be set aside later"), FPaths::FileExists(FAutomationPassJournal::GetPath(HeldPath) + TEXT(".stale")));
	}

	// A new journal numbers its records above the snapshot it continues; ClearPassState keeps or removes the snapshot as asked.
	{
		FString Rendered;
		Expected.JournalSeq = 77;
		Expected.ToJson(Rendered);
		TestTrue(TEXT("stale index.json written"), FFileHelper::SaveStringToFile(Rendered, *(ReportPath / TEXT("index.json"))));
		TestEqual(TEXT("the snapshot's record is read"), FAutomationPassJournal::ReadSnapshotSeq(ReportPath), 77);
		FAutomationPassJournal Renumbered;
		TestTrue(TEXT("a new journal opens past the snapshot's record"), Renumbered.Open(ReportPath, false, FAutomationPassJournal::ReadSnapshotSeq(ReportPath)));
		TestTrue(TEXT("its header is written"), Renumbered.WriteHeader(FAutomationPassJournal::MakeHeader(Expected, ReportPath)));
		TestEqual(TEXT("the header is numbered above the snapshot"), Renumbered.GetLastSeq(), 78);
		Renumbered.Close();
		FAutomatedTestPassResults FromRenumbered;
		FromRenumbered.IsRequired = true;
		int32 RenumberedMissing = -1;
		TestTrue(TEXT("the renumbered journal folds"), FAutomationPassJournal::Load(ReportPath, FromRenumbered, LastSeq, &Dropped, &RenumberedMissing));
		TestEqual(TEXT("the fold reads to the header"), LastSeq, 78);
		TestEqual(TEXT("numbers below the first header are not missing"), RenumberedMissing, 0);
		TestTrue(TEXT("a header-only journal plans every test as not run"), FromRenumbered.Tests.Num() == Expected.Tests.Num() && FromRenumbered.NotRun == Expected.Tests.Num());
		FAutomatedTestPassResults ContinuedSnapshot = Expected;
		TestTrue(TEXT("replay onto the snapshot the journal continued"), FAutomationPassJournal::Replay(ReportPath, ContinuedSnapshot, 77, LastSeq, &Dropped, &RenumberedMissing));
		TestEqualSensitive(TEXT("the snapshot's results stand after the replay"), RenderWithoutStamp(ContinuedSnapshot), RenderWithoutStamp(Expected));
		TestTrue(TEXT("the journal alone is cleared for a pass that continues from the snapshot"), FAutomationPassJournal::ClearPassState(ReportPath, /*bKeepSnapshot*/ true));
		TestTrue(TEXT("index.json is kept"), FPaths::FileExists(ReportPath / TEXT("index.json")));
		TestFalse(TEXT("the journal is gone"), FPaths::FileExists(JournalPath));
		TestTrue(TEXT("the journal was set aside for forensics"), FPaths::FileExists(JournalPath + TEXT(".stale")));
		// An interrupted replacement is finished by the next reader; a leftover temp file goes with the pass state.
		{
			const FString SnapshotPath = ReportPath / TEXT("index.json");
			const FString TempPath = SnapshotPath + TEXT(".tmp");
			TestTrue(TEXT("the snapshot stands in for the interrupted replacement's temp file"), IFileManager::Get().Move(*TempPath, *SnapshotPath, true, true, false, true));
			TestTrue(TEXT("the interrupted replacement is finished"), FAutomationPassJournal::FinishInterruptedSnapshot(ReportPath));
			TestTrue(TEXT("index.json is back in place"), FPaths::FileExists(SnapshotPath));
			TestFalse(TEXT("the temp file is gone"), FPaths::FileExists(TempPath));
			TestTrue(TEXT("a leftover temp file is written"), FFileHelper::SaveStringToFile(TEXT("{}"), *TempPath));
			TestTrue(TEXT("the pass state is cleared around the kept snapshot"), FAutomationPassJournal::ClearPassState(ReportPath, /*bKeepSnapshot*/ true));
			TestFalse(TEXT("the leftover temp file went with the pass state"), FPaths::FileExists(TempPath));
			TestTrue(TEXT("index.json is still kept"), FPaths::FileExists(SnapshotPath));
		}
		// A fresh pass sets aside the journal it finds and removes the snapshot.
		TestTrue(TEXT("a journal is left for the fresh pass to find"), FFileHelper::SaveStringToFile(TEXT("{\"type\":\"header\",\"seq\":1,\"header\":{\"passId\":\"left\"}}\n"), *JournalPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		TestTrue(TEXT("pass state cleared"), FAutomationPassJournal::ClearPassState(ReportPath));
		TestFalse(TEXT("the journal left its path for the fresh pass"), FPaths::FileExists(JournalPath));
		TestTrue(TEXT("and was set aside, not deleted"), FPaths::FileExists(JournalPath + TEXT(".stale")));
		TestFalse(TEXT("index.json is gone"), FPaths::FileExists(ReportPath / TEXT("index.json")));
		TestEqual(TEXT("no record is named without a snapshot"), FAutomationPassJournal::ReadSnapshotSeq(ReportPath), 0);
		TestFalse(TEXT("no pass id without a journal"), FAutomationPassJournal::ReadPassId(ReportPath, PassId));
	}

	// ClearAllEntries forgets the previous pass's export.
	{
		FAutomatedTestPassResults Reused = Expected;
		Reused.ClearAllEntries();
		TestFalse(TEXT("a reused pass state forgets the previous pass's export"), Reused.ComparisonExported);
		TestTrue(TEXT("and its export directory"), Reused.ComparisonExportDirectory.IsEmpty());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
