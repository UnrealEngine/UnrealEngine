// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Management;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using AutomationTool;
using Gauntlet;
using Log = Gauntlet.Log;

namespace UE;

[SupportedOSPlatform("windows")]
internal abstract class CrashReportClientTestBase : UnrealTestNode<UnrealGame.UnrealTestConfig>
{
	protected const string DebugCrashMessage = "Crashing the gamethread at your request";

	private const int FailureExitCode = -1;

	private readonly List<Step> _steps = [];
	private readonly List<string> _failures = [];
	private readonly List<Process> _ownedProcesses = [];
	private int _stepIndex;
	private DateTime _stepStartTime;
	private bool _scenarioComplete;

	private sealed record Step(string Description, TimeSpan Timeout, Func<bool> TryComplete);

	protected CrashReportClientTestBase(UnrealTestContext InContext)
		: base(InContext)
	{
	}

	// Keeps the tests' crash reports and usage data from being uploaded.
	protected static IReadOnlyList<string> NoUploadArguments { get; } =
	[
		// Quoted: Gauntlet drops empty values.
		"-ini:Engine:[CrashReportClient]:DataRouterUrl=\"\"",
		"-ini:EditorSettings:[/Script/UnrealEd.AnalyticsPrivacySettings]:bSendUsageData=False",
	];

	protected DateTime TestStartTime { get; private set; } = DateTime.UtcNow;

	protected virtual bool ExpectsCrash => false;

	public override bool StartTest(int Pass, int InNumPasses)
	{
		TestStartTime = DateTime.UtcNow;
		_failures.Clear();
		_scenarioComplete = false;
		_steps.Clear();
		AddSteps();
		_stepIndex = 0;
		_stepStartTime = DateTime.UtcNow;
		return base.StartTest(Pass, InNumPasses);
	}

	public override void TickTest(UnrealSessionInstance InInstance)
	{
		base.TickTest(InInstance);

		while (!_scenarioComplete)
		{
			Step step = _steps[_stepIndex];
			int failureCount = _failures.Count;
			if (!TryCompleteStep(step))
			{
				if (DateTime.UtcNow - _stepStartTime > step.Timeout)
				{
					Fail($"Timed out after {step.Timeout.TotalSeconds:0} s waiting for: {step.Description}");
					CompleteScenario();
				}
				return;
			}

			Log.Info("{Result}: {Step}", _failures.Count > failureCount ? "Failed" : "Done", step.Description);
			_stepIndex++;
			_stepStartTime = DateTime.UtcNow;
			if (_stepIndex >= _steps.Count || _failures.Count > 0)
			{
				CompleteScenario();
			}
		}
	}

	public override bool IsTestRunning() => !_scenarioComplete || base.IsTestRunning();

	public override void StopTest(StopReason InReason)
	{
		try
		{
			base.StopTest(InReason);
		}
		finally
		{
			foreach (Process process in _ownedProcesses)
			{
				CrashReportClientProcesses.Kill(process);
				process.Dispose();
			}
			_ownedProcesses.Clear();

			foreach (int processId in GetCrashReportClientsToStop())
			{
				CrashReportClientProcesses.Kill(processId);
			}
		}
	}

	protected override IEnumerable<UnrealTestEvent> CreateEventListFromArtifact(
		StopReason InReason,
		UnrealRoleArtifacts InRoleArtifacts,
		UnrealLog InLog,
		UnrealProcessResult ProcessResult
	)
	{
		IEnumerable<UnrealTestEvent> events
			= base.CreateEventListFromArtifact(InReason, InRoleArtifacts, InLog, ProcessResult);
		return ExpectsCrash ? events.Where(testEvent => !IsDebugCrash(testEvent)).ToList() : events;
	}

	protected override UnrealProcessResult GetExitCodeAndReason(
		StopReason InReason,
		UnrealLog InLog,
		UnrealRoleArtifacts InArtifacts,
		out string ExitReason,
		out int ExitCode
	)
	{
		if (_scenarioComplete)
		{
			CheckRoleLog(InLog);
		}

		if (_failures.Count > 0)
		{
			ExitCode = FailureExitCode;
			ExitReason = String.Join("; ", _failures);
			return UnrealProcessResult.TestFailure;
		}
		if (!_scenarioComplete)
		{
			return base.GetExitCodeAndReason(InReason, InLog, InArtifacts, out ExitReason, out ExitCode);
		}

		// The steps stopped the role on purpose.
		ExitCode = 0;
		ExitReason = "All steps passed";
		return UnrealProcessResult.ExitOk;
	}

	protected override TestResult GetUnrealTestResult()
		=> _failures.Count > 0 ? TestResult.Failed : base.GetUnrealTestResult();

	protected abstract void AddSteps();

	protected virtual void CheckRoleLog(UnrealLog log)
	{
	}

	protected virtual IEnumerable<int> GetCrashReportClientsToStop() => [];

	protected string GetRequiredParam(string name)
	{
		string value = Context.TestParams.ParseValue(name, String.Empty);
		return value.Length > 0 ? value : throw new AutomationException($"{GetType().Name} needs the {name} parameter");
	}

	protected void AddStep(string description, TimeSpan timeout, Func<bool> tryComplete)
		=> _steps.Add(new Step(description, timeout, tryComplete));

	protected Process? GetRoleProcess() => GetRoleAppProcess()?.ProcessResult?.ProcessObject;

	protected string GetRoleOutput() => GetRoleAppProcess()?.StdOut ?? String.Empty;

	protected string GetRoleCommandLine() => GetRoleAppProcess()?.CommandLine ?? String.Empty;

	protected Process Own(Process process)
	{
		_ownedProcesses.Add(process);
		return process;
	}

	protected void Check(bool condition, string message)
	{
		if (!condition)
		{
			Fail(message);
		}
	}

	protected void Fail(string message)
	{
		_failures.Add(message);
		Reporter.Instance.Failure("{Message}", message);
	}

	private static bool IsDebugCrash(UnrealTestEvent testEvent)
		=> testEvent.Severity == EventSeverity.Fatal
			&& testEvent.Summary.Contains(DebugCrashMessage, StringComparison.Ordinal);

	private bool TryCompleteStep(Step step)
	{
		try
		{
			return step.TryComplete();
		}
		catch (Exception exception) when (exception is InvalidOperationException
			or Win32Exception
			or IOException
			or UnauthorizedAccessException
			or ArgumentException
			or ManagementException
			or COMException
			or FormatException
			or OverflowException)
		{
			Fail($"{step.Description}: {exception.GetType().Name}: {exception.Message}");
			return true;
		}
	}

	private LocalAppProcess? GetRoleAppProcess()
		=> TestInstance?.RunningRoles.FirstOrDefault()?.AppInstance as LocalAppProcess;

	private void CompleteScenario()
	{
		_scenarioComplete = true;
		if (GetTestStatus() == TestStatus.InProgress)
		{
			MarkTestComplete();
		}
	}
}
