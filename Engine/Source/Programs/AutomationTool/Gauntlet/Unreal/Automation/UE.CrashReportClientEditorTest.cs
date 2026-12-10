// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.Versioning;
using System.Text.RegularExpressions;
using System.Xml;
using System.Xml.Linq;
using EpicGames.Core;
using Gauntlet;
using Log = Gauntlet.Log;

namespace UE;

[SupportedOSPlatform("windows")]
internal sealed partial class CrashReportClientEditorTest : CrashReportClientTestBase
{
	private enum ScenarioType
	{
		CloseWindow,

		SystemClose,

		Kill,

		SecondEditor,

		Crash,

		Ensure,

		CrashSend,

		EnsureSend,
	}

	private const string EngineInitializedLine = "Engine is initialized.";
	private const string HandledEnsureLine = "=== Handled ensure: ===";
	private const string DebugCrashArgument = "-ExecCmds=debug crash";
	private const string DataRouterDisabledLine = "DataRouter disabled";
	private const string UnparsedCallstackLine = "Unable to parse callstack from log";
	private const string ReportCrashEvent = "CrashReportClient.ReportCrash";
	private const string ReportCrashUploadedEvent = "CrashReportClient.ReportCrashUploaded";
	private const string ReportEnsureEvent = "CrashReportClient.ReportEnsure";
	private const string ReportEnsureUploadedEvent = "CrashReportClient.ReportEnsureUploaded";

	// The editor ignores close requests during startup.
	private const int ReadyFrameCount = 30;

	private static readonly TimeSpan s_editorStartTimeout = TimeSpan.FromMinutes(15);
	private static readonly TimeSpan s_monitorStartTimeout = TimeSpan.FromMinutes(2);
	private static readonly TimeSpan s_editorExitTimeout = TimeSpan.FromMinutes(2);
	private static readonly TimeSpan s_monitorExitTimeout = TimeSpan.FromSeconds(20);
	private static readonly TimeSpan s_crashWindowTimeout = TimeSpan.FromMinutes(1);
	private static readonly TimeSpan s_ensureTimeout = TimeSpan.FromMinutes(2);
	private static readonly TimeSpan s_uploadTimeout = TimeSpan.FromMinutes(2);

	private sealed record AnalyticsEvent(int Index, string Text);

	private CrashReportClientUploadReceiver? _uploadReceiver;
	private Process? _editor;
	private Process? _editorMonitor;
	private Process? _secondEditor;
	private Process? _secondEditorMonitor;
	private FileReference? _secondEditorLog;
	private int _secondEditorCount;
	private readonly HashSet<int> _editorIds = [];

	public CrashReportClientEditorTest(UnrealTestContext InContext)
		: base(InContext)
	{
	}

	private Process Editor => Known(_editor, "The editor process");

	private Process EditorMonitor => Known(_editorMonitor, "The editor's CrashReportClientEditor");

	private Process SecondEditor => Known(_secondEditor, "The second editor process");

	private Process SecondEditorMonitor => Known(_secondEditorMonitor, "The second editor's CrashReportClientEditor");

	private ScenarioType Scenario
		=> Enum.Parse<ScenarioType>(Context.TestParams.ParseValue("Scenario", nameof(ScenarioType.CloseWindow)), true);

	private bool IsCrashScenario => Scenario is ScenarioType.Crash or ScenarioType.CrashSend;

	private bool IsEnsureScenario => Scenario is ScenarioType.Ensure or ScenarioType.EnsureSend;

	private bool SendsReports => Scenario is ScenarioType.CrashSend or ScenarioType.EnsureSend;

	private bool ReadsCrashReportClientLog => Scenario is ScenarioType.Crash or ScenarioType.CrashSend or ScenarioType.EnsureSend;

	// The editor passes it to CrashReportClientEditor unquoted, so the path must not contain spaces.
	private FileReference CrashReportClientLog
		=> FileReference.Combine(Context.Options.ProjectPath.Directory, "Saved", "Logs", "CrashReportClient.log");

