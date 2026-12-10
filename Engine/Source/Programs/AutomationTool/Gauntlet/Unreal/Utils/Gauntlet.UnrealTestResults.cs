// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Collections.Generic;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Linq;
using System.Text;
using AutomationTool;
using EpicGames.Core;
using EpicGames.LogMatchers;
using Microsoft.Extensions.Logging;
using Logging = Microsoft.Extensions.Logging;
using System.Globalization;
using System.Text.RegularExpressions;

namespace Gauntlet
{
	public class UnrealAutomationDevice
	{
		[JsonPropertyName("deviceName")]
		public string DeviceName { get; set; }
		[JsonPropertyName("instance")] 
		public string Instance { get; set; }
		[JsonPropertyName("instanceName")]
		public string InstanceName { get; set; }
		[JsonPropertyName("platform")]
		public string Platform { get; set; }
		[JsonPropertyName("oSversion")]
		public string OSVersion { get; set; }
		[JsonPropertyName("model")]
		public string Model { get; set; }
		[JsonPropertyName("gPU")]
		public string GPU { get; set; }
		[JsonPropertyName("cPUModel")]
		public string CPUModel { get; set; }
		[JsonPropertyName("rAMInGB")]
		public int RAMInGB { get; set; }
		[JsonPropertyName("renderMode")]
		public string RenderMode { get; set; }
		[JsonPropertyName("rHI")]
		public string RHI { get; set; }
		[JsonPropertyName("appInstanceLog")]
		public string AppInstanceLog { get; set; }
	}
	public class UnrealAutomationArtifact
	{
		[JsonPropertyName("id")]
		public string Id { get; set; }
		[JsonPropertyName("name")]
		public string Name { get; set; }
		[JsonPropertyName("type")]
		public string Type { get; set; }
		[JsonPropertyName("files")]
		public Dictionary<string, string> Files { get; set; }
	}
	public class UnrealAutomationEvent
	{
		[JsonPropertyName("type")]
		public EventType Type { get; set; }
		[JsonPropertyName("message")]
		public string Message { get; set; }
		[JsonPropertyName("context")]
		public string Context { get; set; }
		[JsonPropertyName("artifact")]
		public string Artifact { get; set; }

		const string CriticalFailureString = "critical failure";
		const string SanitizerReportString = "Sanitizer: ";

		public UnrealAutomationEvent()
		{ }
		public UnrealAutomationEvent(EventType InType, string InMessage, bool bIsCriticalFailure = false)
		{
			Type = InType;
			Message = InMessage;
			if(bIsCriticalFailure)
			{
				SetAsCriticalFailure();
			}
		}

		[JsonIgnore]
		public bool IsError
		{
			get
			{
				return Type == EventType.Error;
			}

		}

		[JsonIgnore]
		public bool IsWarning
		{
			get
			{
				return Type == EventType.Warning;
			}

		}

		[JsonIgnore]
		public bool IsCriticalFailure
		{
			get
			{
				return IsError && Message.Contains(CriticalFailureString);
			}
		}
		public void SetAsCriticalFailure()
		{
			if (!IsCriticalFailure)
			{
				Type = EventType.Error;
				Message = $"Engine encountered a {CriticalFailureString}. \n" + Message;
			}
		}

		/// <summary>
		/// True if the event contains a Sanitizer report
		/// </summary>
		[JsonIgnore]
		public bool IsSanReport
		{
			get
			{
				return IsError && Message.Contains(SanitizerReportString);
			}
		}

		public string FormatToString()
		{
			return Message;
		}

		protected bool Equals(UnrealAutomationEvent other)
		{
			return string.Equals(Type, other.Type) && string.Equals(Message, other.Message);
		}

		public override bool Equals(object obj)
		{
			if (ReferenceEquals(null, obj)) return false;
			if (ReferenceEquals(this, obj)) return true;
			if (obj.GetType() != this.GetType()) return false;
			return Equals((UnrealAutomationEvent)obj);
		}

		public override int GetHashCode()
		{
			return Type.GetHashCode() ^ Message.GetHashCode();
		}

	}
	public class UnrealAutomationEntry
	{
		[JsonPropertyName("event")]
		public UnrealAutomationEvent Event { get; set; }
		[JsonPropertyName("filename")]
		public string Filename { get; set; }
		[JsonPropertyName("lineNumber")]
		public int LineNumber { get; set; }
		[JsonPropertyName("timestamp")]
		public string Timestamp { get; set; }

		public const string InvalidDateTime = "0001.01.01-00.00.00";
		public const string DateTimeFormat = "yyyy.MM.dd-HH.mm.ss";

		/// <summary>
		/// Regex pattern to match assertion, ensure and other crash report summary from UE
		/// ie: Assertion failed: !This->CurrentlySerializingObject [File:.\\Runtime/CoreUObject/Private/Misc/GCObjectReferencer.cpp] [Line: 54] 
		/// </summary>
		private static Regex SummaryPattern = new Regex(@"\w[\w ]+:(?:\s+.+)?\s+\[[^]]+\.[^]]+\](?:\s*\[[^]]+\])?(?:\s*\n\w+.+)? *", RegexOptions.Multiline | RegexOptions.ExplicitCapture);

