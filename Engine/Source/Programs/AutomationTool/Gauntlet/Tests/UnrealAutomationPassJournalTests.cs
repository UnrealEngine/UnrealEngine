// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests
{
	[TestClass]
	public class UnrealAutomationPassJournalTests
	{
		private string ReportDir = string.Empty;

		[TestInitialize]
		public void CreateReportDir()
		{
			ReportDir = Path.Combine(Path.GetTempPath(), "GauntletPassJournalTests", Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(ReportDir);
		}

		[TestCleanup]
		public void DeleteReportDir()
		{
			if (Directory.Exists(ReportDir))
			{
				Directory.Delete(ReportDir, true);
			}
		}

		private static UnrealAutomationJournalRecord Record(int Seq, string Type)
		{
			return new UnrealAutomationJournalRecord { Type = Type, Seq = Seq };
		}

		private void WriteJournal(params UnrealAutomationJournalRecord[] Records)
		{
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			foreach (UnrealAutomationJournalRecord Entry in Records)
			{
				Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, Entry), $"record {Entry.Seq} ({Entry.Type}) was appended to the journal");
			}
		}

		private static UnrealAutomationJournalRecord Header(int Seq, params string[] TestPaths)
		{
			UnrealAutomationJournalRecord Entry = Record(Seq, UnrealAutomationPassJournal.TypeHeader);
			Entry.Header = new UnrealAutomationJournalHeader
			{
				FormatVersion = 1,
				StartedOn = "2026.10.28-20.00.00",
				ReportExportPath = "Report",
				Devices = new List<UnrealAutomationDevice> { new UnrealAutomationDevice { DeviceName = "Device", Instance = "ABC", Platform = "Platform" } },
				PlannedTests = TestPaths.Select(P => new UnrealAutomationJournalPlannedTest { FullTestPath = P, TestDisplayName = P.Split('.').Last(), Tags = new List<string>() }).ToList()
			};
			return Entry;
		}

		[TestMethod]
		public void FoldReplaysStartsResultsDevicesAndExports()
		{
			UnrealAutomationJournalRecord Started = Record(2, UnrealAutomationPassJournal.TypeTestStarted);
			Started.TestStarted = new UnrealAutomationJournalTestStarted { FullTestPath = "Group.A", DeviceInstance = new List<string> { "ABC" }, DateTime = "2026.10.28-20.00.01" };

			UnrealAutomationJournalRecord Completed = Record(3, UnrealAutomationPassJournal.TypeTestResult);
			Completed.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Success, Duration = 1.5f, DeviceInstance = new List<string> { "ABC" } };
			Completed.TestResult.AddWarning("warning");
			Completed.TestResult.Artifacts.Add(new UnrealAutomationArtifact { Id = "art", Name = "Shot", Type = "Comparison", Files = new Dictionary<string, string> { { "unapproved", "imageCompare/1/Shot/Incoming.png" } } });

			UnrealAutomationJournalRecord Export = Record(4, UnrealAutomationPassJournal.TypeComparisonExport);
			Export.ComparisonExport = new UnrealAutomationJournalComparisonExport { Directory = "Report/imageCompare/1" };

			UnrealAutomationJournalRecord Device = Record(5, UnrealAutomationPassJournal.TypeDevice);
			Device.Device = new UnrealAutomationDevice { DeviceName = "Device", Instance = "ABC", Platform = "Platform", AppInstanceLog = "Logs/Editor.log" };

			UnrealAutomationJournalRecord SecondStarted = Record(6, UnrealAutomationPassJournal.TypeTestStarted);
			SecondStarted.TestStarted = new UnrealAutomationJournalTestStarted { FullTestPath = "Group.B", DeviceInstance = new List<string> { "ABC" }, DateTime = "2026.10.28-20.00.03" };

			UnrealAutomationJournalRecord Snapshot = Record(7, UnrealAutomationPassJournal.TypeSnapshot);
			Snapshot.Snapshot = new UnrealAutomationJournalSnapshot { Seq = 6, File = "index.json" };

			WriteJournal(Header(1, "Group.A", "Group.B", "Group.C"), Started, Completed, Export, Device, SecondStarted, Snapshot);

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out int LastSeq, out int Dropped);
			Assert.IsNotNull(Results);
			Assert.AreEqual(7, LastSeq);
			Assert.AreEqual(0, Dropped);
			Assert.AreEqual(3, Results!.Tests.Count);
			Assert.AreEqual(TestStateType.Success, Results.Tests[0].State);
			Assert.AreEqual(1, Results.Tests[0].Warnings);
			Assert.AreEqual("imageCompare/1/Shot/Incoming.png", Results.Tests[0].Artifacts[0].Files["unapproved"]);
			Assert.AreEqual(TestStateType.InProcess, Results.Tests[1].State);
			Assert.AreEqual("2026.10.28-20.00.03", Results.Tests[1].DateTime);
			Assert.AreEqual(TestStateType.NotRun, Results.Tests[2].State);
			Assert.AreEqual("C", Results.Tests[2].TestDisplayName);
			Assert.AreEqual(1, Results.Devices.Count);
			Assert.AreEqual("Logs/Editor.log", Results.Devices[0].AppInstanceLog);
			Assert.IsTrue(Results.ComparisonExported);
			Assert.AreEqual("Report/imageCompare/1", Results.ComparisonExportDirectory);
			Assert.AreEqual(0, Results.Succeeded);
			Assert.AreEqual(1, Results.SucceededWithWarnings);
			Assert.AreEqual(1, Results.InProcess);
			Assert.AreEqual(1, Results.NotRun);
			Assert.AreEqual(1.5f, Results.TotalDuration);
			Assert.IsTrue(Results.HasJournal);
		}

		[TestMethod]
		public void ATestResultRecordCarriesTheExportItCompleted()
		{
			UnrealAutomationJournalRecord Completed = Record(2, UnrealAutomationPassJournal.TypeTestResult);
			Completed.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Success, Duration = 1.0f };
			Completed.ComparisonExportDirectory = "Report/imageCompare/1";
			WriteJournal(Header(1, "Group.A"), Completed);

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out int LastSeq, out int Dropped);
			Assert.IsNotNull(Results);
			Assert.AreEqual(0, Dropped);
			Assert.IsTrue(Results!.ComparisonExported, "the export rides on the result record");
			Assert.AreEqual("Report/imageCompare/1", Results.ComparisonExportDirectory);
		}

		[TestMethod]
		public void AnInterruptedReplacementIsFinishedBeforeReading()
		{
			UnrealAutomationJournalRecord Start = Header(1, "Group.A");
			Start.Header.PassId = "pass-fin";
			WriteJournal(Start);
			UnrealAutomatedTestPassResults Rendered = new UnrealAutomatedTestPassResults
			{
				JournalPassId = "pass-fin",
				JournalSeq = 1,
				Devices = new List<UnrealAutomationDevice>(),
				Tests = new List<UnrealAutomatedTestResult> { new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Success } }
			};
			// The replacement was cut between the delete and the rename: only the complete temp file is there.
			Assert.IsTrue(Rendered.WriteToJson(Path.Combine(ReportDir, "index.json.tmp")));

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.LoadPassState(ReportDir, out string Description);
			Assert.IsTrue(File.Exists(Path.Combine(ReportDir, "index.json")), "the temp file was moved into place");
			Assert.IsFalse(File.Exists(Path.Combine(ReportDir, "index.json.tmp")));
			Assert.IsNotNull(Results);
			StringAssert.StartsWith(Description, "json report at journal record 1");
			Assert.AreEqual(TestStateType.Success, Results!.Tests.First(T => T.FullTestPath == "Group.A").State, "the finished replacement is the base");
		}

		[TestMethod]
		public void TornLastLineAndUnknownTypeAreTolerated()
		{
			WriteJournal(Header(1, "Group.A"));
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			File.AppendAllText(JournalPath, "{\"type\":\"benchmark\",\"seq\":40,\"benchmark\":{\"fps\":60}}\n");
			File.AppendAllText(JournalPath, "{\"type\":\"testResult\",\"seq\":41,\"testResult\":{\"fullTestPath\":\"Group.A\",\"state\":\"Succ");

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out int LastSeq, out int Dropped);
			Assert.IsNotNull(Results);
			Assert.AreEqual(40, LastSeq);
			Assert.AreEqual(1, Dropped);
			Assert.AreEqual(TestStateType.NotRun, Results!.Tests[0].State);
		}

		[TestMethod]
		public void JournalWithoutHeaderIsRefused()
		{
			UnrealAutomationJournalRecord Snapshot = Record(1, UnrealAutomationPassJournal.TypeSnapshot);
			Snapshot.Snapshot = new UnrealAutomationJournalSnapshot { Seq = 0, File = "index.json" };
			WriteJournal(Snapshot);

			Assert.IsNull(UnrealAutomationPassJournal.Load(ReportDir, out _, out _));
		}

		[TestMethod]
		public void CorrectionsAppendRecordsThenSnapshotMarker()
		{
			WriteJournal(Header(1, "Group.A", "Group.B"));
			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out int LastSeq, out _);
			Assert.IsNotNull(Results);

			UnrealAutomatedTestResult Failed = Results!.Tests[0];
			Failed.State = TestStateType.Fail;
			Failed.AddError("Engine crashed", true);
			Results.JournalTestResult(Failed);
			Results.Devices[0].AppInstanceLog = "Logs/Editor.log";
			Results.JournalDevice(Results.Devices[0]);
			Results.WriteSnapshot();

			Assert.IsTrue(File.Exists(Path.Combine(ReportDir, "index.json")));
			string[] Lines = File.ReadAllLines(UnrealAutomationPassJournal.GetPath(ReportDir));
			Assert.AreEqual(4, Lines.Length);
			Assert.IsTrue(Lines[1].Contains("\"type\":\"testResult\""));
			Assert.IsFalse(Lines[1].Contains("\"header\""), "unset payloads are left out of the line");
			Assert.IsTrue(Lines[2].Contains("\"type\":\"device\""));
			Assert.IsTrue(Lines[3].Contains("\"type\":\"snapshot\""));

			UnrealAutomatedTestPassResults? Refolded = UnrealAutomationPassJournal.Load(ReportDir, out int NewLastSeq, out int Dropped);
			Assert.IsNotNull(Refolded);
			Assert.AreEqual(LastSeq + 3, NewLastSeq);
			Assert.AreEqual(0, Dropped);
			Assert.AreEqual(TestStateType.Fail, Refolded!.Tests[0].State);
			Assert.AreEqual(1, Refolded.Tests[0].Errors);
			Assert.AreEqual("Logs/Editor.log", Refolded.Devices[0].AppInstanceLog);
			Assert.AreEqual(1, Refolded.Failed);
			Assert.AreEqual(1, Refolded.NotRun);
		}

		[TestMethod]
		public void NeverStartedTestsRenderWithTheControllersShape()
		{
			WriteJournal(Header(1, "Group.A"));
			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Results);
			Assert.IsNotNull(Results!.Tests[0].DeviceInstance);
			Assert.AreEqual(0, Results.Tests[0].DeviceInstance.Count);
			Assert.IsNotNull(Results.Tests[0].Tags);
			Assert.AreEqual(UnrealAutomationEntry.InvalidDateTime, Results.Tests[0].DateTime);

			Results.WriteSnapshot();
			UnrealAutomatedTestPassResults Rendered = UnrealAutomatedTestPassResults.LoadFromJson(Path.Combine(ReportDir, "index.json"));
			Assert.IsNotNull(Rendered.Tests[0].DeviceInstance, "the Horde converters read the device list of every test");
			Assert.AreEqual(0, Rendered.Tests[0].DeviceInstance.Count);
			Assert.AreEqual(1, Rendered.NotRun);
		}

		[TestMethod]
		public void AppendAfterATornTailStartsANewLine()
		{
			WriteJournal(Header(1, "Group.A"));
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			File.AppendAllText(JournalPath, "{\"type\":\"testStarted\",\"seq\":2,\"testStarted\":{\"fullTestPath\":\"Grou");

			UnrealAutomationJournalRecord Correction = Record(3, UnrealAutomationPassJournal.TypeTestResult);
			Correction.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Fail };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, Correction), "the record was appended to the journal");

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out int LastSeq, out int Dropped);
			Assert.IsNotNull(Results);
			Assert.AreEqual(1, Dropped, "the fragment is dropped alone");
			Assert.AreEqual(3, LastSeq);
			Assert.AreEqual(TestStateType.Fail, Results!.Tests[0].State);
		}

		[TestMethod]
		public void AppendToAnUnwritableJournalLogsAndReturnsFalse()
		{
			if (!OperatingSystem.IsWindows())
			{
				Assert.Inconclusive("the read-only attribute does not deny a write to the owner on Unix");
				return;
			}
			WriteJournal(Header(1, "Group.A"));
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			File.SetAttributes(JournalPath, FileAttributes.ReadOnly);
			try
			{
				UnrealAutomationJournalRecord Correction = Record(2, UnrealAutomationPassJournal.TypeTestResult);
				Correction.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Fail };
				Assert.IsFalse(UnrealAutomationPassJournal.Append(JournalPath, Correction), "a journal that cannot be written is reported, not thrown");
			}
			finally
			{
				File.SetAttributes(JournalPath, FileAttributes.Normal);
			}
			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out int LastSeq, out int Dropped);
			Assert.IsNotNull(Results);
			Assert.AreEqual(1, LastSeq);
			Assert.AreEqual(0, Dropped);
			Assert.AreEqual(TestStateType.NotRun, Results!.Tests[0].State);
		}

		[TestMethod]
		public void AMissingRecordIsReportedAsAGap()
		{
			WriteJournal(Header(1, "Group.A"));
			UnrealAutomationJournalRecord AfterTheGap = Record(3, UnrealAutomationPassJournal.TypeTestResult);
			AfterTheGap.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Success };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(UnrealAutomationPassJournal.GetPath(ReportDir), AfterTheGap), "the record was appended to the journal");

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out int LastSeq, out int Dropped, out int Missing);
			Assert.IsNotNull(Results);
			Assert.AreEqual(3, LastSeq);
			Assert.AreEqual(0, Dropped);
			Assert.AreEqual(1, Missing, "number 2 was never written");
			Assert.IsTrue(Results!.JournalIsAheadOfSnapshot, "no snapshot marker follows the records");

			Results.WriteSnapshot();
			UnrealAutomatedTestPassResults? Refolded = UnrealAutomationPassJournal.Load(ReportDir, out _, out _, out int StillMissing);
			Assert.IsNotNull(Refolded);
			Assert.AreEqual(1, StillMissing, "a later marker does not fill the gap");
			Assert.IsFalse(Refolded!.JournalIsAheadOfSnapshot, "the marker covers every record");
		}

		[TestMethod]
		public void ReplayStartsFromTheSnapshotAndAppliesOnlyTheRecordsAfterIt()
		{
			WriteJournal(Header(1, "Group.A", "Group.B"));
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			UnrealAutomationJournalRecord First = Record(2, UnrealAutomationPassJournal.TypeTestResult);
			First.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Fail };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, First), "the record was appended to the journal");
			UnrealAutomatedTestPassResults? Folded = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Folded);
			Folded!.WriteSnapshot();
			UnrealAutomatedTestPassResults Snapshot = UnrealAutomatedTestPassResults.LoadFromJson(Path.Combine(ReportDir, "index.json"));
			Assert.AreEqual(2, Snapshot.JournalSeq, "the snapshot names the record it was rendered at; its own marker is 3");

			// Record 4 is lost and record 5 completes B after the snapshot.
			UnrealAutomationJournalRecord Later = Record(5, UnrealAutomationPassJournal.TypeTestResult);
			Later.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.B", TestDisplayName = "B", State = TestStateType.Success, Duration = 1.0f };
			Later.PassDuration = 7.0f;
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, Later), "the record was appended to the journal");

			UnrealAutomatedTestPassResults? Replayed = UnrealAutomationPassJournal.Replay(ReportDir, Snapshot, out int LastSeq, out int Dropped, out int Missing);
			Assert.IsNotNull(Replayed);
			Assert.AreEqual(5, LastSeq);
			Assert.AreEqual(0, Dropped);
			Assert.AreEqual(1, Missing, "only the record lost after the snapshot counts");
			Assert.AreEqual(TestStateType.Fail, Replayed!.Tests[0].State, "the snapshot's state is the base");
			Assert.AreEqual(TestStateType.Success, Replayed.Tests[1].State, "the record after the snapshot is applied");
			Assert.AreEqual(7.0f, Replayed.TotalDuration);
			Assert.AreEqual(5, Replayed.JournalSeq);
			Assert.IsTrue(Replayed.JournalIsAheadOfSnapshot);
		}

		[TestMethod]
		public void ASnapshotRenderedAfterTheJournalsLastRecordStandsOnItsOwn()
		{
			WriteJournal(Header(1, "Group.A"));
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			UnrealAutomationJournalRecord First = Record(2, UnrealAutomationPassJournal.TypeTestResult);
			First.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Fail };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, First), "the record was appended to the journal");
			UnrealAutomatedTestPassResults? Folded = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Folded);

			// Two appends failed, taking numbers 3 and 4 by rule 4 in AutomationPassJournal.h, and the corrected report was rendered at 4.
			Folded!.Tests[0].State = TestStateType.Success;
			Folded.JournalSeq = 4;
			Assert.IsTrue(Folded.WriteToJson());
			UnrealAutomatedTestPassResults Snapshot = UnrealAutomatedTestPassResults.LoadFromJson(Path.Combine(ReportDir, "index.json"));

			UnrealAutomatedTestPassResults? Replayed = UnrealAutomationPassJournal.Replay(ReportDir, Snapshot, out int LastSeq, out _, out int Missing);
			Assert.IsNotNull(Replayed);
			Assert.AreEqual(2, LastSeq, "the journal ends before the snapshot");
			Assert.AreEqual(0, Missing);
			Assert.AreEqual(TestStateType.Success, Replayed!.Tests[0].State, "the snapshot's correction is not undone by the older record");
			Assert.AreEqual(4, Replayed.JournalSeq);
			Assert.IsFalse(Replayed.JournalIsAheadOfSnapshot);
		}

		[TestMethod]
		public void ThePassTotalComesFromTheLastRecordThatCarriesOne()
		{
			WriteJournal(Header(1, "Group.A", "Group.B"));
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			UnrealAutomationJournalRecord First = Record(2, UnrealAutomationPassJournal.TypeTestResult);
			First.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", State = TestStateType.Success, Duration = 2.0f };
			First.PassDuration = 5.0f;
			UnrealAutomationJournalRecord Second = Record(3, UnrealAutomationPassJournal.TypeTestResult);
			Second.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.B", State = TestStateType.Success, Duration = 2.0f };
			Second.PassDuration = 9.0f;
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, First), "the record was appended to the journal");
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, Second), "the record was appended to the journal");

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Results);
			Assert.AreEqual(9.0f, Results!.TotalDuration, "the controller's accumulated total, not the sum of retained durations");
			Results.WriteSnapshot();
			Assert.AreEqual(9.0f, Results.TotalDuration, "a recount of the counters leaves the total alone");
			Assert.AreEqual(9.0f, UnrealAutomatedTestPassResults.LoadFromJson(Path.Combine(ReportDir, "index.json")).TotalDuration);
		}

		[TestMethod]
		public void WriteSnapshotAppendsNoMarkerWhenTheReportCannotBeWritten()
		{
			WriteJournal(Header(1, "Group.A"));
			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Results);
			// A directory at the index.json path makes the render fail.
			Directory.CreateDirectory(Path.Combine(ReportDir, "index.json"));
			Results!.WriteSnapshot();
			Assert.AreEqual(1, File.ReadAllLines(UnrealAutomationPassJournal.GetPath(ReportDir)).Length, "no marker after a failed write");
			Assert.IsTrue(Results.JournalIsAheadOfSnapshot, "the journal is still ahead of the snapshot that was not written");
		}

		[TestMethod]
		public void AJournaledCorrectionIsAheadOfTheSnapshotUntilARenderSucceeds()
		{
			WriteJournal(Header(1, "Group.A"));
			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Results);
			Results!.WriteSnapshot();
			UnrealAutomatedTestPassResults? Covered = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Covered);
			Assert.IsFalse(Covered!.JournalIsAheadOfSnapshot, "the marker covers every record");

			Covered.Tests[0].State = TestStateType.Fail;
			Covered.JournalTestResult(Covered.Tests[0]);
			Assert.IsTrue(Covered.JournalIsAheadOfSnapshot, "a correction appended after the marker is not in index.json");

			// A directory at the index.json path makes this render fail.
			File.Delete(Path.Combine(ReportDir, "index.json"));
			Directory.CreateDirectory(Path.Combine(ReportDir, "index.json"));
			Covered.WriteSnapshot();
			Assert.IsTrue(Covered.JournalIsAheadOfSnapshot, "a failed render leaves the journal ahead");
			Assert.AreEqual(3, File.ReadAllLines(UnrealAutomationPassJournal.GetPath(ReportDir)).Length, "header, marker, correction; no marker for the failed render");

			Directory.Delete(Path.Combine(ReportDir, "index.json"));
			Covered.WriteSnapshot();
			Assert.IsFalse(Covered.JournalIsAheadOfSnapshot, "the render that succeeded covers the correction");
			Assert.AreEqual(1, UnrealAutomatedTestPassResults.LoadFromJson(Path.Combine(ReportDir, "index.json")).Failed);
		}

		[TestMethod]
		public void ATornJsonReportFallsBackToTheWholeJournal()
		{
			UnrealAutomationJournalRecord Start = Header(1, "Group.A", "Group.B");
			Start.Header.PassId = "pass-torn";
			WriteJournal(Start);
			UnrealAutomationJournalRecord First = Record(2, UnrealAutomationPassJournal.TypeTestResult);
			First.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Fail };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(UnrealAutomationPassJournal.GetPath(ReportDir), First), "the record was appended to the journal");
			UnrealAutomatedTestPassResults? Folded = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Folded);
			Folded!.WriteSnapshot();

			UnrealAutomatedTestPassResults? FromSnapshot = UnrealAutomationPassJournal.LoadPassState(ReportDir, out string Description);
			Assert.IsNotNull(FromSnapshot);
			StringAssert.StartsWith(Description, "json report at journal record 2");
			Assert.AreEqual(TestStateType.Fail, FromSnapshot!.Tests[0].State);

			// Half of index.json is cut off: a torn snapshot reads as absent and the whole journal is folded, rule 5 in AutomationPassJournal.h.
			string JsonReportFile = Path.Combine(ReportDir, "index.json");
			string Rendered = File.ReadAllText(JsonReportFile);
			File.WriteAllText(JsonReportFile, Rendered.Substring(0, Rendered.Length / 2));
			UnrealAutomatedTestPassResults? FromJournal = UnrealAutomationPassJournal.LoadPassState(ReportDir, out Description);
			Assert.IsNotNull(FromJournal);
			StringAssert.StartsWith(Description, "pass journal folded to record 3");
			Assert.AreEqual(TestStateType.Fail, FromJournal!.Tests[0].State);
			Assert.AreEqual(TestStateType.NotRun, FromJournal.Tests[1].State);
			Assert.IsTrue(FromJournal.JournalIsAheadOfSnapshot, "the marker vouches for a file that could not be read; a render is owed");
			FromJournal.WriteSnapshot();
			Assert.IsFalse(FromJournal.JournalIsAheadOfSnapshot);
			Assert.AreEqual(TestStateType.Fail, UnrealAutomatedTestPassResults.LoadFromJson(JsonReportFile).Tests[0].State, "the report is whole again");

			File.Delete(JsonReportFile);
			UnrealAutomatedTestPassResults? WithoutReport = UnrealAutomationPassJournal.LoadPassState(ReportDir, out Description);
			Assert.IsNotNull(WithoutReport);
			StringAssert.StartsWith(Description, "pass journal folded to record 4");
			Assert.IsTrue(WithoutReport!.JournalIsAheadOfSnapshot);
		}

		[TestMethod]
		public void AJsonReportFromAnotherPassIsNotABaseForThisJournal()
		{
			UnrealAutomationJournalRecord Start = Header(1, "Group.A");
			Start.Header.PassId = "pass-b";
			WriteJournal(Start);
			UnrealAutomationJournalRecord First = Record(2, UnrealAutomationPassJournal.TypeTestResult);
			First.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Fail };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(UnrealAutomationPassJournal.GetPath(ReportDir), First), "the record was appended to the journal");
			Assert.AreEqual("pass-b", UnrealAutomationPassJournal.ReadPassId(ReportDir));

			// A previous pass left its index.json behind, numbered far beyond this journal, and rule 2 in AutomationPassJournal.h keeps it out.
			UnrealAutomatedTestPassResults Stale = new UnrealAutomatedTestPassResults
			{
				JournalPassId = "pass-a",
				JournalSeq = 500,
				Devices = new List<UnrealAutomationDevice>(),
				Tests = new List<UnrealAutomatedTestResult> { new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Success } }
			};
			string JsonReportFile = Path.Combine(ReportDir, "index.json");
			Assert.IsTrue(Stale.WriteToJson(JsonReportFile));

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.LoadPassState(ReportDir, out string Description);
			Assert.IsNotNull(Results);
			StringAssert.StartsWith(Description, "pass journal folded to record 2");
			Assert.AreEqual("pass-b", Results!.JournalPassId);
			Assert.AreEqual(TestStateType.Fail, Results.Tests[0].State, "the journal's state, not the other pass's report");
			Assert.IsTrue(Results.JournalIsAheadOfSnapshot, "the other pass's report is replaced by a render of this one");
			Results.WriteSnapshot();
			Assert.AreEqual("pass-b", UnrealAutomatedTestPassResults.LoadFromJson(JsonReportFile).JournalPassId);

			UnrealAutomatedTestPassResults? Resumed = UnrealAutomationPassJournal.LoadPassState(ReportDir, out Description);
			Assert.IsNotNull(Resumed);
			StringAssert.StartsWith(Description, "json report at journal record 2");
		}

		[TestMethod]
		public void ATornFirstLineDoesNotHideTheHeader()
		{
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			File.WriteAllText(JournalPath, "{\"type\":\"header\",\"seq\":1,\"header\":{\"formatVersion\":1,\"pas\n");
			UnrealAutomationJournalRecord Relaunch = Header(2, "Group.A");
			Relaunch.Header.PassId = "pass-c";
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, Relaunch), "the record was appended to the journal");
			Assert.AreEqual("pass-c", UnrealAutomationPassJournal.ReadPassId(ReportDir));
			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.LoadPassState(ReportDir, out string Description);
			Assert.IsNotNull(Results);
			Assert.AreEqual("pass-c", Results!.JournalPassId);
			StringAssert.Contains(Description, "1 unreadable line(s)");
		}

		[TestMethod]
		public void AJournalWithoutAHeaderIsNoBaseForAReport()
		{
			UnrealAutomationJournalRecord Marker = Record(1, UnrealAutomationPassJournal.TypeSnapshot);
			Marker.Snapshot = new UnrealAutomationJournalSnapshot { Seq = 0, File = "index.json" };
			WriteJournal(Marker);
			Assert.IsNull(UnrealAutomationPassJournal.ReadPassId(ReportDir));
			UnrealAutomatedTestPassResults Stale = new UnrealAutomatedTestPassResults
			{
				JournalPassId = "pass-a",
				JournalSeq = 5,
				Devices = new List<UnrealAutomationDevice>(),
				Tests = new List<UnrealAutomatedTestResult> { new UnrealAutomatedTestResult { FullTestPath = "Group.A", State = TestStateType.Success } }
			};
			Assert.IsTrue(Stale.WriteToJson(Path.Combine(ReportDir, "index.json")));
			// No readable header: the journal pairs with no snapshot and the caller takes the report alone, rule 2 in AutomationPassJournal.h.
			Assert.IsNull(UnrealAutomationPassJournal.LoadPassState(ReportDir, out string Description));
			StringAssert.StartsWith(Description, "the pass journal has no readable header");
		}

		[TestMethod]
		public void AJournalNumberedAboveASnapshotHasNoGapBeforeItsHeader()
		{
			WriteJournal(Header(78, "Group.A"));
			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out int LastSeq, out int Dropped, out int Missing);
			Assert.IsNotNull(Results);
			Assert.AreEqual(78, LastSeq);
			Assert.AreEqual(0, Dropped);
			Assert.AreEqual(0, Missing, "numbers below the first header never existed");
			Assert.IsTrue(Results!.JournalIsAheadOfSnapshot, "no snapshot of this journal has been rendered yet");
		}

		[TestMethod]
		public void AReportRenderedWithoutTheJournalIsReplayedOverLikeAnyOther()
		{
			// The harness could not read the journal, took B (finished at record 4) for the crashed test and rendered it not run at record 3.
			UnrealAutomationJournalRecord Start = Header(1, "Group.A", "Group.B", "Group.C");
			Start.Header.PassId = "pass";
			WriteJournal(Start);
			string JournalPath = UnrealAutomationPassJournal.GetPath(ReportDir);
			UnrealAutomationJournalRecord StartedB = Record(2, UnrealAutomationPassJournal.TypeTestStarted);
			StartedB.TestStarted = new UnrealAutomationJournalTestStarted { FullTestPath = "Group.B", DeviceInstance = new List<string> { "ABC" }, DateTime = "2026.10.30-18.00.00" };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, StartedB), "the record was appended to the journal");
			UnrealAutomationJournalRecord Marker = Record(3, UnrealAutomationPassJournal.TypeSnapshot);
			Marker.Snapshot = new UnrealAutomationJournalSnapshot { Seq = 2, File = "index.json" };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, Marker), "the record was appended to the journal");
			UnrealAutomationJournalRecord FinishedB = Record(4, UnrealAutomationPassJournal.TypeTestResult);
			FinishedB.TestResult = new UnrealAutomatedTestResult { FullTestPath = "Group.B", TestDisplayName = "B", State = TestStateType.Success, Duration = 1.0f };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, FinishedB), "the record was appended to the journal");
			UnrealAutomationJournalRecord StartedC = Record(5, UnrealAutomationPassJournal.TypeTestStarted);
			StartedC.TestStarted = new UnrealAutomationJournalTestStarted { FullTestPath = "Group.C", DeviceInstance = new List<string> { "ABC" }, DateTime = "2026.10.30-18.00.10" };
			Assert.IsTrue(UnrealAutomationPassJournal.Append(JournalPath, StartedC), "the record was appended to the journal");

			UnrealAutomatedTestPassResults Rendered = new UnrealAutomatedTestPassResults
			{
				JournalPassId = "pass",
				JournalSeq = 3,
				Devices = new List<UnrealAutomationDevice>(),
				Tests = new List<UnrealAutomatedTestResult>
				{
					new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Success },
					new UnrealAutomatedTestResult { FullTestPath = "Group.B", TestDisplayName = "B", State = TestStateType.NotRun },
					new UnrealAutomatedTestResult { FullTestPath = "Group.C", TestDisplayName = "C", State = TestStateType.NotRun }
				}
			};
			Assert.IsTrue(Rendered.WriteToJson(Path.Combine(ReportDir, "index.json")));

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.LoadPassState(ReportDir, out string Description);
			Assert.IsNotNull(Results);
			StringAssert.StartsWith(Description, "json report at journal record 3, journal to record 5");
			Assert.AreEqual(TestStateType.Success, Results!.Tests[1].State, "the test the harness took for crashed had finished; the journal knows");
			Assert.AreEqual(TestStateType.InProcess, Results.Tests[2].State, "the test that was in flight at the crash is found in flight");
			Assert.AreEqual(TestStateType.Success, Results.Tests[0].State);

			// With the journal cut after record 3, B was still in flight at the crash and the harness's correction stands.
			File.WriteAllLines(JournalPath, File.ReadAllLines(JournalPath).Take(3));
			UnrealAutomatedTestPassResults? StillInFlight = UnrealAutomationPassJournal.LoadPassState(ReportDir, out Description);
			Assert.IsNotNull(StillInFlight);
			Assert.AreEqual(TestStateType.NotRun, StillInFlight!.Tests[1].State, "the correction for the test in flight stands");
		}

		[TestMethod]
		public void AReportWithoutAnIdentityIsNoBaseForAJournal()
		{
			UnrealAutomationJournalRecord Start = Header(1, "Group.A", "Group.B");
			Start.Header.PassId = "pass-new";
			WriteJournal(Start);
			// A leftover index.json with no pass id pairs with no journal, rule 2 in AutomationPassJournal.h.
			UnrealAutomatedTestPassResults Leftover = new UnrealAutomatedTestPassResults
			{
				JournalPassId = string.Empty,
				JournalSeq = 0,
				Devices = new List<UnrealAutomationDevice>(),
				Tests = new List<UnrealAutomatedTestResult> { new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Success } }
			};
			Assert.IsTrue(Leftover.WriteToJson(Path.Combine(ReportDir, "index.json")));

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.LoadPassState(ReportDir, out string Description);
			Assert.IsNotNull(Results);
			StringAssert.StartsWith(Description, "pass journal folded to record 1");
			Assert.AreEqual(TestStateType.NotRun, Results!.Tests.First(T => T.FullTestPath == "Group.A").State, "the leftover's finished test is not taken");
			Assert.AreEqual(TestStateType.NotRun, Results.Tests.First(T => T.FullTestPath == "Group.B").State, "the header's plan stands");
			Assert.AreEqual("pass-new", Results.JournalPassId, "the state carries the journal's identity");
			Assert.AreEqual(0, Results.SnapshotSeq, "nothing of the leftover is covered");
		}

		[TestMethod]
		public void AReportWithoutAnIdentityPairsWithNoJournalEvenOneWhoseHeaderNamesNone()
		{
			// No controller writes a header without a pass id. Even such a header must not pair with an id-less leftover report.
			WriteJournal(Header(1, "Group.A"));
			UnrealAutomatedTestPassResults Leftover = new UnrealAutomatedTestPassResults
			{
				JournalPassId = string.Empty,
				JournalSeq = 1,
				Devices = new List<UnrealAutomationDevice>(),
				Tests = new List<UnrealAutomatedTestResult> { new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.Success } }
			};
			Assert.IsTrue(Leftover.WriteToJson(Path.Combine(ReportDir, "index.json")));

			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.LoadPassState(ReportDir, out string Description);
			Assert.IsNotNull(Results);
			StringAssert.StartsWith(Description, "pass journal folded to record 1");
			Assert.AreEqual(TestStateType.NotRun, Results!.Tests.First(T => T.FullTestPath == "Group.A").State, "the leftover's finished test is not taken");
			Assert.AreEqual(0, Results.SnapshotSeq, "nothing of the leftover is covered");
		}

		[TestMethod]
		public void AReportThatCanBeOverwrittenButNotReplacedIsWrittenInPlace()
		{
			// A directory at the temp file path refuses the replacement, so index.json is written in place.
			string JsonReportFile = Path.Combine(ReportDir, "index.json");
			UnrealAutomatedTestPassResults Previous = new UnrealAutomatedTestPassResults
			{
				Devices = new List<UnrealAutomationDevice>(),
				Tests = new List<UnrealAutomatedTestResult> { new UnrealAutomatedTestResult { FullTestPath = "Group.A", TestDisplayName = "A", State = TestStateType.NotRun } }
			};
			Assert.IsTrue(Previous.WriteToJson(JsonReportFile));
			Directory.CreateDirectory(JsonReportFile + ".tmp");
			Previous.Tests[0].State = TestStateType.Fail;
			Assert.IsTrue(Previous.WriteToJson(JsonReportFile), "written in place when the replacement is refused");
			Assert.AreEqual(TestStateType.Fail, UnrealAutomatedTestPassResults.LoadFromJson(JsonReportFile).Tests[0].State, "the file carries the new state");
			Assert.IsTrue(Directory.Exists(JsonReportFile + ".tmp"), "the directory in the way is left alone");
		}

		[TestMethod]
		public void WriteSnapshotRecountsTheSummaryFromTheStates()
		{
			WriteJournal(Header(1, "Group.A", "Group.B"));
			UnrealAutomatedTestPassResults? Results = UnrealAutomationPassJournal.Load(ReportDir, out _, out _);
			Assert.IsNotNull(Results);
			Results!.Tests[0].State = TestStateType.Fail;
			Results.WriteSnapshot();
			Assert.AreEqual(1, Results.Failed);
			Assert.AreEqual(1, Results.NotRun);
			Assert.AreEqual(0, Results.InProcess);
			UnrealAutomatedTestPassResults Rendered = UnrealAutomatedTestPassResults.LoadFromJson(Path.Combine(ReportDir, "index.json"));
			Assert.AreEqual(1, Rendered.Failed);
		}
	}
}