	protected override bool ExpectsCrash => IsCrashScenario;

	public override UnrealGame.UnrealTestConfig GetConfiguration()
	{
		UnrealGame.UnrealTestConfig config = base.GetConfiguration();
		if (Scenario == ScenarioType.SecondEditor)
		{
			_ = GetRequiredParam("SecondProject");
		}

		// Unattended runs skip the crash window.
		config.Attended = true;
		config.MaxDuration = (float)TimeSpan.FromMinutes(40).TotalSeconds;
		config.IgnoreEnsures = IsEnsureScenario;

		UnrealTestRole editor = config.RequireRole(UnrealTargetRole.Editor);
		editor.CommandLine += " " + CommandLineArguments.Join(SendsReports ? GetLocalUploadArguments() : NoUploadArguments);
		if (ReadsCrashReportClientLog)
		{
			editor.CommandLine += " " + CommandLineArguments.Join([$"-AbsCrashReportClientLog={CrashReportClientLog}"]);
		}
		if (IsCrashScenario)
		{
			editor.CommandLine += " -ExecCmds=\"debug crash\"";
		}
		else if (IsEnsureScenario)
		{
			editor.CommandLine += " -ExecCmds=\"debug ensure\"";
		}

		return config;
	}

	public override void StopTest(StopReason InReason)
	{
		try
		{
			base.StopTest(InReason);
		}
		finally
		{
			if (FileReference.Exists(CrashReportClientLog))
			{
				DirectoryReference artifactFolder = new(ArtifactPath);
				DirectoryReference.CreateDirectory(artifactFolder);
				FileReference.Copy(CrashReportClientLog, FileReference.Combine(artifactFolder, CrashReportClientLog.GetFileName()), true);
			}
		}
	}

	// The receiver lives until every pass is done: each pass's command line, built once, points at its port.
	public override void CleanupTest()
	{
		try
		{
			base.CleanupTest();
		}
		finally
		{
			_uploadReceiver?.Dispose();
			_uploadReceiver = null;
		}
	}

	public override bool StartTest(int Pass, int InNumPasses)
	{
		_editor = null;
		_editorMonitor = null;
		_secondEditor = null;
		_secondEditorMonitor = null;
		_editorIds.Clear();
		return base.StartTest(Pass, InNumPasses);
	}

	protected override void AddSteps()
	{
		AddStep("the editor process", s_editorStartTimeout, TryFindEditor);
		AddStep(
			"one CrashReportClientEditor monitoring the editor",
			s_monitorStartTimeout,
			() => TryFindMonitor(Editor, out _editorMonitor)
		);

		switch (Scenario)
		{
			case ScenarioType.CloseWindow:
				AddCloseSteps("close the editor with its close button", CrashReportClientProcesses.CloseWindow);
				break;
			case ScenarioType.SystemClose:
				AddCloseSteps("close the editor as Alt+F4 does", CrashReportClientProcesses.SystemCloseWindow);
				break;
			case ScenarioType.Kill:
				AddCloseSteps("end the editor process", Kill);
				break;
			case ScenarioType.SecondEditor:
				AddSecondEditorSteps();
				break;
			case ScenarioType.Crash:
				AddCrashSteps();
				break;
			case ScenarioType.Ensure:
				AddStep("the editor main window", s_editorStartTimeout, IsEditorReady);
				AddStep(
					"the ensure in the editor log",
					s_ensureTimeout,
					() => GetRoleOutput().Contains(HandledEnsureLine, StringComparison.Ordinal)
				);
				AddCloseSteps("close the editor with its close button", CrashReportClientProcesses.CloseWindow);
				break;
			case ScenarioType.CrashSend:
				AddCrashSendSteps();
				break;
			case ScenarioType.EnsureSend:
				AddEnsureSendSteps();
				break;
			default:
				throw new ArgumentException($"Unknown scenario {Scenario}");
		}
	}