		public static DateTime GetTimestampAsDateTime(string StringTime)
		{
			DateTime Time = DateTime.UtcNow;
			if (!string.IsNullOrEmpty(StringTime) && StringTime != InvalidDateTime)
			{
				DateTime.TryParseExact(StringTime, DateTimeFormat, CultureInfo.InvariantCulture, DateTimeStyles.None, out Time);
			}
			return Time;
		}

		/// <summary>
		/// Produce a LogEvent instance from this UnrealAutomationEntry
		/// </summary>
		/// <returns></returns>
		public LogEvent AsLogEvent()
		{
			DateTime Time = GetTimestampAsDateTime(Timestamp);
			Logging.LogLevel Level = Event.IsError ?
										(Event.IsCriticalFailure ?
											Logging.LogLevel.Critical : Logging.LogLevel.Error)
										: (Event.IsWarning ?
											Logging.LogLevel.Warning : Logging.LogLevel.Information);

			EventId EventIdType = KnownLogEvents.Gauntlet_UnrealEngineTestEvent;

			string Message = Event.FormatToString();
			string Format = null;
			Dictionary<string, object> Properties = null;
			if (Event.IsCriticalFailure)
			{
				Properties = new Dictionary<string, object>();
				if (Event.IsSanReport
					&& SanitizerEventMatcher.AddSanitizerSummaryProperties(ref Message, Properties))
				{
					Format = Message;
					EventIdType = SanitizerEventMatcher.ConvertSanitizerNameToEventId(Properties.GetValueOrDefault("SanitizerName")?.ToString());
				}
				else
				{
					Match MatchSummary = SummaryPattern.Match(Message);
					if (MatchSummary.Success)
					{
						Group MatchedGroup = MatchSummary.Groups[0];
						int Index = MatchedGroup.Index;
						Format = $"{MessageTemplate.Escape(Message.Substring(0, Index))}{{Summary}}\n{{Callstack}}";
						Properties.Add("Summary", MatchedGroup.Value);
						Properties.Add("Callstack", Message.Substring(Index + MatchedGroup.Length).TrimStart('\n'));
					}
					else
					{
						Properties.Add("Callstack", Message);
						Format = "{Callstack}";
					}
				}
			}
			else
			{
				if (!string.IsNullOrEmpty(Event.Context))
				{
					Properties = new Dictionary<string, object>() { { "Context", Event.Context } };
					Format = "[{Context}] " + (Format ?? MessageTemplate.Escape(Message));
				}
				if (!string.IsNullOrEmpty(Filename))
				{
					if (Properties == null)
					{
						Properties = new Dictionary<string, object>();
					}
					Properties.Add("SourceFile", Filename);
					Properties.Add("Line", LineNumber.ToString());
					Format = (Format ?? MessageTemplate.Escape(Message)) + " [{SourceFile}({Line})]";
				}
			}

			if (Format != null)
			{
				// Make sure Message is produced from Format
				Message = MessageTemplate.Render(Format, Properties);
			}

			return new LogEvent(Time, Level, EventIdType, Message, Format, Properties, null);
		}

		protected bool Equals(UnrealAutomationEntry other)
		{
			return string.Equals(Event, other.Event);
		}

		public override bool Equals(object obj)
		{
			if (ReferenceEquals(null, obj)) return false;
			if (ReferenceEquals(this, obj)) return true;
			if (obj.GetType() != this.GetType()) return false;
			return Equals((UnrealAutomationEntry)obj);
		}

		public override int GetHashCode()
		{
			return Event.GetHashCode();
		}
	}
	public class UnrealAutomatedTestResult
	{
		[JsonPropertyName("testDisplayName")]
		public string TestDisplayName { get; set; }
		[JsonPropertyName("fullTestPath")]
		public string FullTestPath { get; set; }
		[JsonPropertyName("tags")]
		public List<string> Tags { get; set; }
		[JsonPropertyName("artifactName")]
		public string ArtifactName { get; set; }
		[JsonPropertyName("state")]
		public TestStateType State { get; set; }
		[JsonPropertyName("deviceInstance")]
		public List<string> DeviceInstance { get; set; }
		[JsonPropertyName("duration")]
		public float Duration { get; set; }
		[JsonPropertyName("dateTime")]
		public string DateTime { get; set; }
		[JsonPropertyName("warnings")]
		public int Warnings { get; set; }
		[JsonPropertyName("errors")]
		public int Errors { get; set; }
		[JsonPropertyName("artifacts")]
		public List<UnrealAutomationArtifact> Artifacts { get; set; }
		[JsonPropertyName("entries")]
		public List<UnrealAutomationEntry> Entries { get; set; }

		public UnrealAutomatedTestResult()
		{
			Artifacts = new List<UnrealAutomationArtifact>();
			Entries = new List<UnrealAutomationEntry>();
		}

