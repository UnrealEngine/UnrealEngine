// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using AutomationTool;
using EpicGames.BuildGraph;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace EpicGames.BuildScripts.Tools;

/// <summary>
/// Tests UnrealToolbox.
/// </summary>
public class TestUnrealToolbox : BgGraphBuilder
{
	private const string MacInitializedMessage = "Unreal Toolbox initialized";
	private static readonly TimeSpan MacInitializeTimeout = TimeSpan.FromSeconds(60);
	private static readonly TimeSpan MacRunAfterInitialize = TimeSpan.FromSeconds(5);

	private static DirectoryReference ToolboxDir =>
		DirectoryReference.Combine(
			Unreal.RootDirectory,
			"Engine",
			"Source",
			"Programs",
			"UnrealToolbox"
		);

	private static FileReference TestProject =>
		FileReference.Combine(
			Unreal.RootDirectory,
			"Engine",
			"Source",
			"Programs",
			"UnrealToolbox.Tests",
			"UnrealToolbox.Tests.csproj"
		);

	private static DirectoryReference TestResultsDir =>
		DirectoryReference.Combine(
			Unreal.EngineProgramSavedDirectory,
			"AutomationTool",
			"Saved",
			"Logs",
			"UnrealToolboxTests"
		);

	private static DirectoryReference MacLaunchLogDir =>
		DirectoryReference.Combine(
			Unreal.EngineProgramSavedDirectory,
			"AutomationTool",
			"Saved",
			"Logs",
			"UnrealToolboxMacLaunch"
		);

	private static DirectoryReference MacLaunchDir =>
		DirectoryReference.Combine(Unreal.EngineDirectory, "Saved", "UnrealToolboxMacLaunch");

	/// <inheritdoc/>
	public override BgGraph CreateGraph()
	{
		BgAgent agent = new(name: "UnrealToolbox Tests", type: "Win64");

		BgNode testNode = agent.AddNode(
			name: "Test UnrealToolbox Windows",
			func: TestUnrealToolboxAsync
		);

		BgAgent macAgent = new(name: "UnrealToolbox Mac Tests", type: "TestMacArm64");
		BgNode macTestNode = macAgent.AddNode(
			name: "Test UnrealToolbox Mac",
			func: TestUnrealToolboxMacAsync
		);

		BgAgent linuxAgent = new(name: "UnrealToolbox Linux Tests", type: "Linux");
		BgNode linuxTestNode = linuxAgent.AddNode(
			name: "Test UnrealToolbox Linux",
			func: TestUnrealToolboxAsync
		);

		return new BgGraph(new BgAggregate("Test UnrealToolbox", [testNode, macTestNode, linuxTestNode]));
	}

	private static Task TestUnrealToolboxAsync()
	{
		if (DirectoryReference.Exists(TestResultsDir))
		{
			DirectoryReference.Delete(TestResultsDir, recursive: true);
		}

		FileReference diagLog = FileReference.Combine(TestResultsDir, "vstest.diag.log");

		List<string> arguments =
		[
			"test",
			TestProject.FullName,
			"-c",
			"Analyze",
			"--nologo",
			"--logger:trx",
			"--logger:console;verbosity=normal",
			"--results-directory",
			TestResultsDir.FullName,
			"--diag",
			diagLog.FullName,
			"--blame-hang-timeout",
			"5m",
			"--blame-hang-dump-type",
			"mini",
			"--",
			"xUnit.ParallelizeTestCollections=false",
		];

		DotNetCommand.Run(CommandLineArguments.Join(arguments), workingDirectory: Unreal.RootDirectory);

		return Task.CompletedTask;
	}

	private static async Task TestUnrealToolboxMacAsync()
	{
		await TestUnrealToolboxAsync();
		LaunchUnrealToolboxMac();
	}

