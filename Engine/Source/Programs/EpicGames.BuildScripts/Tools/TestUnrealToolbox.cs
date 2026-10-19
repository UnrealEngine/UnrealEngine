// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text;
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
	private static readonly TimeSpan MacLaunchDuration = TimeSpan.FromSeconds(15);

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

	private static DirectoryReference MacPublishDir =>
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

		return new BgGraph(new BgAggregate("Test UnrealToolbox", [testNode, macTestNode]));
	}

	private static Task TestUnrealToolboxAsync()
	{
		if (DirectoryReference.Exists(TestResultsDir))
		{
			DirectoryReference.Delete(TestResultsDir, bRecursive: true);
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
	private static void LaunchUnrealToolboxMac()
	{
		foreach (DirectoryReference dir in new[] { MacLaunchLogDir, MacPublishDir })
		{
			if (DirectoryReference.Exists(dir))
			{
				DirectoryReference.Delete(dir, bRecursive: true);
			}
		}
		DirectoryReference.CreateDirectory(MacLaunchLogDir);

		List<string> arguments =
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
			MacPublishDir.FullName,
		];
		DotNetCommand.Run(CommandLineArguments.Join(arguments), workingDirectory: Unreal.RootDirectory);
		File.Copy(FileReference.Combine(ToolboxDir, "Deploy.Mac.json").FullName, FileReference.Combine(MacPublishDir, "Deploy.json").FullName, overwrite: true);

		DirectoryReference dataDir = DirectoryReference.Combine(MacLaunchLogDir, "Data");
		ProcessStartInfo startInfo = new(FileReference.Combine(MacPublishDir, "UnrealToolbox").FullName)
		{
			UseShellExecute = false,
			RedirectStandardOutput = true,
			RedirectStandardError = true,
		};
		startInfo.ArgumentList.Add("-NoUpdate");
		startInfo.ArgumentList.Add("-Quiet");
		startInfo.ArgumentList.Add($"-DataDir={dataDir.FullName}");

		StringBuilder console = new();
		using Process process = new() { StartInfo = startInfo };
		process.OutputDataReceived += (_, e) => { lock (console) { console.AppendLine(e.Data); } };
		process.ErrorDataReceived += (_, e) => { lock (console) { console.AppendLine(e.Data); } };
		process.Start();
		process.BeginOutputReadLine();
		process.BeginErrorReadLine();

		bool exited = process.WaitForExit(MacLaunchDuration);
		if (!exited)
		{
			process.Kill(entireProcessTree: true);
		}
		process.WaitForExit();

		FileReference consoleLog = FileReference.Combine(MacLaunchLogDir, "Console.txt");
		lock (console)
		{
			FileReference.WriteAllText(consoleLog, console.ToString());
		}

		if (exited)
		{
			FileReference appLog = FileReference.Combine(dataDir, "Log.txt");
			Log.Logger.LogError("Console output:{NewLine}{Console}", Environment.NewLine, FileReference.ReadAllText(consoleLog));
			if (FileReference.Exists(appLog))
			{
				Log.Logger.LogError("Application log:{NewLine}{AppLog}", Environment.NewLine, FileReference.ReadAllText(appLog));
			}
			throw new AutomationException("UnrealToolbox exited with code {0} within {1} seconds of launch on macOS", process.ExitCode, MacLaunchDuration.TotalSeconds);
		}

		Log.Logger.LogInformation("UnrealToolbox stayed running for {Seconds} seconds after launch on macOS", MacLaunchDuration.TotalSeconds);
	}
}