		public void AddEvent(EventType EventType, string Message, bool bIsCriticalFailure = false)
		{
			var Event = new UnrealAutomationEvent(EventType, Message, bIsCriticalFailure);
			var Entry = new UnrealAutomationEntry();
			Entry.Event = Event;
			Entry.Timestamp = System.DateTime.UtcNow.ToString("yyyy.MM.dd-HH.mm.ss");
			Entries.Add(Entry);

			switch (Event.Type)
			{
				case EventType.Error:
					Errors++;
					break;
				case EventType.Warning:
					Warnings++;
					break;
			}
		}
		public void AddError(string Message, bool bIsCriticalFailure = false)
		{
			AddEvent(EventType.Error, Message, bIsCriticalFailure);
		}
		public void AddWarning(string Message)
		{
			AddEvent(EventType.Warning, Message);
		}
		public void AddInfo(string Message)
		{
			AddEvent(EventType.Info, Message);
		}

		[JsonIgnore]
		public bool IsComplete
		{
			get
			{
				return State != TestStateType.InProcess && State != TestStateType.NotRun;
			}
		}
		[JsonIgnore]
		public bool HasSucceeded
		{
			get
			{
				return State == TestStateType.Success;
			}
		}
		[JsonIgnore]
		public bool HasFailed
		{
			get
			{
				return (State == TestStateType.Fail || State == TestStateType.Interrupted);
			}
		}
		[JsonIgnore]
		public bool WasSkipped
		{
			get
			{
				return State == TestStateType.Skipped;
			}
		}
		[JsonIgnore]
		public bool HasWarnings
		{
			get
			{
				return Warnings > 0;
			}
		}
		[JsonIgnore]
		public IEnumerable<UnrealAutomationEvent> ErrorEvents
		{
			get
			{
				return Entries.Where(E => E.Event.IsError).Select(E => E.Event);
			}
		}
		[JsonIgnore]
		public IEnumerable<UnrealAutomationEvent> WarningEvents
		{
			get
			{
				return Entries.Where(E => E.Event.IsWarning).Select(E => E.Event);
			}
		}
		[JsonIgnore]
		public IEnumerable<UnrealAutomationEvent> WarningAndErrorEvents
		{
			get
			{
				return Entries.Where(E => E.Event.IsError || E.Event.IsWarning).Select(E => E.Event);
			}
		}

		public IEnumerable<UnrealAutomationEntry> GetErrorEntries()
		{
			return Entries.Where(E => E.Event.IsError);
		}
	}
	public class UnrealAutomatedTestPassResults
	{
		[JsonPropertyName("devices")]
		public List<UnrealAutomationDevice> Devices { get; set; }
		[JsonPropertyName("reportCreatedOn")]
		public string ReportCreatedOn { get; set; }
		[JsonPropertyName("succeeded")]
		public int Succeeded { get; set; }
		[JsonPropertyName("succeededWithWarnings")]
		public int SucceededWithWarnings { get; set; }
		[JsonPropertyName("failed")]
		public int Failed { get; set; }
		[JsonPropertyName("notRun")]
		public int NotRun { get; set; }
		[JsonPropertyName("inProcess")]
		public int InProcess { get; set; }
		[JsonPropertyName("totalDuration")]
		public float TotalDuration { get; set; }
		[JsonPropertyName("comparisonExported")]
		public bool ComparisonExported { get; set; }
		[JsonPropertyName("comparisonExportDirectory")]
		public string ComparisonExportDirectory { get; set; }
		[JsonPropertyName("tests")]
		public List<UnrealAutomatedTestResult> Tests { get; set; }

		private string FilePath;

		/// <summary>The pass journal these results were folded from and append to, when there is one.</summary>
		private string JournalPath;

		/// <summary>The record index.json was rendered at, and the last number this writer took (rule 3 in AutomationPassJournal.h).</summary>
		[JsonPropertyName("journalSeq")]
		public int JournalSeq { get; set; }

		/// <summary>The pass this document was rendered from, matched against the journal's header (rule 2 in AutomationPassJournal.h).</summary>
		[JsonPropertyName("journalPassId")]
		public string JournalPassId { get; set; }

		[JsonIgnore]
		public bool HasJournal => !string.IsNullOrEmpty(JournalPath);

		/// <summary>The journal number the newest snapshot covers, the record index.json names or a later marker's own number.</summary>
		[JsonIgnore]
		public int SnapshotSeq { get; set; }

		/// <summary>Whether a journal number was taken after the newest snapshot, even if its line was not written, so a render is owed.</summary>
		[JsonIgnore]
		public bool JournalIsAheadOfSnapshot => HasJournal && JournalSeq > SnapshotSeq;

		public void SetJournal(string InJournalPath, int InLastSeq)
		{
			JournalPath = InJournalPath;
			JournalSeq = InLastSeq;
		}