	protected override void CheckRoleLog(UnrealLog log)
	{
		if (!IsCrashScenario)
		{
			Check(log.FatalError == null, $"The editor reported an unexpected fatal error: {log.FatalError?.Message}");
		}
		if (IsEnsureScenario)
		{
			Check(log.Ensures.Any(), "The editor log has no ensure after \"debug ensure\"");
			// Gauntlet's log parser stores this placeholder when it finds no frames.
			Check(
				log.Ensures.All(ensure => ensure.Callstack.Length > 0 && !ensure.Callstack.Contains(UnparsedCallstackLine)),
				"An ensure in the editor log has no callstack"
			);
		}
	}

	protected override IEnumerable<int> GetCrashReportClientsToStop()
		=> CrashReportClientProcesses.GetProcessIdsMonitoring(_editorIds);

	private void AddCloseSteps(string description, Func<Process, bool> close)
	{
		if (!IsEnsureScenario)
		{
			AddStep("the editor main window", s_editorStartTimeout, IsEditorReady);
		}
		AddStep(description, s_editorExitTimeout, () => close(Editor));
		AddStep("the editor to exit", s_editorExitTimeout, () => Editor.HasExited);
		AddStep("the editor's CrashReportClientEditor to exit", s_monitorExitTimeout, () => EditorMonitor.HasExited);
	}

	private void AddSecondEditorSteps()
	{
		FileReference secondProject = new(GetRequiredParam("SecondProject"));

		AddStep("the editor main window", s_editorStartTimeout, IsEditorReady);
		AddStep("start a second editor", s_editorExitTimeout, () => StartSecondEditor(secondProject, []));
		AddStep(
			"one CrashReportClientEditor monitoring the second editor",
			s_monitorStartTimeout,
			() => TryFindMonitor(SecondEditor, out _secondEditorMonitor)
		);
		AddStep("each editor to keep exactly one monitor", s_monitorStartTimeout, EachEditorHasOneMonitor);
		AddStep("end the second editor", s_editorExitTimeout, () => Kill(SecondEditor));
		AddStep(
			"the second editor's CrashReportClientEditor to exit",
			s_monitorExitTimeout,
			() => SecondEditor.HasExited && SecondEditorMonitor.HasExited
		);
		AddStep(
			"start a second editor that crashes",
			s_editorExitTimeout,
			() => StartSecondEditor(secondProject, [DebugCrashArgument])
		);
		AddStep(
			"one CrashReportClientEditor monitoring the crashing editor",
			s_monitorStartTimeout,
			() => TryFindMonitor(SecondEditor, out _secondEditorMonitor)
		);
		AddStep("the crashing editor to exit", s_editorStartTimeout, () => SecondEditor.HasExited);
		AddStep("the debug crash in the crashing editor's log", s_crashWindowTimeout, CheckSecondEditorDebugCrash);
		AddStep(
			"the crash window of the crashed editor",
			s_crashWindowTimeout,
			() => CrashReportClientProcesses.HasWindow(SecondEditorMonitor)
		);
		AddStep(
			"only the crashed editor's CrashReportClientEditor to show a window",
			s_crashWindowTimeout,
			CheckOnlyCrashedEditorShowsWindow
		);
		AddStep(
			"close the crash window",
			s_crashWindowTimeout,
			() => CrashReportClientProcesses.CloseWindow(SecondEditorMonitor)
		);
		AddStep(
			"the crash window's CrashReportClientEditor to exit",
			s_crashWindowTimeout,
			() => SecondEditorMonitor.HasExited
		);
	}