	// Unit tests never load the native macOS platform, so startup failures in Avalonia.Native pass every test.
	// Launch the packaged bundle: a bare published executable passed this check while the same build crashed as a bundle.
	private static void LaunchUnrealToolboxMac()
	{
		foreach (DirectoryReference dir in new[] { MacLaunchLogDir, MacLaunchDir })
		{
			if (DirectoryReference.Exists(dir))
			{
				DirectoryReference.Delete(dir, recursive: true);
			}
		}
		DirectoryReference.CreateDirectory(MacLaunchLogDir);

		DirectoryReference publishDir = DirectoryReference.Combine(MacLaunchDir, "Publish");
		DirectoryReference stageDir = DirectoryReference.Combine(MacLaunchDir, "Stage");

		List<string> publishArguments =
		[
			"publish",
			FileReference.Combine(ToolboxDir, "UnrealToolbox.csproj").FullName,
			"-c",
			"Development",
			"-r",
			"osx-arm64",
			"--self-contained",
			"--nologo",
			"-o",
			publishDir.FullName,
		];
		DotNetCommand.Run(CommandLineArguments.Join(publishArguments), workingDirectory: Unreal.RootDirectory);

		// The bundle version only labels Info.plist, so placeholder values are enough for a launch test.
		List<string> packageArguments =
		[
			FileReference.Combine(ToolboxDir, "Build", "Mac", "PackageToolbox.sh").FullName,
			"--action",
			"assemble",
			"--publish-dir",
			publishDir.FullName,
			"--staging-dir",
			stageDir.FullName,
			"--output-dmg",
			FileReference.Combine(MacLaunchDir, "UnrealToolbox.dmg").FullName,
			"--version",
			"0.0",
			"--changelist",
			"0",
			"--profile",
			FileReference.Combine(ToolboxDir, "Deploy.Mac.json").FullName,
			"--identity",
			"-",
		];
		IProcessResult packageResult = CommandUtils.Run("/bin/bash", CommandLineArguments.Join(packageArguments));
		if (packageResult.ExitCode != 0)
		{
			throw new AutomationException("PackageToolbox.sh assemble failed with exit code {0}", packageResult.ExitCode);
		}

		DirectoryReference dataDir = DirectoryReference.Combine(MacLaunchLogDir, "Data");
		FileReference executable = FileReference.Combine(stageDir, "Unreal Toolbox.app", "Contents", "MacOS", "UnrealToolbox");
		ProcessStartInfo startInfo = new(executable.FullName)
		{
			UseShellExecute = false,
			RedirectStandardOutput = true,
			RedirectStandardError = true,
		};
		startInfo.ArgumentList.Add("-NoUpdate");
		startInfo.ArgumentList.Add("-Quiet");
		startInfo.ArgumentList.Add($"-DataDir={dataDir.FullName}");

		StringBuilder console = new();
		using ManualResetEventSlim initialized = new();
		void OnOutput(string? line)
		{
			if (line == null)
			{
				return;
			}
			lock (console)
			{
				console.AppendLine(line);
			}
			if (line.Contains(MacInitializedMessage, StringComparison.Ordinal))
			{
				initialized.Set();
			}
		}

		using Process process = new() { StartInfo = startInfo };
		process.OutputDataReceived += (_, e) => OnOutput(e.Data);
		process.ErrorDataReceived += (_, e) => OnOutput(e.Data);
		process.Start();
		process.BeginOutputReadLine();
		process.BeginErrorReadLine();

		Stopwatch timer = Stopwatch.StartNew();
		while (!initialized.IsSet && !process.HasExited && timer.Elapsed < MacInitializeTimeout)
		{
			initialized.Wait(TimeSpan.FromMilliseconds(250));
		}

		string? failure = null;
		if (!initialized.IsSet)
		{
			failure = process.HasExited
				? $"UnrealToolbox exited with code {process.ExitCode} before it initialized on macOS"
				: $"UnrealToolbox did not initialize within {MacInitializeTimeout.TotalSeconds} seconds on macOS";
		}
		else if (process.WaitForExit(MacRunAfterInitialize))
		{
			failure = $"UnrealToolbox exited with code {process.ExitCode} within {MacRunAfterInitialize.TotalSeconds} seconds of initializing on macOS";
		}

		if (!process.HasExited)
		{
			process.Kill(entireProcessTree: true);
		}
		process.WaitForExit();

		FileReference consoleLog = FileReference.Combine(MacLaunchLogDir, "Console.txt");
		lock (console)
		{
			FileReference.WriteAllText(consoleLog, console.ToString());
		}
		Log.Logger.LogInformation("Console output:{NewLine}{Console}", Environment.NewLine, FileReference.ReadAllText(consoleLog));
		FileReference appLog = FileReference.Combine(dataDir, "Log.txt");
		if (FileReference.Exists(appLog))
		{
			Log.Logger.LogInformation("Application log:{NewLine}{AppLog}", Environment.NewLine, FileReference.ReadAllText(appLog));
		}

		if (failure != null)
		{
			throw new AutomationException(failure);
		}
		Log.Logger.LogInformation("UnrealToolbox initialized and kept running for {Seconds} more seconds on macOS", MacRunAfterInitialize.TotalSeconds);
	}
}