		/// <summary>Appends the current result of one test to the journal, when there is one.</summary>
		public void JournalTestResult(UnrealAutomatedTestResult Test)
		{
			if (HasJournal)
			{
				UnrealAutomationPassJournal.Append(JournalPath, new UnrealAutomationJournalRecord { Type = UnrealAutomationPassJournal.TypeTestResult, Seq = ++JournalSeq, TestResult = Test });
			}
		}

		/// <summary>Appends a device record to the journal, when there is one.</summary>
		public void JournalDevice(UnrealAutomationDevice Device)
		{
			if (HasJournal)
			{
				UnrealAutomationPassJournal.Append(JournalPath, new UnrealAutomationJournalRecord { Type = UnrealAutomationPassJournal.TypeDevice, Seq = ++JournalSeq, Device = Device });
			}
		}

		/// <summary>Writes index.json and, with a journal, appends a snapshot marker, returning false when the file could not be written.</summary>
		public bool WriteSnapshot()
		{
			// The counters follow the per-test states, whichever path changed them.
			RecomputeSummary();
			if (!HasJournal)
			{
				return WriteToJson();
			}
			// The render carries its own timestamp. The marker is appended only once the file was written.
			ReportCreatedOn = System.DateTime.UtcNow.ToString("yyyy.MM.dd-HH.mm.ss", CultureInfo.InvariantCulture);
			if (!WriteToJson())
			{
				return false;
			}
			int Covered = JournalSeq;
			UnrealAutomationPassJournal.Append(JournalPath, new UnrealAutomationJournalRecord { Type = UnrealAutomationPassJournal.TypeSnapshot, Seq = ++JournalSeq, Snapshot = new UnrealAutomationJournalSnapshot { Seq = Covered, File = "index.json" } });
			// The marker's number is covered whether or not its line was written: nothing stands between it and the record the file names.
			SnapshotSeq = JournalSeq;
			return true;
		}

		/// <summary>Recounts the state counters from Tests, leaving the pass duration alone since a fold restores it from the records.</summary>
		public void RecomputeSummary()
		{
			Succeeded = 0;
			SucceededWithWarnings = 0;
			Failed = 0;
			NotRun = 0;
			InProcess = 0;
			foreach (UnrealAutomatedTestResult Test in Tests)
			{
				switch (Test.State)
				{
					case TestStateType.Success:
						if (Test.HasWarnings)
						{
							SucceededWithWarnings++;
						}
						else
						{
							Succeeded++;
						}
						break;
					case TestStateType.Fail:
						Failed++;
						break;
					case TestStateType.NotRun:
						NotRun++;
						break;
					case TestStateType.InProcess:
						InProcess++;
						break;
				}
			}
		}

		public void SetFilePath(string InFilePath)
		{
			FilePath = InFilePath;
		}

		public UnrealAutomatedTestPassResults()
		{
			Devices = new List<UnrealAutomationDevice>();
			Tests = new List<UnrealAutomatedTestResult>();
		}

		public UnrealAutomatedTestResult AddTest(UnrealAutomatedTestResult Test)
		{
			Tests.Add(Test);

			switch (Test.State)
			{
				case TestStateType.Success:
					if (Test.HasWarnings)
					{
						SucceededWithWarnings++;
					}
					else
					{
						Succeeded++;
					}
					break;
				case TestStateType.Fail:
					Failed++;
					break;
				case TestStateType.NotRun:
					NotRun++;
					break;
				case TestStateType.InProcess:
					InProcess++;
					break;
			}

			return Test;
		}

		/// <summary>
		/// Load Unreal Automated Test Results from json report
		/// </summary>
		/// <param name="FilePath"></param>
		public static UnrealAutomatedTestPassResults LoadFromJson(string FilePath)
		{
			JsonSerializerOptions Options = new JsonSerializerOptions
			{
				PropertyNameCaseInsensitive = true
			};
			string JsonString = File.ReadAllText(FilePath);
			UnrealAutomatedTestPassResults JsonTestPassResults = JsonSerializer.Deserialize<UnrealAutomatedTestPassResults>(JsonString, Options);
			JsonTestPassResults.SetFilePath(FilePath);
			return JsonTestPassResults;
		}