	private void AddCrashSteps()
	{
		AddStep("the editor to crash and exit", s_editorStartTimeout, () => Editor.HasExited);
		AddStep("the crash window", s_crashWindowTimeout, () => CrashReportClientProcesses.HasWindow(EditorMonitor));
		AddStep("exactly one CrashReportClient window", s_crashWindowTimeout, CheckOneCrashWindow);
		AddStep("the crash folder of the editor", s_crashWindowTimeout, CheckCrashFolder);
		AddStep(
			"CrashReportClient to have no upload address, which disables both send buttons (UE-TC-13560)",
			s_crashWindowTimeout,
			() => ReadCrashReportClientLog().Contains(DataRouterDisabledLine, StringComparison.Ordinal)
		);
		AddStep(
			"close the crash window with its close button",
			s_crashWindowTimeout,
			() => CrashReportClientProcesses.CloseWindow(EditorMonitor)
		);
		AddStep(
			"the crash window's CrashReportClientEditor to exit",
			s_crashWindowTimeout,
			() => EditorMonitor.HasExited
		);
		AddStep("CrashReportClientEditor to exit without an error", s_crashWindowTimeout, CheckMonitorExitCode);
	}

	// UE-TC-13559. CrashReportClient sends ReportCrash when it shows the crash window, before anything is clicked.
	private void AddCrashSendSteps()
	{
		AddStep("the editor to crash and exit", s_editorStartTimeout, () => Editor.HasExited);
		AddStep("the crash window", s_crashWindowTimeout, () => CrashReportClientProcesses.HasWindow(EditorMonitor));
		AddStep("the crash folder of the editor", s_crashWindowTimeout, CheckCrashFolder);
		AddStep(
			$"the {ReportCrashEvent} event in CrashReportClient's log (UE-TC-13559)",
			s_crashWindowTimeout,
			() => FindAnalyticsEvent(ReadCrashReportClientLog(), ReportCrashEvent) != null
		);
		AddStep(
			"send the report from the crash window with Enter, as Send and Close does",
			s_crashWindowTimeout,
			() => CrashReportClientProcesses.PressEnter(EditorMonitor)
		);
		AddStep("the crash window's CrashReportClientEditor to exit after sending", s_uploadTimeout, () => EditorMonitor.HasExited);
		AddUploadedSteps(ReportCrashEvent, ReportCrashUploadedEvent, "UE-TC-13559");
		AddStep("CrashReportClientEditor to exit without an error", s_crashWindowTimeout, CheckMonitorExitCode);
	}

	// UE-TC-13561. Ensures are reported without a window when unattended bug reports are on.
	private void AddEnsureSendSteps()
	{
		AddStep("the editor main window", s_editorStartTimeout, IsEditorReady);
		AddStep(
			"the ensure in the editor log",
			s_ensureTimeout,
			() => GetRoleOutput().Contains(HandledEnsureLine, StringComparison.Ordinal)
		);
		AddStep(
			$"the {ReportEnsureEvent} event in CrashReportClient's log (UE-TC-13561)",
			s_uploadTimeout,
			() => FindAnalyticsEvent(ReadCrashReportClientLog(), ReportEnsureEvent) != null
		);
		// The ensure report is uploaded while the editor keeps running.
		AddUploadedSteps(ReportEnsureEvent, ReportEnsureUploadedEvent, "UE-TC-13561");
		AddCloseSteps("close the editor with its close button", CrashReportClientProcesses.CloseWindow);
	}

	private void AddUploadedSteps(string reportEvent, string uploadedEvent, string caseKey)
	{
		AddStep(
			$"a successful upload in the {uploadedEvent} event after {reportEvent} ({caseKey})",
			s_uploadTimeout,
			() => CheckUploadedEvent(reportEvent, uploadedEvent)
		);
		AddStep("the upload at the local crash report receiver", s_uploadTimeout, CheckReceivedUpload);
	}

	// The reports go to a local receiver. The analytics events go to the telemetry address compiled into
	// CrashReportClient, which the command line can't change.
	private IReadOnlyList<string> GetLocalUploadArguments()
	{
		_uploadReceiver ??= new CrashReportClientUploadReceiver();
		return
		[
			$"-ini:Engine:[CrashReportClient]:DataRouterUrl={_uploadReceiver.Url}",
			"-ini:EditorSettings:[/Script/UnrealEd.AnalyticsPrivacySettings]:bSendUsageData=True",
			"-ini:EditorSettings:[/Script/UnrealEd.CrashReportsPrivacySettings]:bSendUnattendedBugReports=True",
			"-TelemetryTesting",
		];
	}

