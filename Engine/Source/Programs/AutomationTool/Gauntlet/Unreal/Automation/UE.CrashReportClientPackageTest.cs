// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Runtime.Versioning;
using EpicGames.Core;
using Gauntlet;
using Log = Gauntlet.Log;

namespace UE;

[SupportedOSPlatform("windows")]
internal sealed class CrashReportClientPackageTest : CrashReportClientTestBase
{
	private enum Expectation
	{
		Included,

		Excluded,
	}

	private static readonly string[] s_crashReporterFiles = ["CrashReportClient.exe", "CrashReportClient.pdb"];
	private static readonly TimeSpan s_gameStartTimeout = TimeSpan.FromMinutes(10);
	private static readonly TimeSpan s_crashReporterStartTimeout = TimeSpan.FromMinutes(1);
	private static readonly TimeSpan s_maxDuration = TimeSpan.FromMinutes(30);

	public CrashReportClientPackageTest(UnrealTestContext InContext)
		: base(InContext)
	{
	}

	private Expectation Expect
		=> Enum.Parse<Expectation>(Context.TestParams.ParseValue("Expect", nameof(Expectation.Included)), true);

	private DirectoryReference StagedBuild => new(GetRequiredParam("StagedBuild"));

	protected override bool ExpectsCrash => Expect == Expectation.Included;

	public override UnrealGame.UnrealTestConfig GetConfiguration()
	{
		UnrealGame.UnrealTestConfig config = base.GetConfiguration();
		_ = StagedBuild;

		// Unattended runs skip the crash reporter.
		config.Attended = true;
		config.MaxDuration = (float)s_maxDuration.TotalSeconds;

		UnrealTestRole game = config.RequireRole(UnrealTargetRole.Client);
		game.CommandLine += " " + CommandLineArguments.Join(NoUploadArguments);
		game.CommandLine += Expect == Expectation.Included
			? " -ExecCmds=\"debug crash\" -AllowCrashReportClientOnBuildMachine"
			: " -ExecCmds=\"quit\"";

		return config;
	}

	protected override void CheckRoleLog(UnrealLog log)
	{
		if (Expect == Expectation.Included)
		{
			Check(
				log.FatalError?.Message.Contains(DebugCrashMessage, StringComparison.Ordinal) == true,
				$"The game's fatal error is not the debug crash: {log.FatalError?.Message ?? "no fatal error"}"
			);
		}
		else
		{
			Check(log.FatalError == null, $"The game reported an unexpected fatal error: {log.FatalError?.Message}");
		}
	}

	protected override IEnumerable<int> GetCrashReportClientsToStop()
		=> Context.TestParams.ParseValue("StagedBuild", String.Empty).Length > 0
			? CrashReportClientProcesses.GetProcessIdsUnder(StagedBuild)
			: [];

	protected override void AddSteps()
	{
		AddStep("the crash reporter files in the staged build", TimeSpan.Zero, CheckStagedFiles);
		AddStep("the game process", s_gameStartTimeout, () => GetRoleProcess() != null);
		if (Expect == Expectation.Included)
		{
			AddStep("the game to crash and exit", s_gameStartTimeout, () => GetRoleProcess()?.HasExited ?? false);
			AddStep(
				"CrashReportClient from the staged build to start",
				s_crashReporterStartTimeout,
				TryFindCrashReporter
			);
		}
		else
		{
			AddStep("the game to quit", s_gameStartTimeout, () => GetRoleProcess()?.HasExited ?? false);
			AddStep("the game to exit without an error", TimeSpan.Zero, CheckGameExitCode);
		}
	}

	private bool CheckGameExitCode()
	{
		Process? game = GetRoleProcess();
		if (game == null || !CrashReportClientProcesses.TryGetExitCode(game, out int exitCode))
		{
			Fail("Could not read the game's exit code");
			return true;
		}
		Check(exitCode == 0, $"The game exited with code {exitCode} after \"quit\"");
		return true;
	}

	private bool CheckStagedFiles()
	{
		DirectoryReference binaries = DirectoryReference.Combine(StagedBuild, "Engine", "Binaries", "Win64");
		if (!DirectoryReference.Exists(StagedBuild) || !DirectoryReference.EnumerateFiles(StagedBuild, "*.exe").Any())
		{
			Fail($"No staged game executable in {StagedBuild}");
			return true;
		}

		List<string> present = [];
		List<string> missing = [];
		foreach (string name in s_crashReporterFiles)
		{
			FileReference file = FileReference.Combine(binaries, name);
			if (FileReference.Exists(file))
			{
				present.Add(file.FullName);
			}
			else
			{
				missing.Add(file.FullName);
			}
		}

		if (Expect == Expectation.Included)
		{
			Check(missing.Count == 0, $"The package does not include the crash reporter: {String.Join(", ", missing)} missing");
		}
		else
		{
			Check(present.Count == 0, $"The package includes crash reporter files: {String.Join(", ", present)}");
		}
		return true;
	}

	private bool TryFindCrashReporter()
	{
		IReadOnlyList<int> processIds = CrashReportClientProcesses.GetProcessIdsUnder(StagedBuild, TestStartTime);
		if (processIds.Count == 0)
		{
			return false;
		}
		foreach (int processId in processIds)
		{
			Process? process = CrashReportClientProcesses.TryOpen(processId);
			if (process != null)
			{
				Own(process);
			}
		}
		Log.Info("CrashReportClient started from the staged build: {Processes}", String.Join(", ", processIds));
		return true;
	}
}