		/// <summary>
		/// Write json data into a file
		/// </summary>
		/// <param name="InFilePath"></param>
		public bool WriteToJson(string InFilePath = null)
		{
			if (!string.IsNullOrEmpty(InFilePath))
			{
				SetFilePath(InFilePath);
			}
			if (string.IsNullOrEmpty(FilePath))
			{
				throw new AutomationException("Can't Write to Json. FilePath is not specified.");
			}

			string OutputTestDataDir = Path.GetDirectoryName(FilePath);
			if (!Directory.Exists(OutputTestDataDir))
			{
				Directory.CreateDirectory(OutputTestDataDir);
			}

			Log.Verbose("Writing Json to file {0}", FilePath);
			// Written to a temp file and moved over the report, so a reader never sees a partial document (rule 5 in AutomationPassJournal.h).
			string TempFilePath = FilePath + ".tmp";
			string Json = null;
			try
			{
				Json = JsonSerializer.Serialize(this, new JsonSerializerOptions { WriteIndented = true });
				File.WriteAllText(TempFilePath, Json);
				File.Move(TempFilePath, FilePath, true);
				return true;
			}
			catch (Exception Ex)
			{
				try { File.Delete(TempFilePath); } catch (Exception) { }
				if (Json == null)
				{
					Log.Error("Failed to serialize the json report for {0}. {1}", FilePath, Ex);
					return false;
				}
				// The replacement may fail with the previous file standing or removed. Writing in place is the last resort either way: the file
				// is left torn or empty only if this process dies mid-write or the disk is full (rule 5 in AutomationPassJournal.h).
				try
				{
					File.WriteAllText(FilePath, Json);
					Log.Warning("Wrote json file {0} in place after the replacement failed. {1}", FilePath, Ex.Message);
					return true;
				}
				catch (Exception InPlaceEx)
				{
					Log.Error("Failed to save json file {0}: the replacement failed ({1}) and so did the in-place write ({2}); the previous file stands, is torn by the last write, or none does.", FilePath, Ex.Message, InPlaceEx.Message);
					return false;
				}
			}
		}
	}

	public class UnrealAutomationJournalPlannedTest
	{
		[JsonPropertyName("testDisplayName")]
		public string TestDisplayName { get; set; }
		[JsonPropertyName("fullTestPath")]
		public string FullTestPath { get; set; }
		[JsonPropertyName("tags")]
		public List<string> Tags { get; set; }
	}

	public class UnrealAutomationJournalHeader
	{
		[JsonPropertyName("formatVersion")]
		public int FormatVersion { get; set; }
		[JsonPropertyName("startedOn")]
		public string StartedOn { get; set; }
		[JsonPropertyName("reportExportPath")]
		public string ReportExportPath { get; set; }
		/// <summary>The pass this journal records (rule 2 in AutomationPassJournal.h).</summary>
		[JsonPropertyName("passId")]
		public string PassId { get; set; }
		[JsonPropertyName("devices")]
		public List<UnrealAutomationDevice> Devices { get; set; }
		[JsonPropertyName("plannedTests")]
		public List<UnrealAutomationJournalPlannedTest> PlannedTests { get; set; }
	}

	public class UnrealAutomationJournalTestStarted
	{
		[JsonPropertyName("fullTestPath")]
		public string FullTestPath { get; set; }
		[JsonPropertyName("deviceInstance")]
		public List<string> DeviceInstance { get; set; }
		[JsonPropertyName("dateTime")]
		public string DateTime { get; set; }
	}

	public class UnrealAutomationJournalComparisonExport
	{
		[JsonPropertyName("directory")]
		public string Directory { get; set; }
	}

	/// <summary>A marker that index.json was rendered at record Seq, one below the marker's own number, which readers compare against.</summary>
	public class UnrealAutomationJournalSnapshot
	{
		[JsonPropertyName("seq")]
		public int Seq { get; set; }
		[JsonPropertyName("file")]
		public string File { get; set; }
	}

	/// <summary>One line of the pass journal, with Type naming the one payload property that is set.</summary>
	public class UnrealAutomationJournalRecord
	{
		[JsonPropertyName("type")]
		public string Type { get; set; }
		[JsonPropertyName("seq")]
		public int Seq { get; set; }
		[JsonPropertyName("header")]
		public UnrealAutomationJournalHeader Header { get; set; }
		[JsonPropertyName("device")]
		public UnrealAutomationDevice Device { get; set; }
		[JsonPropertyName("testStarted")]
		public UnrealAutomationJournalTestStarted TestStarted { get; set; }
		[JsonPropertyName("testResult")]
		public UnrealAutomatedTestResult TestResult { get; set; }
		[JsonPropertyName("comparisonExport")]
		public UnrealAutomationJournalComparisonExport ComparisonExport { get; set; }
		[JsonPropertyName("snapshot")]
		public UnrealAutomationJournalSnapshot Snapshot { get; set; }
		/// <summary>On a controller testResult record: the pass total as the controller held it after that result.</summary>
		[JsonPropertyName("passDuration")]
		public float? PassDuration { get; set; }
		/// <summary>On a controller testResult record: the comparison export that result completed, carried on the same record.</summary>
		[JsonPropertyName("comparisonExportDirectory")]
		public string ComparisonExportDirectory { get; set; }
	}

	/// <summary>Reads and appends the pass journal, report.events.jsonl, under the invariants listed in AutomationPassJournal.h.</summary>
	public static class UnrealAutomationPassJournal
	{
		public const string FileName = "report.events.jsonl";
		public const string TypeHeader = "header";
		public const string TypeDevice = "device";
		public const string TypeTestStarted = "testStarted";
		public const string TypeTestResult = "testResult";
		public const string TypeComparisonExport = "comparisonExport";
		public const string TypeSnapshot = "snapshot";

		public static string GetPath(string ReportDir)
		{
			return Path.Combine(ReportDir, FileName);
		}

		public static bool Exists(string ReportDir)
		{
			return File.Exists(GetPath(ReportDir));
		}