	private bool CheckUploadedEvent(string reportEvent, string uploadedEvent)
	{
		string log = ReadCrashReportClientLog();
		AnalyticsEvent? uploaded = FindAnalyticsEvent(log, uploadedEvent);
		if (uploaded == null)
		{
			return false;
		}

		AnalyticsEvent? report = FindAnalyticsEvent(log, reportEvent);
		Check(report != null && report.Index < uploaded.Index, $"CrashReportClient sent {uploadedEvent} without {reportEvent} before it");
		Check(
			UploadResultRegex().IsMatch(uploaded.Text) && UploadResponseCodeRegex().IsMatch(uploaded.Text),
			$"{uploadedEvent} doesn't report a successful upload (Result true, ResponseCode 200): {uploaded.Text}"
		);
		return true;
	}

	private bool CheckReceivedUpload() => (_uploadReceiver?.UploadCount ?? 0) > 0;

	private bool CheckSecondEditorDebugCrash()
	{
		FileReference log = _secondEditorLog ?? throw new InvalidOperationException("The crashing editor's log is not known yet");
		string text = ReadSharedFile(log);
		Check(text.Contains(DebugCrashMessage, StringComparison.Ordinal), $"The crashing editor's log has no \"{DebugCrashMessage}\": {log}");
		return true;
	}

	// With -TelemetryTesting, CrashReportClient logs each analytics request's JSON payload on one line. Events contain
	// nested objects, so an event's text runs from its name to the next event or the end of the line.
	private static AnalyticsEvent? FindAnalyticsEvent(string log, string eventName)
	{
		foreach (Match match in AnalyticsEventNameRegex().Matches(log))
		{
			if (match.Groups["Name"].Value != eventName)
			{
				continue;
			}

			int end = log.IndexOf('\n', match.Index);
			if (end < 0)
			{
				end = log.Length;
			}
			Match next = AnalyticsEventNameRegex().Match(log, match.Index + match.Length);
			if (next.Success && next.Index < end)
			{
				end = next.Index;
			}
			return new AnalyticsEvent(match.Index, log[match.Index..end]);
		}
		return null;
	}

	private string ReadCrashReportClientLog() => ReadSharedFile(CrashReportClientLog);

	// Logs are read while their process may still be writing them.
	private static string ReadSharedFile(FileReference file)
	{
		try
		{
			using FileStream stream = new(
				file.FullName,
				FileMode.Open,
				FileAccess.Read,
				FileShare.ReadWrite | FileShare.Delete
			);
			using StreamReader reader = new(stream);
			return reader.ReadToEnd();
		}
		catch (Exception ex) when (ex is FileNotFoundException || ex is DirectoryNotFoundException)
		{
			return String.Empty;
		}
	}

	private bool TryFindEditor()
	{
		_editor = GetRoleProcess();
		if (_editor == null)
		{
			return false;
		}
		_editorIds.Add(_editor.Id);
		return true;
	}

	private bool TryFindMonitor(Process editor, out Process? monitor)
	{
		monitor = null;
		IReadOnlyList<int> monitorIds = CrashReportClientProcesses.GetMonitorProcessIds(editor.Id);
		if (monitorIds.Count > 1)
		{
			Fail($"{monitorIds.Count} CrashReportClientEditor processes monitor editor {editor.Id}; expected one");
			return true;
		}

		Process? process = monitorIds.Count == 1 ? CrashReportClientProcesses.TryOpen(monitorIds[0]) : null;
		if (process == null)
		{
			if (editor.HasExited)
			{
				Fail($"Editor {editor.Id} exited before its CrashReportClientEditor was found");
				return true;
			}
			return false;
		}
		monitor = Own(process);
		Log.Info("CrashReportClientEditor {Monitor} monitors editor {Editor}", process.Id, editor.Id);
		return true;
	}

	private bool EachEditorHasOneMonitor()
	{
		if (Editor.HasExited || SecondEditor.HasExited)
		{
			Fail("An editor exited while both should be running");
			return true;
		}
		return CrashReportClientProcesses.GetMonitorProcessIds(Editor.Id).Count == 1
			&& CrashReportClientProcesses.GetMonitorProcessIds(SecondEditor.Id).Count == 1;
	}

	private bool CheckOnlyCrashedEditorShowsWindow()
	{
		int windowCount = CrashReportClientProcesses.CountWindows(TestStartTime);
		bool firstMonitorHasWindow = CrashReportClientProcesses.HasWindow(EditorMonitor);
		string found = $"{windowCount} windows; the first editor's monitor has a window: {firstMonitorHasWindow}";
		Check(
			windowCount == 1 && !firstMonitorHasWindow && !Editor.HasExited,
			$"Expected only the crashed editor's monitor to show a window while the first editor runs: {found}"
		);
		return true;
	}

	private bool CheckOneCrashWindow()
	{
		int windowCount = CrashReportClientProcesses.CountWindows(TestStartTime);
		Check(windowCount == 1, $"Expected one CrashReportClient window after the crash; found {windowCount}");
		return true;
	}

	private bool CheckCrashFolder()
	{
		foreach (DirectoryReference folder in GetCrashFolders())
		{
			FileReference contextFile = FileReference.Combine(folder, "CrashContext.runtime-xml");
			if (Directory.GetCreationTimeUtc(folder.FullName) < TestStartTime || !FileReference.Exists(contextFile))
			{
				continue;
			}

			XDocument context;
			try
			{
				context = XDocument.Load(contextFile.FullName);
			}
			catch (XmlException)
			{
				// Still being written.
				return false;
			}

			if (GetElementValue(context, "ProcessId") != Editor.Id.ToString(CultureInfo.InvariantCulture))
			{
				continue;
			}

			Log.Info("Crash folder of the editor: {Folder}", folder);
			string errorMessage = GetElementValue(context, "ErrorMessage");
			Check(
				errorMessage.Contains(DebugCrashMessage, StringComparison.Ordinal),
				$"The crash context error message does not contain \"{DebugCrashMessage}\": {errorMessage}"
			);
			Check(
				FileReference.Exists(FileReference.Combine(folder, "UEMinidump.dmp")),
				$"The crash folder has no UEMinidump.dmp: {folder}"
			);
			string logName = GetEditorLogFileName();
			Check(
				FileReference.Exists(FileReference.Combine(folder, logName)),
				$"The crash folder has no {logName}: {folder}"
			);
			return true;
		}
		return false;
	}

	private IEnumerable<DirectoryReference> GetCrashFolders()
	{
		DirectoryReference projectFolder = Context.Options.ProjectPath.Directory;
		List<DirectoryReference> savedFolders = [DirectoryReference.Combine(projectFolder, "Saved")];
		Match userDir = UserDirArgumentRegex().Match(GetRoleCommandLine());
		if (userDir.Success)
		{
			DirectoryReference userDirectory = new(userDir.Groups[1].Value.Trim('"'));
			savedFolders.Insert(0, DirectoryReference.Combine(userDirectory, "Saved"));
		}

		foreach (DirectoryReference savedFolder in savedFolders)
		{
			DirectoryReference crashesFolder = DirectoryReference.Combine(savedFolder, "Crashes");
			if (DirectoryReference.Exists(crashesFolder))
			{
				foreach (DirectoryReference folder in DirectoryReference.EnumerateDirectories(crashesFolder))
				{
					yield return folder;
				}
			}
		}
	}