		/// <summary>Moves index.json.tmp into place when index.json is absent, finishing a replacement a crash cut short.</summary>
		public static void FinishInterruptedSnapshot(string ReportDir)
		{
			string JsonReportFile = Path.Combine(ReportDir, "index.json");
			string TempFile = JsonReportFile + ".tmp";
			if (!File.Exists(JsonReportFile) && File.Exists(TempFile))
			{
				try
				{
					File.Move(TempFile, JsonReportFile);
					Log.Warning("index.json under '{0}' was absent beside a replacement (complete, or torn if the crash cut the temp write itself); the replacement was moved into place.", ReportDir);
				}
				catch (Exception Ex) when (Ex is IOException || Ex is UnauthorizedAccessException)
				{
					Log.Warning("index.json.tmp under '{0}' could not be moved into place. {1}", ReportDir, Ex.Message);
				}
			}
		}

		/// <summary>The pass id of the first header, empty when it carries none, null when the first readable record is not a header.</summary>
		public static string ReadPassId(string ReportDir)
		{
			JsonSerializerOptions Options = new JsonSerializerOptions { PropertyNameCaseInsensitive = true };
			foreach (string RawLine in File.ReadLines(GetPath(ReportDir)))
			{
				string Line = RawLine.Trim();
				if (Line.Length == 0)
				{
					continue;
				}
				UnrealAutomationJournalRecord Record;
				try
				{
					Record = JsonSerializer.Deserialize<UnrealAutomationJournalRecord>(Line, Options);
				}
				catch (Exception Ex) when (Ex is not OutOfMemoryException)
				{
					// A torn or unreadable line before the first header is skipped, since the header a relaunch wrote follows it.
					continue;
				}
				return Record != null && Record.Type == TypeHeader && Record.Header != null ? Record.Header.PassId ?? string.Empty : null;
			}
			return null;
		}


		/// <summary>Folds the whole journal under ReportDir into pass results, null when it holds no readable header.</summary>
		public static UnrealAutomatedTestPassResults Load(string ReportDir, out int LastSeq, out int DroppedLines)
		{
			return Load(ReportDir, out LastSeq, out DroppedLines, out _);
		}

		/// <summary>As above, with MissingRecords counting the numbers absent after the first header (rule 4 in AutomationPassJournal.h).</summary>
		public static UnrealAutomatedTestPassResults Load(string ReportDir, out int LastSeq, out int DroppedLines, out int MissingRecords)
		{
			return Fold(ReportDir, new UnrealAutomatedTestPassResults(), 0, true, out LastSeq, out DroppedLines, out MissingRecords);
		}

		/// <summary>Replays the journal records numbered above its journalSeq onto the snapshot (rule 3 in AutomationPassJournal.h).</summary>
		public static UnrealAutomatedTestPassResults Replay(string ReportDir, UnrealAutomatedTestPassResults Snapshot, out int LastSeq, out int DroppedLines, out int MissingRecords)
		{
			return Fold(ReportDir, Snapshot, Snapshot.JournalSeq, false, out LastSeq, out DroppedLines, out MissingRecords);
		}