	private bool StartSecondEditor(FileReference project, IReadOnlyList<string> extraArguments)
	{
		_secondEditorCount++;
		DirectoryReference artifactFolder = new(ArtifactPath);
		FileReference logFile = FileReference.Combine(artifactFolder, $"SecondEditor{_secondEditorCount}.log");
		_secondEditorLog = logFile;
		List<string> arguments =
			[project.FullName, "-log", $"-abslog={logFile}", .. NoUploadArguments, .. extraArguments];
		string editorPath = Editor.MainModule?.FileName
			?? throw new InvalidOperationException("Could not read the editor's executable path");
		ProcessStartInfo startInfo = new(editorPath, CommandLineArguments.Join(arguments))
		{
			UseShellExecute = false,
		};
		Process process = Process.Start(startInfo)
			?? throw new InvalidOperationException($"Could not start {startInfo.FileName}");
		_secondEditor = Own(process);
		_editorIds.Add(process.Id);
		Log.Info(
			"Started editor {Editor}: {Executable} {Arguments}",
			process.Id,
			startInfo.FileName,
			startInfo.Arguments
		);
		return true;
	}

	private bool IsEditorReady()
	{
		if (Editor.HasExited)
		{
			Fail("The editor exited before its main window was ready");
			return true;
		}

		string output = GetRoleOutput();
		string projectName = Context.Options.ProjectPath.GetFileNameWithoutExtension();
		string windowTitle = CrashReportClientProcesses.GetWindowTitle(Editor);
		return output.Contains(EngineInitializedLine, StringComparison.Ordinal)
			&& GetHighestLoggedFrame(output) >= ReadyFrameCount
			&& windowTitle.Contains(projectName, StringComparison.OrdinalIgnoreCase);
	}

	private bool CheckMonitorExitCode()
	{
		if (!CrashReportClientProcesses.TryGetExitCode(EditorMonitor, out int exitCode))
		{
			Fail("Could not read the exit code of CrashReportClientEditor");
			return true;
		}
		Check(exitCode == 0, $"CrashReportClientEditor exited with code {exitCode} after its window was closed");
		return true;
	}

	private static Process Known(Process? process, string name)
		=> process ?? throw new InvalidOperationException($"{name} is not known yet");

	private string GetEditorLogFileName()
	{
		Match absLog = AbsLogArgumentRegex().Match(GetRoleCommandLine());
		return absLog.Success
			? Path.GetFileName(absLog.Groups[1].Value.Trim('"'))
			: Context.Options.ProjectPath.GetFileNameWithoutExtension() + ".log";
	}

	// Frame numbers in the log wrap at 1000.
	private static int GetHighestLoggedFrame(string output)
		=> LogFrameRegex()
			.Matches(output)
			.Select(match => Int32.Parse(match.Groups[1].Value, CultureInfo.InvariantCulture))
			.DefaultIfEmpty(-1)
			.Max();

	private static bool Kill(Process process)
	{
		CrashReportClientProcesses.Kill(process);
		return true;
	}

	private static string GetElementValue(XDocument document, string name)
	{
		XElement? element = document.Descendants().FirstOrDefault(candidate => candidate.Name.LocalName == name);
		return element?.Value.Trim() ?? String.Empty;
	}

	[GeneratedRegex(@"-userdir=(""[^""]+""|\S+)", RegexOptions.IgnoreCase)]
	private static partial Regex UserDirArgumentRegex();

	[GeneratedRegex(@"-abslog=(""[^""]+""|\S+)", RegexOptions.IgnoreCase)]
	private static partial Regex AbsLogArgumentRegex();

	[GeneratedRegex(@"\]\[\s*(\d+)\]")]
	private static partial Regex LogFrameRegex();

	[GeneratedRegex(@"""EventName""\s*:\s*""(?<Name>[^""]+)""")]
	private static partial Regex AnalyticsEventNameRegex();

	[GeneratedRegex(@"""Result""\s*:\s*""?true""?\s*[,}]", RegexOptions.IgnoreCase)]
	private static partial Regex UploadResultRegex();

	[GeneratedRegex(@"""ResponseCode""\s*:\s*""?200""?\s*[,}]")]
	private static partial Regex UploadResponseCodeRegex();
}