		private static UnrealAutomatedTestPassResults Fold(string ReportDir, UnrealAutomatedTestPassResults Results, int AfterSeq, bool bRequireHeader, out int LastSeq, out int DroppedLines, out int MissingRecords)
		{
			JsonSerializerOptions Options = new JsonSerializerOptions { PropertyNameCaseInsensitive = true };
			HashSet<int> SeenSeqs = new HashSet<int>();
			float? LastPassDuration = null;
			int LastMarkerSeq = 0;
			// Missing numbers are counted from the first header, not from one (rule 1 in AutomationPassJournal.h).
			int FirstHeaderSeq = 0;
			MissingRecords = 0;
			// Test paths compare as the controller's TMap<FString> does, without case.
			Dictionary<string, int> IndexByPath = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			for (int Index = 0; Index < Results.Tests.Count; Index++)
			{
				IndexByPath[Results.Tests[Index].FullTestPath] = Index;
			}
			bool bHaveHeader = false;
			LastSeq = 0;
			DroppedLines = 0;

			int FindOrAdd(string FullTestPath)
			{
				if (!IndexByPath.TryGetValue(FullTestPath, out int Index))
				{
					Index = Results.Tests.Count;
					// The shape the controller renders for a never-run test: empty lists and the invalid date, which the Horde converters expect.
					Results.Tests.Add(new UnrealAutomatedTestResult
					{
						FullTestPath = FullTestPath,
						State = TestStateType.NotRun,
						Tags = new List<string>(),
						DeviceInstance = new List<string>(),
						DateTime = UnrealAutomationEntry.InvalidDateTime
					});
					IndexByPath[FullTestPath] = Index;
				}
				return Index;
			}

			void MergeDevice(UnrealAutomationDevice Device)
			{
				int Index = Results.Devices.FindIndex(Known => Known.Instance == Device.Instance);
				if (Index >= 0)
				{
					Results.Devices[Index] = Device;
				}
				else
				{
					Results.Devices.Add(Device);
				}
			}

			foreach (string RawLine in File.ReadLines(GetPath(ReportDir)))
			{
				string Line = RawLine.Trim();
				if (Line.Length == 0)
				{
					continue;
				}
				UnrealAutomationJournalRecord Record;
				try
				{
					Record = JsonSerializer.Deserialize<UnrealAutomationJournalRecord>(Line, Options);
				}
				catch (Exception Ex) when (Ex is not OutOfMemoryException)
				{
					// A torn or damaged line is dropped and the records around it stand (rule 6 in AutomationPassJournal.h).
					DroppedLines++;
					continue;
				}
				if (Record == null || string.IsNullOrEmpty(Record.Type) || !HasPayload(Record))
				{
					DroppedLines++;
					continue;
				}
				LastSeq = Math.Max(LastSeq, Record.Seq);
				if (AfterSeq > 0 && Record.Seq <= AfterSeq)
				{
					// Covered by the snapshot the fold starts from.
					continue;
				}
				if (Record.Seq >= 1)
				{
					// A record with no usable number comes from a damaged journal and must not hide a gap.
					SeenSeqs.Add(Record.Seq);
					if (Record.Type == TypeSnapshot)
					{
						LastMarkerSeq = Math.Max(LastMarkerSeq, Record.Seq);
					}
				}
				if (Record.PassDuration.HasValue)
				{
					LastPassDuration = Record.PassDuration;
				}

				switch (Record.Type)
				{
					case TypeHeader:
						foreach (UnrealAutomationDevice Device in Record.Header.Devices ?? Enumerable.Empty<UnrealAutomationDevice>())
						{
							if (Device != null)
							{
								MergeDevice(Device);
							}
						}
						foreach (UnrealAutomationJournalPlannedTest Planned in Record.Header.PlannedTests ?? Enumerable.Empty<UnrealAutomationJournalPlannedTest>())
						{
							if (Planned == null || string.IsNullOrEmpty(Planned.FullTestPath))
							{
								continue;
							}
							UnrealAutomatedTestResult Test = Results.Tests[FindOrAdd(Planned.FullTestPath)];
							if (string.IsNullOrEmpty(Test.TestDisplayName))
							{
								Test.TestDisplayName = Planned.TestDisplayName;
							}
							if (Test.Tags == null || Test.Tags.Count == 0)
							{
								Test.Tags = Planned.Tags ?? new List<string>();
							}
						}
						if (string.IsNullOrEmpty(Results.ReportCreatedOn))
						{
							Results.ReportCreatedOn = Record.Header.StartedOn;
						}
						if (string.IsNullOrEmpty(Results.JournalPassId))
						{
							Results.JournalPassId = Record.Header.PassId;
						}
						if (!bHaveHeader)
						{
							FirstHeaderSeq = Record.Seq;
						}
						bHaveHeader = true;
						break;
					case TypeDevice:
						MergeDevice(Record.Device);
						break;
					case TypeTestStarted:
						{
							UnrealAutomatedTestResult Test = Results.Tests[FindOrAdd(Record.TestStarted.FullTestPath)];
							Test.State = TestStateType.InProcess;
							Test.DeviceInstance = Record.TestStarted.DeviceInstance;
							Test.DateTime = Record.TestStarted.DateTime;
						}
						break;
					case TypeTestResult:
						Results.Tests[FindOrAdd(Record.TestResult.FullTestPath)] = Record.TestResult;
						if (!string.IsNullOrEmpty(Record.ComparisonExportDirectory))
						{
							Results.ComparisonExported = true;
							Results.ComparisonExportDirectory = Record.ComparisonExportDirectory;
						}
						break;
					case TypeComparisonExport:
						Results.ComparisonExported = true;
						Results.ComparisonExportDirectory = Record.ComparisonExport.Directory;
						break;
					case TypeSnapshot:
						// Counted above as LastMarkerSeq.
						break;
					default:
						// A type this reader does not know comes from a newer writer.
						break;
				}
			}

			int CountedFrom = AfterSeq > 0 ? AfterSeq : Math.Max(0, FirstHeaderSeq - 1);
			MissingRecords = Math.Max(0, LastSeq - CountedFrom - SeenSeqs.Count);
			if (bRequireHeader && !bHaveHeader)
			{
				return null;
			}
			float BaseTotalDuration = Results.TotalDuration;
			Results.RecomputeSummary();
			Results.TotalDuration = LastPassDuration ?? (bRequireHeader ? Results.Tests.Sum(T => T.Duration) : BaseTotalDuration);
			// The snapshot covers the record it named, or a later marker's own number.
			Results.SnapshotSeq = Math.Max(AfterSeq, LastMarkerSeq);
			Results.SetFilePath(Path.Combine(ReportDir, "index.json"));
			Results.SetJournal(GetPath(ReportDir), Math.Max(Results.JournalSeq, LastSeq));
			return Results;
		}

		/// <summary>
		/// The pass state from its report directory, index.json with the journal replayed above it or the whole journal when index.json is
		/// absent, unreadable or foreign, and null when the journal has no readable header (rules 2, 3 and 5 in AutomationPassJournal.h).
		/// </summary>
		public static UnrealAutomatedTestPassResults LoadPassState(string ReportDir, out string Description)
		{
			FinishInterruptedSnapshot(ReportDir);
			string JsonReportFile = Path.Combine(ReportDir, "index.json");
			UnrealAutomatedTestPassResults Snapshot = null;
			if (File.Exists(JsonReportFile))
			{
				try
				{
					Snapshot = UnrealAutomatedTestPassResults.LoadFromJson(JsonReportFile);
				}
				catch (Exception Ex)
				{
					// The journal holds every record a torn or damaged index.json was rendered from.
					Log.Warning("The json report '{0}' could not be read; the whole pass journal is folded instead. {1}", JsonReportFile, Ex.Message);
				}
			}
			if (Snapshot != null)
			{
				string JournalPassId = ReadPassId(ReportDir);
				if (JournalPassId == null)
				{
					// No readable header pairs with no snapshot (rule 2 in AutomationPassJournal.h), so the fold below returns null.
					Snapshot = null;
				}
				else if (string.IsNullOrEmpty(Snapshot.JournalPassId) || !string.Equals(Snapshot.JournalPassId, JournalPassId, StringComparison.Ordinal))
				{
					// Another pass's snapshot, or one with no id, is no base for this journal (rule 2 in AutomationPassJournal.h).
					Log.Warning("The json report '{0}' belongs to pass '{1}' and the journal to pass '{2}'; the whole pass journal is folded instead.", JsonReportFile, Snapshot.JournalPassId, JournalPassId);
					Snapshot = null;
				}
			}
			if (Snapshot != null)
			{
				// Replay works on the snapshot itself and moves its number to the journal's last. A snapshot that names no record is replayed
				// from the beginning (rules 3 and 5 in AutomationPassJournal.h).
				int Covered = Snapshot.JournalSeq;
				UnrealAutomatedTestPassResults Replayed = Replay(ReportDir, Snapshot, out int LastSeq, out int DroppedLines, out int MissingRecords);
				Description = $"json report at journal record {Covered}, journal to record {LastSeq}, {DroppedLines} unreadable line(s), {MissingRecords} missing record(s)";
				return Replayed;
			}
			UnrealAutomatedTestPassResults Folded = Load(ReportDir, out int FoldedSeq, out int FoldedDropped, out int FoldedMissing);
			if (Folded != null)
			{
				// With no readable index.json, the markers vouch for no file on disk: nothing is covered and the report is rendered again.
				Folded.SnapshotSeq = 0;
			}
			Description = Folded == null
				? "the pass journal has no readable header"
				: $"pass journal folded to record {FoldedSeq} with {FoldedDropped} unreadable line(s) and {FoldedMissing} missing record(s)";
			return Folded;
		}

		/// <summary>Whether a record of a known type carries its payload (rule 6 in AutomationPassJournal.h).</summary>
		private static bool HasPayload(UnrealAutomationJournalRecord Record)
		{
			switch (Record.Type)
			{
				case TypeHeader: return Record.Header != null;
				case TypeDevice: return Record.Device != null;
				case TypeTestStarted: return Record.TestStarted != null && !string.IsNullOrEmpty(Record.TestStarted.FullTestPath);
				// A result without a state would read as Unknown and undo what the test did.
				case TypeTestResult: return Record.TestResult != null && !string.IsNullOrEmpty(Record.TestResult.FullTestPath) && Record.TestResult.State != TestStateType.Unknown;
				case TypeComparisonExport: return Record.ComparisonExport != null;
				case TypeSnapshot: return Record.Snapshot != null;
				default: return true;
			}
		}

		/// <summary>
		/// Appends one record as a single line, terminating a torn last line first so the record is not lost with it, and returns false when
		/// the file cannot be written, leaving the number unused (rule 4 in AutomationPassJournal.h).
		/// </summary>
		public static bool Append(string JournalPath, UnrealAutomationJournalRecord Record)
		{
			JsonSerializerOptions Options = new JsonSerializerOptions { DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull };
			byte[] Line = Encoding.UTF8.GetBytes(JsonSerializer.Serialize(Record, Options) + "\n");
			try
			{
				using FileStream Stream = new FileStream(JournalPath, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.Read);
				if (Stream.Length > 0)
				{
					Stream.Seek(-1, SeekOrigin.End);
					if (Stream.ReadByte() != '\n')
					{
						Stream.WriteByte((byte)'\n');
					}
				}
				Stream.Seek(0, SeekOrigin.End);
				Stream.Write(Line, 0, Line.Length);
				return true;
			}
			catch (Exception Ex) when (Ex is IOException || Ex is UnauthorizedAccessException)
			{
				Log.Error("Failed to append to the pass journal {0}. {1}", JournalPath, Ex);
				return false;
			}
		}
	}
}
